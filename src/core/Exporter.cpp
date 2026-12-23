// SPDX-License-Identifier: GPL-3.0-only
#include "Exporter.h"

#include "../dsp/Chain.h"
#include "Resampler.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

namespace tc {

static QString tr(const char* s) { return QCoreApplication::translate("tc::Exporter", s); }

static int64_t alignDown(int64_t v, int64_t grid)
{
    const int64_t q = v / grid;
    return (v % grid != 0 && v < 0) ? (q - 1) * grid : q * grid;
}

std::vector<float> renderRange(const RenderPlan& plan, const ChainParamsPtr& params, int rate, int64_t from, int64_t to,
                               int64_t warmup, int* channels)
{
    Chain chain(rate);
    chain.setParams(params);
    chain.reset();
    const int latency = Chain::latencyFor(rate);
    const int64_t feedStart = alignDown(from - warmup - latency, Chain::frameGrid());
    // Output index j of the chain is input time feedStart + j - latency.
    const int64_t skip = from - feedStart + latency;
    const int64_t feedEnd = to + latency;
    const int outCh = params->outChannels == 1 ? 1 : 2;
    if (channels)
        *channels = outCh;
    std::vector<float> out;
    out.reserve(size_t((to - from) * outCh));
    constexpr int kBlock = 8192;
    std::vector<float> L(kBlock), R(kBlock);
    int64_t produced = 0; // chain outputs so far
    for (int64_t pos = feedStart; pos < feedEnd; pos += kBlock) {
        const int n = int(std::min<int64_t>(kBlock, feedEnd - pos));
        plan.render(pos, n, L.data(), R.data());
        chain.process(L.data(), R.data(), n);
        for (int i = 0; i < n; ++i, ++produced) {
            if (produced < skip)
                continue;
            out.push_back(L[size_t(i)]);
            if (outCh == 2)
                out.push_back(R[size_t(i)]);
        }
    }
    return out;
}

ExportResult runExport(const ExportJob& jobIn, const std::function<void(double)>& progress, std::atomic<bool>* cancel)
{
    // LISTEN on the de-esser is only for setting it up: never in a file.
    ExportJob job = jobIn;
    if (job.params && job.params->deListen) {
        auto p = std::make_shared<ChainParams>(*job.params);
        p->deListen = false;
        job.params = p;
    }
    // Files of one channel are taken from the stereo program, also when the project is set to 1CH.
    const bool split = std::any_of(job.targets.begin(), job.targets.end(), [](const ExportTarget& t) { return t.only >= 0; });
    // Pan would mix the two into each other, so it is not used here.
    if (split && job.params) {
        auto p = std::make_shared<ChainParams>(*job.params);
        p->outChannels = 2;
        p->panL = -100;
        p->panR = 100;
        job.params = p;
    }
    ExportResult result;
    QElapsedTimer timer;
    timer.start();
    const int rate = job.projectRate;
    const int64_t total = job.to - job.from;
    if (!job.plan || !job.params || total <= 0 || job.targets.empty()) {
        result.error = tr("There is nothing to export.");
        return result;
    }
    const int outCh = job.params->outChannels == 1 ? 1 : 2;

    // Writers first, so a path that cannot be written stops the export at once.
    struct Out {
        ExportTarget target;
        std::unique_ptr<AudioWriter> writer;
        std::unique_ptr<Resampler> resampler;
        size_t next = 0;
        int64_t written = 0; // project frames
        QString error;
    };
    std::vector<std::unique_ptr<Out>> outs;
    for (const ExportTarget& t : job.targets) {
        auto o = std::make_unique<Out>();
        o->target = t;
        const int fileCh = t.only >= 0 ? 1 : outCh;
        o->target.format.channels = fileCh;
        o->target.format.keepSilence = job.params->drOn; // dither removal: no dither on digital silence
        QString err;
        o->writer = createWriter(t.path, o->target.format, &err);
        if (!o->writer) {
            result.error = err;
            for (auto& prev : outs) { prev->writer.reset(); QFile::remove(prev->target.path); }
            return result;
        }
        if (o->target.format.sampleRate != rate)
            o->resampler = std::make_unique<Resampler>(fileCh, rate, o->target.format.sampleRate);
        outs.push_back(std::move(o));
    }

    // Segments
    const int cores = std::max(1u, std::thread::hardware_concurrency());
    const int threads = job.singlePass ? 1 : (job.threads > 0 ? job.threads : cores);
    int64_t segLen = total;
    if (!job.singlePass && threads > 1)
        segLen = std::clamp<int64_t>(total / (int64_t(threads) * 3), int64_t(rate) * 6, int64_t(rate) * 60);
    const size_t segments = size_t((total + segLen - 1) / segLen);
    const int64_t warmup = int64_t(rate) * 3;

    std::mutex mutex;
    std::condition_variable cv;
    std::vector<std::shared_ptr<const std::vector<float>>> ready(segments);
    std::vector<int> consumed(segments, 0);
    size_t nextSegment = 0;
    bool failed = false;
    float peak = 0;
    const auto stopping = [&]() { return failed || (cancel && cancel->load()); };
    const size_t window = size_t(threads) * 2 + 2;

    const auto minNext = [&]() {
        size_t m = segments;
        for (const auto& o : outs) m = std::min(m, o->next);
        return m;
    };

    auto worker = [&]() {
        while (true) {
            size_t k;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock, [&]() { return stopping() || nextSegment >= segments || nextSegment < minNext() + window; });
                if (stopping() || nextSegment >= segments)
                    return;
                k = nextSegment++;
            }
            const int64_t s0 = job.from + int64_t(k) * segLen;
            const int64_t s1 = std::min(job.to, s0 + segLen);
            int ch = 0;
            auto data = std::make_shared<std::vector<float>>(
                renderRange(*job.plan, job.params, rate, s0, s1, k == 0 ? 0 : warmup, &ch));
            float pk = 0;
            for (float v : *data) pk = std::max(pk, std::abs(v));
            {
                std::lock_guard lock(mutex);
                ready[k] = data;
                peak = std::max(peak, pk);
            }
            cv.notify_all();
        }
    };

    auto writerLoop = [&](Out* o) {
        std::vector<float> res, one;
        const int fileCh = o->target.only >= 0 ? 1 : outCh;
        while (true) {
            std::shared_ptr<const std::vector<float>> seg;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock, [&]() { return stopping() || o->next >= segments || ready[o->next]; });
                if (stopping() || o->next >= segments)
                    break;
                seg = ready[o->next];
            }
            const int64_t frames = int64_t(seg->size()) / outCh;
            const bool last = o->next + 1 == segments;
            const float* data = seg->data();
            if (o->target.only >= 0 && outCh == 2) { // one of the two channels
                one.resize(size_t(frames));
                for (int64_t i = 0; i < frames; ++i)
                    one[size_t(i)] = data[i * 2 + (o->target.only == 1 ? 1 : 0)];
                data = one.data();
            }
            bool ok;
            if (o->resampler) {
                res.clear();
                o->resampler->process(data, frames, last, res);
                ok = o->writer->write(res.data(), int64_t(res.size()) / fileCh);
            } else {
                ok = o->writer->write(data, frames);
            }
            {
                std::lock_guard lock(mutex);
                if (!ok) {
                    o->error = o->writer->error();
                    failed = true;
                }
                o->written += frames;
                if (++consumed[o->next] == int(outs.size()))
                    ready[o->next].reset(); // every file has it: free the memory
                ++o->next;
            }
            cv.notify_all();
            if (!ok)
                break;
        }
    };

    std::vector<std::thread> pool;
    for (int i = 0; i < threads; ++i)
        pool.emplace_back(worker);
    std::vector<std::thread> writers;
    for (auto& o : outs)
        writers.emplace_back(writerLoop, o.get());

    while (true) {
        int64_t done = total;
        {
            std::unique_lock lock(mutex);
            for (const auto& o : outs) done = std::min(done, o->written);
            if (minNext() >= segments || stopping())
                break;
            cv.wait_for(lock, std::chrono::milliseconds(100));
        }
        if (progress)
            progress(double(done) / double(total));
    }
    cv.notify_all();
    for (auto& t : pool) t.join();
    for (auto& t : writers) t.join();

    result.cancelled = cancel && cancel->load();
    for (auto& o : outs) {
        if (!o->error.isEmpty() && result.error.isEmpty())
            result.error = o->error;
        if (!failed && !result.cancelled && !o->writer->finish() && result.error.isEmpty()) {
            result.error = o->writer->error();
            failed = true;
        }
    }
    if (failed || result.cancelled) {
        for (auto& o : outs) {
            o->writer.reset();
            QFile::remove(o->target.path);
        }
        if (result.cancelled && result.error.isEmpty())
            result.error = tr("Cancelled.");
        result.seconds = timer.elapsed() / 1000.0;
        return result;
    }
    if (progress)
        progress(1.0);
    result.ok = true;
    result.frames = total;
    result.seconds = timer.elapsed() / 1000.0;
    result.peakDb = peak > 0 ? 20.0 * std::log10(double(peak)) : -240.0;
    return result;
}

} // namespace tc
