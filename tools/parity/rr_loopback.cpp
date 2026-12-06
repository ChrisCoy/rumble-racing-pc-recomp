// rr_loopback: capture the audio of ONE process (and its children) with WASAPI process loopback (Win10 2004+).
// Used by tools/parity to record PCSX2's output without the rest of the desktop's sounds.
//
//   rr_loopback --pid <pid> --out <file.wav> [--seconds N]
//   rr_loopback --system [--pid <pid>] --out <file.wav> [--seconds N]
//
// Process loopback needs Windows build >= 20348 (Win11 / Server 2022); on older builds (Win10 19045) activation
// succeeds but delivers silence. --system records the default render endpoint instead (classic loopback): keep
// other apps quiet while recording. --pid then only ends the recording when that process exits.
//
// Stops after N seconds, when <file.wav>.stop appears, or when the target process exits. Writes 16-bit stereo
// 48 kHz PCM. Device-position gaps (no packets while the process is silent) are zero-filled, so sample index is
// linear in time. A sidecar <file.wav>.json records the QPC time (100 ns units, same clock as
// QueryPerformanceCounter scaled to 1e7) of sample 0 so callers can place wall-clock marks on the recording.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <audioclient.h>
#include <mmreg.h>
#include <propidl.h>
#include <mmdeviceapi.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

// --- definitions missing from the mingw headers (audioclientactivationparams.h) ---
enum ActType { kActDefault = 0, kActProcessLoopback = 1 };
enum LoopMode { kIncludeTree = 0, kExcludeTree = 1 };
struct LoopParams { DWORD target_pid; LoopMode mode; };
struct ActParams { ActType type; LoopParams loopback; };

const IID kIID_IAudioClient = {0x1CB9AD4C, 0xDBFA, 0x4c32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
const IID kIID_IAudioCaptureClient = {0xC8ADBD64, 0xE71E, 0x48a0, {0xA4, 0xDE, 0x18, 0x5C, 0x39, 0x5C, 0xD3, 0x17}};
const IID kIID_Handler = {0x41D949AB, 0x9862, 0x444A, {0x80, 0xF6, 0xC2, 0x61, 0x33, 0x4D, 0xA5, 0xEB}};
const IID kIID_Agile = {0x94ea2b94, 0xe9cc, 0x49e0, {0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90}};
const IID kIID_IUnknown = {0x00000000, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

struct AsyncOp;  // IActivateAudioInterfaceAsyncOperation
struct AsyncOpVtbl {
    HRESULT(STDMETHODCALLTYPE* QueryInterface)(AsyncOp*, REFIID, void**);
    ULONG(STDMETHODCALLTYPE* AddRef)(AsyncOp*);
    ULONG(STDMETHODCALLTYPE* Release)(AsyncOp*);
    HRESULT(STDMETHODCALLTYPE* GetActivateResult)(AsyncOp*, HRESULT*, IUnknown**);
};
struct AsyncOp { AsyncOpVtbl* vtbl; };

// Hand-rolled IActivateAudioInterfaceCompletionHandler (+ IAgileObject so it is called on an MTA thread).
struct Handler;
struct HandlerVtbl {
    HRESULT(STDMETHODCALLTYPE* QueryInterface)(Handler*, REFIID, void**);
    ULONG(STDMETHODCALLTYPE* AddRef)(Handler*);
    ULONG(STDMETHODCALLTYPE* Release)(Handler*);
    HRESULT(STDMETHODCALLTYPE* ActivateCompleted)(Handler*, AsyncOp*);
};
struct Handler {
    HandlerVtbl* vtbl;
    std::atomic<ULONG> refs{1};
    HANDLE done = nullptr;
    HRESULT hr = E_FAIL;
    IAudioClient* client = nullptr;
};

HRESULT STDMETHODCALLTYPE h_qi(Handler* h, REFIID riid, void** out) {
    if (IsEqualIID(riid, kIID_IUnknown) || IsEqualIID(riid, kIID_Handler) || IsEqualIID(riid, kIID_Agile)) {
        *out = h;
        h->refs.fetch_add(1);
        return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
}
ULONG STDMETHODCALLTYPE h_addref(Handler* h) { return h->refs.fetch_add(1) + 1; }
ULONG STDMETHODCALLTYPE h_release(Handler* h) { return h->refs.fetch_sub(1) - 1; }  // stack object, never freed
HRESULT STDMETHODCALLTYPE h_completed(Handler* h, AsyncOp* op) {
    IUnknown* unk = nullptr;
    HRESULT act = E_FAIL;
    HRESULT hr = op->vtbl->GetActivateResult(op, &act, &unk);
    if (SUCCEEDED(hr)) hr = act;
    if (SUCCEEDED(hr) && unk) {
        hr = unk->QueryInterface(kIID_IAudioClient, reinterpret_cast<void**>(&h->client));
        unk->Release();
    }
    h->hr = hr;
    SetEvent(h->done);
    return S_OK;
}
HandlerVtbl g_handler_vtbl = {h_qi, h_addref, h_release, h_completed};

typedef HRESULT(WINAPI* ActivateFn)(LPCWSTR, REFIID, PROPVARIANT*, void*, AsyncOp**);

void write_wav_header(FILE* f, uint32_t frames) {
    const uint32_t data = frames * 4;
    const uint32_t riff = 36 + data;
    const uint16_t fmt_tag = 1, ch = 2, bits = 16, align = 4;
    const uint32_t rate = 48000, bps = 48000 * 4, fmt_len = 16;
    std::fseek(f, 0, SEEK_SET);
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&riff, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f);
    std::fwrite(&fmt_len, 4, 1, f); std::fwrite(&fmt_tag, 2, 1, f); std::fwrite(&ch, 2, 1, f);
    std::fwrite(&rate, 4, 1, f); std::fwrite(&bps, 4, 1, f); std::fwrite(&align, 2, 1, f); std::fwrite(&bits, 2, 1, f);
    std::fwrite("data", 1, 4, f); std::fwrite(&data, 4, 1, f);
}

bool file_exists(const std::string& p) { return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

} // namespace

int main(int argc, char** argv) {
    DWORD pid = 0;
    std::string out;
    double seconds = 600.0;
    bool system_mode = false;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--system")) { system_mode = true; continue; }
        if (i + 1 >= argc) break;
        if (!std::strcmp(argv[i], "--pid")) pid = static_cast<DWORD>(std::strtoul(argv[i + 1], nullptr, 0));
        else if (!std::strcmp(argv[i], "--out")) out = argv[i + 1];
        else if (!std::strcmp(argv[i], "--seconds")) seconds = std::atof(argv[i + 1]);
        ++i;
    }
    if ((!pid && !system_mode) || out.empty()) {
        std::fprintf(stderr, "usage: rr_loopback (--pid <pid> | --system [--pid <pid>]) --out <file.wav> [--seconds N]\n");
        return 2;
    }
    const std::string stop_file = out + ".stop";
    DeleteFileA(stop_file.c_str());
    HANDLE proc = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;

    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IAudioClient* client = nullptr;
    HRESULT hr = S_OK;
    if (system_mode) {
        IMMDeviceEnumerator* en = nullptr;
        IMMDevice* dev = nullptr;
        const CLSID clsid_enum = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
        const IID iid_enum = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
        hr = CoCreateInstance(clsid_enum, nullptr, CLSCTX_ALL, iid_enum,
                              reinterpret_cast<void**>(&en));
        if (SUCCEEDED(hr)) hr = en->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
        if (SUCCEEDED(hr)) hr = dev->Activate(kIID_IAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
        if (dev) dev->Release();
        if (en) en->Release();
        if (FAILED(hr) || !client) {
            std::fprintf(stderr, "default endpoint failed 0x%08lx\n", static_cast<unsigned long>(hr));
            return 3;
        }
    } else {
    HMODULE mm = LoadLibraryW(L"Mmdevapi.dll");
    auto activate = mm ? reinterpret_cast<ActivateFn>(GetProcAddress(mm, "ActivateAudioInterfaceAsync")) : nullptr;
    if (!activate) { std::fprintf(stderr, "ActivateAudioInterfaceAsync unavailable\n"); return 3; }

    ActParams params{};
    params.type = kActProcessLoopback;
    params.loopback.target_pid = pid;
    params.loopback.mode = kIncludeTree;
    PROPVARIANT pv{};
    pv.vt = VT_BLOB;
    pv.blob.cbSize = sizeof params;
    pv.blob.pBlobData = reinterpret_cast<BYTE*>(&params);

    Handler h;
    h.vtbl = &g_handler_vtbl;
    h.done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    AsyncOp* op = nullptr;
    hr = activate(L"VAD\\Process_Loopback", kIID_IAudioClient, &pv, &h, &op);
    if (FAILED(hr)) { std::fprintf(stderr, "activate failed 0x%08lx\n", static_cast<unsigned long>(hr)); return 3; }
    WaitForSingleObject(h.done, 10000);
    if (op) op->vtbl->Release(op);
    if (FAILED(h.hr) || !h.client) { std::fprintf(stderr, "activation result 0x%08lx\n", static_cast<unsigned long>(h.hr)); return 3; }
    client = h.client;
    }

    WAVEFORMATEX fmt{};
    fmt.wFormatTag = WAVE_FORMAT_PCM;
    fmt.nChannels = 2;
    fmt.nSamplesPerSec = 48000;
    fmt.wBitsPerSample = 16;
    fmt.nBlockAlign = 4;
    fmt.nAvgBytesPerSec = 48000 * 4;
    // endpoint loopback does not signal events reliably: poll (the loop below waits <= 50 ms anyway)
    const DWORD flags = AUDCLNT_STREAMFLAGS_LOOPBACK | (system_mode ? 0u : AUDCLNT_STREAMFLAGS_EVENTCALLBACK) |
                        0x80000000u /*AUTOCONVERTPCM*/ | 0x08000000u /*SRC_DEFAULT_QUALITY*/;
    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 2000000 /*200 ms*/, 0, &fmt, nullptr);
    if (FAILED(hr)) { std::fprintf(stderr, "Initialize failed 0x%08lx\n", static_cast<unsigned long>(hr)); return 3; }
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!system_mode) client->SetEventHandle(ev);
    IAudioCaptureClient* cap = nullptr;
    hr = client->GetService(kIID_IAudioCaptureClient, reinterpret_cast<void**>(&cap));
    if (FAILED(hr)) { std::fprintf(stderr, "GetService failed 0x%08lx\n", static_cast<unsigned long>(hr)); return 3; }

    FILE* f = std::fopen(out.c_str(), "wb");
    if (!f) { std::fprintf(stderr, "cannot write %s\n", out.c_str()); return 3; }
    write_wav_header(f, 0);

    LARGE_INTEGER freq, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    const uint64_t start_qpc100 = static_cast<uint64_t>(now.QuadPart * 10000000.0 / freq.QuadPart);
    client->Start();
    std::printf("RECORDING pid=%lu%s\n", static_cast<unsigned long>(pid), system_mode ? " system" : "");
    std::fflush(stdout);

    uint64_t written = 0;            // frames written to the file
    bool have_origin = false;
    uint64_t origin_qpc100 = start_qpc100;
    std::vector<int16_t> zeros(4800 * 2, 0);
    const ULONGLONG t0 = GetTickCount64();
    for (;;) {
        WaitForSingleObject(ev, 50);
        for (;;) {
            UINT32 n = 0;
            if (FAILED(cap->GetNextPacketSize(&n)) || n == 0) break;
            BYTE* data = nullptr;
            DWORD fl = 0;
            UINT64 devpos = 0, qpc = 0;
            if (FAILED(cap->GetBuffer(&data, &n, &fl, &devpos, &qpc))) break;
            if (!have_origin) {
                // place sample 0 at the capture start; zero-fill up to this first packet
                have_origin = true;
                origin_qpc100 = start_qpc100;
            }
            // target position of this packet from its QPC timestamp (robust to missing packets)
            const int64_t target = qpc > origin_qpc100
                ? static_cast<int64_t>((qpc - origin_qpc100) * 48000 / 10000000ull) : static_cast<int64_t>(written);
            // only fill real gaps (> 20 ms); jitter below that is ignored to keep packets contiguous
            if (target > static_cast<int64_t>(written) + 960) {
                uint64_t gap = static_cast<uint64_t>(target) - written;
                while (gap) {
                    const uint64_t c = gap > 4800 ? 4800 : gap;
                    std::fwrite(zeros.data(), 4, c, f);
                    gap -= c;
                    written += c;
                }
            }
            if (fl & AUDCLNT_BUFFERFLAGS_SILENT) {
                uint64_t left = n;
                while (left) {
                    const uint64_t c = left > 4800 ? 4800 : left;
                    std::fwrite(zeros.data(), 4, c, f);
                    left -= c;
                }
            } else {
                std::fwrite(data, 4, n, f);
            }
            written += n;
            cap->ReleaseBuffer(n);
        }
        if ((GetTickCount64() - t0) / 1000.0 >= seconds) break;
        if (file_exists(stop_file)) break;
        if (proc && WaitForSingleObject(proc, 0) == WAIT_OBJECT_0) break;
    }
    client->Stop();
    write_wav_header(f, static_cast<uint32_t>(written));
    std::fclose(f);
    DeleteFileA(stop_file.c_str());
    const std::string side = out + ".json";
    if (FILE* j = std::fopen(side.c_str(), "w")) {
        std::fprintf(j, "{\"sample_rate\": 48000, \"frames\": %llu, \"origin_qpc100\": %llu, \"qpc_freq\": %lld}\n",
                     static_cast<unsigned long long>(written), static_cast<unsigned long long>(origin_qpc100),
                     static_cast<long long>(freq.QuadPart));
        std::fclose(j);
    }
    std::printf("DONE frames=%llu\n", static_cast<unsigned long long>(written));
    cap->Release();
    client->Release();
    CoUninitialize();
    return 0;
}
