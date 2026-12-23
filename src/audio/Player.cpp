// SPDX-License-Identifier: GPL-3.0-only
#include "Player.h"

#include <QCoreApplication>
#include <QMetaObject>

#include <windows.h>
#include <initguid.h>
#include <audioclient.h>
#include <ks.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <propkeydef.h>
#include <propsys.h>
#include <functiondiscoverykeys_devpkey.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <future>
#include <utility>

namespace tc {

namespace {

constexpr int kMaxSpeed = 20;

template <class T> struct Com {
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

QString tr(const char* s) { return QCoreApplication::translate("tc::Player", s); }

QString hrText(HRESULT hr) { return QStringLiteral("0x%1").arg(uint32_t(hr), 8, 16, QLatin1Char('0')); }

int64_t qpc100ns()
{
    LARGE_INTEGER c, f;
    QueryPerformanceCounter(&c);
    QueryPerformanceFrequency(&f);
    return int64_t(double(c.QuadPart) * 1e7 / double(f.QuadPart));
}

} // namespace

Player::Player(QObject* parent) : QObject(parent) {}

Player::~Player()
{
    stop();
}

std::vector<AudioDevice> Player::devices()
{
    std::vector<AudioDevice> list;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    {
        Com<IMMDeviceEnumerator> en;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) {
            Com<IMMDeviceCollection> col;
            if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col))) {
                UINT n = 0;
                col->GetCount(&n);
                for (UINT i = 0; i < n; ++i) {
                    Com<IMMDevice> dev;
                    if (FAILED(col->Item(i, &dev)))
                        continue;
                    LPWSTR id = nullptr;
                    dev->GetId(&id);
                    AudioDevice d;
                    d.id = QString::fromWCharArray(id);
                    CoTaskMemFree(id);
                    Com<IPropertyStore> props;
                    if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props))) {
                        PROPVARIANT v;
                        PropVariantInit(&v);
                        if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR)
                            d.name = QString::fromWCharArray(v.pwszVal);
                        PropVariantClear(&v);
                    }
                    list.push_back(d);
                }
            }
        }
    }
    if (SUCCEEDED(init))
        CoUninitialize();
    return list;
}

bool Player::play(int rate, int64_t from, int64_t loopA, int64_t loopB, int64_t stopAt, QString* error, int speed)
{
    stop();
    const bool scrubbing = std::exchange(m_scrubNext, false);
    m_scrub = scrubbing;
    m_scrubTarget = from;
    m_scrubAt = double(from);
    m_scrubSpeed = 0;
    m_scrubGrain = 0;
    m_scrubGain = 0;
    m_hearCount = m_heard = 0;
    m_piece = m_pieceBefore = {};
    m_pieceFade = 1 << 30;
    for (auto& deck : m_deckPeaks)
        for (auto& which : deck)
            for (auto& v : which)
                v = 0;
    m_speed = speed == 0 ? 1 : std::clamp(speed, -kMaxSpeed, kMaxSpeed);
    m_rate = rate;
    const ProgramPtr program = m_speed == 1 && !scrubbing ? m_program.load() : nullptr;
    m_renderer = program ? std::make_unique<ProgramRenderer>(rate, program) : nullptr;
    if (m_renderer)
        m_renderer->setMetering(true);
    m_latency = m_renderer ? m_renderer->latency() : Chain::latencyFor(rate);
    m_chain = std::make_unique<Chain>(rate);
    m_tap.clear();
    m_chain->setTap(&m_tap);
    for (auto& g : m_gr)
        g = 0;
    m_analyzer = std::make_unique<LevelAnalyzer>(rate);
    m_activeParams = m_params.load();
    if (m_activeParams)
        m_chain->setParams(m_activeParams);
    m_chain->reset();
    m_loopA = loopA;
    m_loopB = loopB;
    m_stopAt = stopAt;
    // Feed starts one latency early (the effects see what comes before), and the chain's
    // own latency is dropped: output frame o is the timeline at fed frame o + latency.
    m_feedTime = from - int64_t(m_latency) * m_speed;
    m_fedCount = 0;
    m_skip = 2LL * m_latency;
    {
        std::lock_guard lock(m_mapLock);
        m_jumps.assign(1, Jump{0, m_feedTime});
    }
    m_playedFrames = 0;
    m_playedQpc = qpc100ns();
    m_startTime = from;
    m_seekCount = m_readyCount = 0;
    m_seekDone = 0;
    m_seekFeed = -1;
    m_splices.clear();
    m_hold = false;
    m_feedNow = m_feedTime;
    m_readTo = m_feedTime;
    m_stop = false;

    std::promise<QString> started;
    auto startedResult = started.get_future();
    m_running = true;
    const int generation = ++m_generation;
    m_thread = std::thread([this, &started, generation]() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool comOk = SUCCEEDED(hr);
        QString failure;
        bool reported = false;
        auto report = [&](const QString& msg) {
            if (!reported) {
                started.set_value(msg);
                reported = true;
            }
        };
        do {
            Com<IMMDeviceEnumerator> en;
            if (FAILED(hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) {
                failure = tr("Windows audio is not available (%1).").arg(hrText(hr));
                break;
            }
            Com<IMMDevice> dev;
            if (!m_deviceId.isEmpty()) {
                const std::wstring id = m_deviceId.toStdWString();
                hr = en->GetDevice(id.c_str(), &dev);
            }
            if (!dev && FAILED(hr = en->GetDefaultAudioEndpoint(eRender, eConsole, &dev))) {
                failure = tr("No audio output device was found.");
                break;
            }
            Com<IAudioClient> client;
            if (FAILED(hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client)))) {
                failure = tr("The audio device cannot be used (%1).").arg(hrText(hr));
                break;
            }
            WAVEFORMATEXTENSIBLE wf{};
            wf.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
            wf.Format.nChannels = 2;
            wf.Format.nSamplesPerSec = DWORD(m_rate);
            wf.Format.wBitsPerSample = 32;
            wf.Format.nBlockAlign = 8;
            wf.Format.nAvgBytesPerSec = DWORD(m_rate) * 8;
            wf.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
            wf.Samples.wValidBitsPerSample = 32;
            wf.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
            wf.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
            const DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
            if (FAILED(hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 600000, 0, &wf.Format, nullptr))) {
                failure = tr("The audio device does not accept the format (%1).").arg(hrText(hr));
                break;
            }
            HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            client->SetEventHandle(event);
            UINT32 bufferFrames = 0;
            client->GetBufferSize(&bufferFrames);
            Com<IAudioRenderClient> renderClient;
            Com<IAudioClock> clock;
            client->GetService(IID_PPV_ARGS(&renderClient));
            client->GetService(IID_PPV_ARGS(&clock));
            UINT64 clockFreq = 1;
            if (clock)
                clock->GetFrequency(&clockFreq);
            if (!renderClient || !clock) {
                CloseHandle(event);
                failure = tr("The audio device cannot be used.");
                break;
            }
            BYTE* data = nullptr;
            // A short queue while scrubbing: the sound follows the hand
            const UINT32 queue = m_scrub ? std::min(bufferFrames, UINT32(m_rate / 33)) : bufferFrames;
            if (SUCCEEDED(renderClient->GetBuffer(queue, &data))) {
                render(reinterpret_cast<float*>(data), int(queue));
                renderClient->ReleaseBuffer(queue, 0);
            }
            if (FAILED(hr = client->Start())) {
                CloseHandle(event);
                failure = tr("Playback could not start (%1).").arg(hrText(hr));
                break;
            }
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
            report(QString());
            QString endMessage;
            bool ended = false;
            while (!m_stop) {
                WaitForSingleObject(event, 200);
                UINT32 padding = 0;
                hr = client->GetCurrentPadding(&padding);
                if (FAILED(hr)) {
                    endMessage = tr("The audio device stopped working (%1).").arg(hrText(hr));
                    ended = true;
                    break;
                }
                const UINT32 avail = queue > padding ? queue - padding : 0;
                if (avail > 0 && SUCCEEDED(renderClient->GetBuffer(avail, &data))) {
                    render(reinterpret_cast<float*>(data), int(avail));
                    renderClient->ReleaseBuffer(avail, 0);
                }
                UINT64 pos = 0, qpcPos = 0;
                if (SUCCEEDED(clock->GetPosition(&pos, &qpcPos))) {
                    m_playedFrames = int64_t(double(pos) * m_rate / double(clockFreq));
                    m_playedQpc = int64_t(qpcPos);
                }
                // End of the program (when not looping)
                const RenderPlanPtr plan = m_plan.load();
                const bool looping = m_loopA >= 0 && m_loopB > m_loopA;
                const int64_t endAt = m_stopAt >= 0 && plan ? std::min<int64_t>(m_stopAt, plan->length()) : plan ? plan->length() : 0;
                const int64_t heard = timelineOfFeed(m_playedFrames + m_latency);
                const bool over = m_speed < 0 ? heard <= 0 : heard >= (!plan ? 0 : m_speed > 1 || looping ? plan->length() : endAt);
                if (plan && over && !m_scrub && !m_hold && !arriving(m_playedFrames + m_latency)) {
                    ended = true;
                    break;
                }
            }
            client->Stop();
            CloseHandle(event);
            if (ended) {
                QMetaObject::invokeMethod(this, [this, endMessage, generation]() {
                    if (generation != m_generation || !m_running)
                        return; // stopped or restarted meanwhile
                    stop();
                    emit finished(endMessage);
                }, Qt::QueuedConnection);
            }
        } while (false);
        if (!failure.isEmpty()) {
            report(failure);
            m_running = false;
        }
        if (comOk)
            CoUninitialize();
    });
    const QString msg = startedResult.get();
    if (!msg.isEmpty()) {
        if (m_thread.joinable())
            m_thread.join();
        m_running = false;
        if (error)
            *error = msg;
        return false;
    }
    if (!m_scrub)
        m_reader = std::thread([this]() {
            while (!m_stop) {
                readAhead();
                std::unique_lock lock(m_mapLock);
                m_wake.wait_for(lock, std::chrono::milliseconds(100), [this]() { return m_stop || m_seekCount != m_readyCount; });
            }
        });
    return true;
}

void Player::stop()
{
    {
        std::lock_guard lock(m_mapLock); // the reader is either waiting or sees it
        m_stop = true;
    }
    m_wake.notify_all();
    if (m_reader.joinable())
        m_reader.join();
    if (m_thread.joinable())
        m_thread.join();
    m_running = false;
}

// ---------------------------------------------------------------- seeking

void Player::seek(int64_t t, int64_t loopA, int64_t loopB, int64_t stopAt)
{
    {
        std::lock_guard lock(m_mapLock);
        m_wanted = {t, loopA, loopB, stopAt};
        ++m_seekCount;
    }
    m_wake.notify_all();
}

// The recordings are files in the memory map: a part that was not used yet comes from the disk. It is read here,
// so that the audio thread does not wait for it: first the place asked for, then a second ahead of what plays.
void Player::readAhead()
{
    constexpr int kChunk = 8192;
    float L[kChunk], R[kChunk];
    const RenderPlanPtr plan = m_plan.load();
    const auto read = [&](int64_t from, int64_t to) {
        for (int64_t t = from; plan && t < to && !m_stop; t += kChunk)
            plan->render(t, int(std::min<int64_t>(kChunk, to - t)), L, R);
    };
    if (const int count = m_seekCount; count != m_readyCount) {
        Seek s;
        int number;
        {
            std::lock_guard lock(m_mapLock);
            s = m_wanted;
            number = m_seekCount;
        }
        const int64_t some = int64_t(m_rate) * std::abs(m_speed) / 4;
        read(m_speed < 0 ? s.at - some : s.at, m_speed < 0 ? s.at : s.at + some);
        std::lock_guard lock(m_mapLock);
        m_ready = s;
        m_readyCount = number;
        m_readTo = m_speed < 0 ? s.at - some : s.at + some;
        return;
    }
    const int64_t now = m_feedNow, ahead = int64_t(m_rate) * std::abs(m_speed);
    if (m_speed > 0) {
        const int64_t from = m_readTo < now || m_readTo > now + ahead ? now : m_readTo;
        read(from, now + ahead);
        m_readTo = now + ahead;
    } else {
        const int64_t to = m_readTo > now || m_readTo < now - ahead ? now : m_readTo;
        read(now - ahead, to);
        m_readTo = now - ahead;
    }
}

// Audio thread, between two blocks: on to the place asked for, when it has been read
void Player::takeSeek()
{
    if (m_readyCount == m_seekDone)
        return;
    if (!m_splices.empty() && m_fedCount + m_latency < m_splices.back() + m_rate * 6 / 100)
        return; // while the hand moves: pieces long enough to be heard as sound
    std::lock_guard lock(m_mapLock);
    m_seekDone = m_readyCount;
    m_loopA = m_ready.loopA;
    m_loopB = m_ready.loopB;
    m_stopAt = m_ready.stopAt;
    m_feedTime = m_ready.at;
    m_seekFeed = m_fedCount;
    m_jumps.push_back(Jump{m_fedCount, m_feedTime});
    if (m_jumps.size() > 64)
        m_jumps.erase(m_jumps.begin(), m_jumps.begin() + 32);
    m_splices.push_back(m_fedCount + m_latency); // it comes out that much later
}

bool Player::arriving(int64_t feedIndex) const
{
    std::lock_guard lock(m_mapLock);
    return m_seekCount != m_seekDone || feedIndex < m_seekFeed;
}

// 5 ms out, 5 ms in around each change of place; `first` is the number of the first output
void Player::fadeSplices(int64_t first, float* L, float* R, int n)
{
    const int64_t fade = m_rate / 200;
    for (const int64_t at : m_splices)
        for (int64_t i = std::max<int64_t>(0, at - fade - first); i < std::min<int64_t>(n, at + fade - first); ++i) {
            const double u = double(std::abs(first + i - at)) / double(fade);
            const float g = float(u * u * (3 - 2 * u));
            L[i] *= g;
            R[i] *= g;
        }
    while (m_splices.size() > 1 && m_splices.front() + fade < first)
        m_splices.erase(m_splices.begin());
}

bool Player::needsRestart() const
{
    if (!m_running || m_speed != 1 || m_scrub)
        return false;
    const ProgramPtr p = m_program.load();
    return (p ? p->stages() * 8 + int(p->decks.size()) : 0) != (m_renderer ? m_renderer->stages() * 8 + m_renderer->decks() : 0);
}

void Player::setLoop(int64_t a, int64_t b)
{
    m_loopA = a;
    m_loopB = b;
}

int64_t Player::timelineOfFeed(int64_t feedIndex) const
{
    std::lock_guard lock(m_mapLock);
    const Jump* j = &m_jumps.front();
    for (const Jump& x : m_jumps)
        if (x.feedIndex <= feedIndex)
            j = &x;
    return j->time + (feedIndex - j->feedIndex) * m_speed;
}

int64_t Player::position() const
{
    if (!m_running)
        return m_startTime;
    if (m_scrub)
        return m_scrubTarget;
    const RenderPlanPtr plan = m_plan.load();
    const int64_t end = plan ? plan->length() : std::numeric_limits<int64_t>::max();
    int64_t played = m_playedFrames.load();
    const int64_t since = qpc100ns() - m_playedQpc.load();
    if (played > 0 && since > 0)
        played += std::min<int64_t>(since * m_rate / 10000000, m_rate / 5);
    if (arriving(played + m_latency)) { // not back to the old place while the new one is on its way
        std::lock_guard lock(m_mapLock);
        return std::clamp<int64_t>(m_wanted.at, 0, end);
    }
    return std::clamp<int64_t>(timelineOfFeed(played + m_latency), 0, end);
}

bool Player::scrub(int rate, int64_t from, QString* error)
{
    stop();
    m_scrubNext = true;
    return play(rate, from, -1, -1, -1, error);
}

void Player::noteDeckPeaks(const float (&peaks)[3][2][2])
{
    for (int k = 0; k < 3; ++k)
        for (int w = 0; w < 2; ++w)
            for (int c = 0; c < 2; ++c) {
                auto& v = m_deckPeaks[k][w][c];
                float was = v.load();
                while (peaks[k][w][c] > was && !v.compare_exchange_weak(was, peaks[k][w][c])) {
                }
            }
}

void Player::measureDecks(int64_t pos, int n)
{
    const ProgramPtr p = m_program.load();
    if (!p || p->decks.size() != 2 || n <= 0)
        return;
    float peaks[3][2][2];
    for (size_t k = 0; k < 2; ++k)
        ProgramRenderer::dryPeaks(p->decks[k], pos, n, peaks[k]);
    peaks[2][0][0] = peaks[2][0][1] = 0;
    float L[512], R[512];
    for (int done = 0; done < n; done += 512) {
        const int m = std::min(512, n - done);
        p->dry->render(pos + done, m, L, R);
        for (int i = 0; i < m; ++i) {
            peaks[2][0][0] = std::max(peaks[2][0][0], std::abs(L[i]));
            peaks[2][0][1] = std::max(peaks[2][0][1], std::abs(R[i]));
        }
    }
    const float level = p->master ? float(std::pow(10.0, p->master->masterGainDb / 20.0)) : 1.0f;
    for (int c = 0; c < 2; ++c)
        peaks[2][1][c] = peaks[2][0][c] * level;
    noteDeckPeaks(peaks);
}

void Player::takeDeckPeaks(float (&out)[3][2][2])
{
    for (int k = 0; k < 3; ++k)
        for (int w = 0; w < 2; ++w)
            for (int c = 0; c < 2; ++c)
                out[k][w][c] = m_deckPeaks[k][w][c].exchange(0);
}

void Player::renderScrub(float* out, int frames)
{
    constexpr int kBlock = 256;
    constexpr double kFastest = 2.5; // times the normal speed; beyond that it goes in short pieces
    const RenderPlanPtr plan = m_plan.load();
    const ChainParamsPtr params = m_params.load();
    const double reach = 0.06 * m_rate; // the sound is this far behind the hand at normal speed
    // n frames from `at`, the speed going from v0 to v1; returns where it ends
    const auto read = [&](double at, double v0, double v1, int n, float* L, float* R) {
        const double end = at + (v0 + v1) / 2 * n;
        const int64_t lo = int64_t(std::floor(std::min(at, end))) - 4;
        const int count = std::min(1024, int(int64_t(std::ceil(std::max(at, end))) + 5 - lo));
        float l[1024], r[1024];
        if (plan)
            plan->render(lo, count, l, r);
        else
            std::fill(l, l + count, 0.f), std::fill(r, r + count, 0.f);
        for (int i = 0; i < n; ++i) {
            const double v = v0 + (v1 - v0) * i / n;
            const int k = std::max(1, int(std::ceil(std::abs(v))));
            float sl = 0, sr = 0;
            for (int j = 0; j < k; ++j) {
                const double x = std::clamp(at + v * j / k - double(lo), 0.0, double(count - 2));
                const int a = int(x);
                const float u = float(x - a);
                sl += l[a] + (l[a + 1] - l[a]) * u;
                sr += r[a] + (r[a + 1] - r[a]) * u;
            }
            L[i] = sl / float(k);
            R[i] = sr / float(k);
            at += v;
        }
        return at;
    };
    for (int done = 0; done < frames;) {
        const int n = std::min(kBlock, frames - done);
        float L[kBlock], R[kBlock];
        const double away = double(m_scrubTarget.load()) - m_scrubAt, want = away / reach;
        m_scrubGrain -= n;
        const double cameFrom = m_scrubAt;
        const int hears = m_hearCount;
        if (hears > 0) {
            // Pieces of 0.2 s; a new one is faded in over the one before
            const int kFade = m_rate / 200, kOut = m_rate / 50;
            if (hears != m_heard && m_pieceFade >= kFade) {
                m_pieceBefore = m_piece;
                m_piece = {m_hearAt, m_rate / 5};
                m_pieceFade = 0;
            }
            if (hears != m_heard && m_pieceFade == 0)
                m_heard = hears;
            const auto take = [&](Piece& piece, float* l, float* r) {
                if (plan && piece.left > 0)
                    plan->render(piece.at, n, l, r);
                else
                    std::fill(l, l + n, 0.f), std::fill(r, r + n, 0.f);
                for (int i = 0; i < n; ++i) {
                    const float g = std::clamp(float(piece.left - i) / float(kOut), 0.f, 1.f);
                    l[i] *= g;
                    r[i] *= g;
                }
                piece.at += n;
                piece.left -= n;
            };
            if (m_piece.left > 0)
                measureDecks(m_piece.at, n);
            float L2[kBlock], R2[kBlock];
            take(m_piece, L, R);
            take(m_pieceBefore, L2, R2);
            for (int i = 0; i < n; ++i) {
                const float u = std::min(1.f, float(m_pieceFade + i) / float(kFade));
                L[i] = L[i] * u + L2[i] * (1 - u);
                R[i] = R[i] * u + R2[i] * (1 - u);
            }
            m_pieceFade = std::min(kFade, m_pieceFade + n);
        } else if (std::abs(want) > kFastest && m_scrubGrain <= 0) { // on to where the hand is now
            float L2[kBlock], R2[kBlock];
            read(m_scrubAt, m_scrubSpeed, m_scrubSpeed, n, L, R);
            const double dir = want > 0 ? 1 : -1;
            m_scrubAt = read(m_scrubAt + away - dir * reach, dir, dir, n, L2, R2);
            m_scrubSpeed = dir;
            m_scrubGrain = int(reach);
            for (int i = 0; i < n; ++i) {
                const float u = float(i + 1) / float(n);
                L[i] = L[i] * (1 - u) + L2[i] * u;
                R[i] = R[i] * (1 - u) + R2[i] * u;
            }
        } else {
            const double v = std::abs(away) < 1 ? 0 : std::clamp(want, -kFastest, kFastest);
            m_scrubAt = read(m_scrubAt, m_scrubSpeed, v, n, L, R);
            m_scrubSpeed = v;
        }
        // Quiet when the hand rests
        const double master = params ? std::pow(10.0, params->masterGainDb / 20.0) : 1.0;
        const float gain = float((hears > 0 ? 1.0 : std::min(1.0, std::abs(m_scrubSpeed) / 0.06)) * master);
        if (hears == 0 && m_scrubSpeed != 0)
            measureDecks(int64_t(std::min(cameFrom, m_scrubAt)), std::min(1024, int(std::abs(m_scrubAt - cameFrom)) + 1));
        int channels = 2;
        ChainParams::Matrix stage;
        if (params) {
            stage = params->channelMatrix();
            channels = params->outChannels == 1 ? 1 : 2;
        }
        for (int i = 0; i < n; ++i) {
            const float g = m_scrubGain + (gain - m_scrubGain) * float(i + 1) / float(n);
            float l = L[i] * g, r = R[i] * g;
            stage.apply(l, r);
            if (channels == 1) {
                l = params->monoMode == MonoMode::Mix ? 0.5f * (l + r) : params->monoMode == MonoMode::Left ? l : r;
                l = params->invertMono ? -l : l;
                r = l;
            }
            L[i] = std::clamp(l, -1.f, 1.f);
            R[i] = std::clamp(r, -1.f, 1.f);
            out[(done + i) * 2] = L[i];
            out[(done + i) * 2 + 1] = R[i];
        }
        m_scrubGain = gain;
        m_tap.write(L, R, n, channels);
        m_analyzer->process(L, R, n, channels);
        done += n;
    }
}

int Player::render(float* out, int frames)
{
    if (m_scrub) {
        renderScrub(out, frames);
        return frames;
    }
    constexpr int kBlock = 1024;
    float L[kBlock], R[kBlock];
    constexpr int kWide = kBlock * 8;
    float wideL[kWide], wideR[kWide];
    int written = 0;
    const RenderPlanPtr plan = m_plan.load();
    const ChainParamsPtr params = m_params.load();
    if (params && params != m_activeParams) {
        m_activeParams = params;
        m_chain->setParams(params);
    }
    if (m_renderer)
        m_renderer->setProgram(m_program.load());
    while (written < frames) {
        takeSeek();
        if (m_renderer)
            m_renderer->setTap(m_watch, &m_tap);
        const int64_t first = m_fedCount;
        const int n = std::min({kBlock, frames - written, kWide / std::abs(m_speed)});
        // Fill n frames of input, wrapping at the loop end.
        int filled = 0, programChannels = 2;
        if (m_speed != 1) {
            // Shuttle: |speed| frames become one (their average), read from the end when backward.
            const int k = std::abs(m_speed), wide = n * k;
            const bool back = m_speed < 0;
            if (plan)
                plan->render(back ? m_feedTime - wide : m_feedTime, wide, wideL, wideR);
            else
                std::fill(wideL, wideL + wide, 0.0f), std::fill(wideR, wideR + wide, 0.0f);
            for (int i = 0; i < n; ++i) {
                float l = 0, r = 0;
                const int at = (back ? n - 1 - i : i) * k;
                for (int j = 0; j < k; ++j) {
                    l += wideL[at + j];
                    r += wideR[at + j];
                }
                L[i] = l / float(k);
                R[i] = r / float(k);
            }
            {
                const int64_t heard = m_feedTime - int64_t(m_latency) * m_speed;
                measureDecks(back ? heard - wide : heard, wide);
            }
            programChannels = m_chain->process(L, R, n, m_feedTime, 0, m_speed);
            m_feedTime += int64_t(n) * m_speed;
            m_fedCount += n;
            filled = n;
        }
        while (filled < n) {
            int take = n - filled;
            const int64_t a = m_loopA, b = m_loopB;
            const bool looping = a >= 0 && b > a;
            if (looping && m_feedTime < b && m_feedTime + take > b)
                take = int(b - m_feedTime);
            const int64_t stopAt = m_stopAt;
            if (!looping && stopAt >= 0 && m_feedTime < stopAt && m_feedTime + take > stopAt)
                take = int(stopAt - m_feedTime);
            if (m_renderer)
                programChannels = m_renderer->process(looping || stopAt < 0 || m_feedTime < stopAt ? m_feedTime : std::numeric_limits<int64_t>::max() / 4, L + filled, R + filled, take);
            else if (plan && (looping || stopAt < 0 || m_feedTime < stopAt))
                plan->render(m_feedTime, take, L + filled, R + filled);
            else // after the stop point: silence (the end is cut, as on export)
                std::fill(L + filled, L + filled + take, 0.0f), std::fill(R + filled, R + filled + take, 0.0f);
            if (!m_renderer)
                programChannels = m_chain->process(L + filled, R + filled, take, m_feedTime);
            filled += take;
            m_fedCount += take;
            m_feedTime += take;
            if (looping && m_feedTime == b) {
                m_feedTime = a;
                std::lock_guard lock(m_mapLock);
                m_jumps.push_back(Jump{m_fedCount, a});
                if (m_jumps.size() > 64)
                    m_jumps.erase(m_jumps.begin(), m_jumps.begin() + 32);
            }
        }
        m_feedNow = m_feedTime;
        fadeSplices(first, L, R, n);
        const int channels = programChannels;
        const Chain* seen = m_renderer ? m_renderer->chain(m_watch) : m_chain.get();
        m_gr[0] = seen ? seen->gateReductionDb() : 0.f;
        m_gr[1] = seen ? seen->compReductionDb() : 0.f;
        m_gr[2] = seen ? seen->deEssReductionDb() : 0.f;
        m_gr[3] = seen ? seen->limReductionDb() : 0.f;
        m_gr[4] = seen && seen->ditherSilenced() ? 1.f : 0.f;
        int start = 0;
        if (m_skip > 0) {
            start = int(std::min<int64_t>(m_skip, n));
            m_skip -= start;
        }
        if (m_renderer && start < n)
            noteDeckPeaks(m_renderer->peaks());
        const int count = n - start;
        if (count > 0) {
            m_analyzer->process(L + start, R + start, count, channels);
            for (int i = 0; i < count; ++i) {
                out[(written + i) * 2] = L[start + i];
                out[(written + i) * 2 + 1] = R[start + i];
            }
            written += count;
        }
    }
    return written;
}

} // namespace tc
