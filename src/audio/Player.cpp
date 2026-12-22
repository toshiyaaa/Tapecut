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
#include <future>

namespace tc {

namespace {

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

bool Player::play(int rate, int64_t from, int64_t loopA, int64_t loopB, int64_t stopAt, QString* error)
{
    stop();
    m_rate = rate;
    m_latency = Chain::latencyFor(rate);
    m_chain = std::make_unique<Chain>(rate);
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
    m_feedTime = from - m_latency;
    m_fedCount = 0;
    m_skip = 2LL * m_latency;
    {
        std::lock_guard lock(m_mapLock);
        m_jumps.assign(1, Jump{0, m_feedTime});
    }
    m_playedFrames = 0;
    m_playedQpc = qpc100ns();
    m_startTime = from;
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
            if (SUCCEEDED(renderClient->GetBuffer(bufferFrames, &data))) {
                render(reinterpret_cast<float*>(data), int(bufferFrames));
                renderClient->ReleaseBuffer(bufferFrames, 0);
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
                const UINT32 avail = bufferFrames - padding;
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
                if (!looping && plan && timelineOfFeed(m_playedFrames + m_latency) >= endAt) {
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
                    if (m_thread.joinable()) m_thread.join();
                    m_running = false;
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
    return true;
}

void Player::stop()
{
    m_stop = true;
    if (m_thread.joinable())
        m_thread.join();
    m_running = false;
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
    return j->time + (feedIndex - j->feedIndex);
}

int64_t Player::position() const
{
    if (!m_running)
        return m_startTime;
    int64_t played = m_playedFrames.load();
    const int64_t since = qpc100ns() - m_playedQpc.load();
    if (played > 0 && since > 0)
        played += std::min<int64_t>(since * m_rate / 10000000, m_rate / 5);
    return std::max<int64_t>(0, timelineOfFeed(played + m_latency));
}

int Player::render(float* out, int frames)
{
    constexpr int kBlock = 1024;
    float L[kBlock], R[kBlock];
    int written = 0;
    const RenderPlanPtr plan = m_plan.load();
    const ChainParamsPtr params = m_params.load();
    if (params && params != m_activeParams) {
        m_activeParams = params;
        m_chain->setParams(params);
    }
    while (written < frames) {
        const int n = std::min(kBlock, frames - written);
        // Fill n frames of input, wrapping at the loop end.
        int filled = 0;
        while (filled < n) {
            int take = n - filled;
            const int64_t a = m_loopA, b = m_loopB;
            const bool looping = a >= 0 && b > a;
            if (looping && m_feedTime < b && m_feedTime + take > b)
                take = int(b - m_feedTime);
            const int64_t stopAt = m_stopAt;
            if (!looping && stopAt >= 0 && m_feedTime < stopAt && m_feedTime + take > stopAt)
                take = int(stopAt - m_feedTime);
            if (plan && (looping || stopAt < 0 || m_feedTime < stopAt))
                plan->render(m_feedTime, take, L + filled, R + filled);
            else // after the stop point: silence (the end is cut, as on export)
                std::fill(L + filled, L + filled + take, 0.0f), std::fill(R + filled, R + filled + take, 0.0f);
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
        const int channels = m_chain->process(L, R, n);
        int start = 0;
        if (m_skip > 0) {
            start = int(std::min<int64_t>(m_skip, n));
            m_skip -= start;
        }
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
