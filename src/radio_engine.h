#pragma once
// Complete native GTA VI 1.0.2.1 radio engine for LocalRadio.asi.
// Verified offsets & MIT-licensed hook architecture credited to c4k3ss/GTA-VI-Spotify-Radio.
//
// Features:
//   - Clones idle wheel station (VCRR 0xA7E557A1) as "LOCAL RADIO" (no Spotify account!)
//   - Registers wheel UI row via FN_ROW_SCAN (0x2462970)
//   - Self-contained silence guard on station::create_stream (0x245E150)
//   - audWavePlayer vtable slot 0 PCM injection (0x65F4E20 -> 0x34EB0):
//     full 3D audio in cars, motorcycles, headphones, AND world radios!
//   - Matches native radio loudness via carrier headroom (+0xEC) + overlap muting
//   - Live station name, song title, and artist on the wheel & banner (chained with VISE!)
//   - Live 256x256 RGBA8 linear D3D12 wheel icon & embedded cover art swapping!
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <atomic>
#include <vector>
#include <mutex>
#include <functional>
#include "game_hooks.h"

namespace lr {

static void (*g_logFn)(const char*, ...) = nullptr;

// --- Verified GTA VI Xbox Series 1.0.2.1 (b99f876b) offsets ---
namespace off {
    constexpr uintptr_t GLOBAL_R       = 0x0AB5CDF8;
    constexpr uintptr_t VTABLE_R       = 0x061DA110;
    constexpr uintptr_t O_TAB          = 0x08;
    constexpr uintptr_t O_TAB_CNT      = 0x10;
    constexpr uintptr_t O_LIST         = 0x40;
    constexpr uintptr_t O_COUNT        = 0x840;
    constexpr uintptr_t O_WHEEL        = 0x964;
    constexpr uintptr_t O_CHANGE       = 0x978;
    constexpr uintptr_t O_CUR          = 0xF60;
    constexpr uintptr_t O_PLAYER_VEH   = 0xF90;
    constexpr uintptr_t O_ON           = 0x1000;
    constexpr uintptr_t FN_VEH_EMITTER = 0x00643E10;
    constexpr uintptr_t EM_STATION     = 0x1C0;
    constexpr uintptr_t EM_STATE       = 0x38C;

    constexpr uintptr_t ST_SOUND_ID    = 0x08;
    constexpr uintptr_t ST_ASSET       = 0x360;
    constexpr uintptr_t ST_SLOT        = 0x61C;
    constexpr size_t    ST_SIZE        = 0x670;
    constexpr size_t    AS_OFF         = 0x700;
    constexpr size_t    AS_MAX         = 0x400;
    constexpr size_t    AS_EFFECT      = 0x2C;
    constexpr size_t    NAME_OFF       = 0xE00;
    constexpr size_t    NAME_MAX       = 0x100;
    constexpr size_t    ROW_SIZE       = 0x18;

    constexpr uint32_t  TEMPLATE_VCRR  = 0xA7E557A1;
    constexpr uint32_t  HASH_ON_DEMAND = 0x48548C26; // ST141_OD (sound_id = 0x99)
    constexpr uintptr_t G_OD_ARR_CNT   = 0x075A0E3C;
    constexpr uintptr_t G_OD_ARR_PTR   = 0x075A0E40;
    constexpr uint32_t  NO_TEXT        = 0xA4CB4487;
    constexpr uintptr_t FN_ROW_SCAN    = 0x02462970;
    constexpr uintptr_t FN_CREATE_STR  = 0x0245E150;
    constexpr uintptr_t FN_OD_PLAY     = 0x024618B0; // (st, u32* epHash)
    constexpr uintptr_t FN_OD_STOP     = 0x02461AB0; // (st, u32* epHash)
    constexpr uintptr_t FN_OD_MARK     = 0x024629C0; // (R, u32 hash)
    constexpr uintptr_t FN_OD_STREAM   = 0x02461E60; // (st, double, u8, obj)
    constexpr uintptr_t FN_OD_CHK      = 0x02461D10; // (st, u32 epHash) -> bool
    constexpr uintptr_t FN_OD_EP_CHK2  = 0x02460C30; // (st, u32 epHash) -> bool
    constexpr uintptr_t FN_OD_PREP        = 0x04C10370; // (u32 showHash, u32 epHash, u32 a3, u32 a4)
    constexpr uintptr_t FN_GET_STATION    = 0x009C9040; // (mgr, u32 hash) -> audRadioStation*
    constexpr uintptr_t FN_OD_GET_HASH    = 0x04C08F20; // (u32* outHash, u32 stHash)
    constexpr uintptr_t FN_OD_ELAPSED     = 0x04C08E80; // (u32 stHash) -> float
    constexpr uintptr_t FN_OD_DURATION    = 0x04C08F70; // (u32 stHash) -> float
    constexpr uintptr_t FN_OD_REMAINING   = 0x04C08ED0; // (u32 stHash) -> float
    constexpr uintptr_t FN_OD_SEEK_ABS    = 0x04C02A60; // (u32 stHash, float targetSec) -> u8
    constexpr uintptr_t FN_OD_SEEK_REL    = 0x04C029F0; // (u32 stHash, float deltaSec) -> u8
    constexpr uintptr_t FN_OD_SEEK_STR    = 0x02460B30; // (uintptr_t st, double targetSec) -> u8
    constexpr uintptr_t FN_OD_STREAM_SNAP = 0x02460180; // (uintptr_t st, uintptr_t outSnap)

    // 4 call sites of 0x0375D280 (hooked by Poormaz Persian patch -> chain in front cleanly!)
    constexpr uintptr_t UTF8_TEXT_SITES[4] = { 0x00B85D1D, 0x012B7D28, 0x01CD529F, 0x0375E623 };
    constexpr uintptr_t POORMAZ_LABEL_SITE = 0x00C3F49E; // call 0x7FFC65AE0010 -> mov rax, winmm+0x34D0

    constexpr uintptr_t VT_WAVE_PLAYER = 0x065F4E20;
    constexpr uintptr_t FN_GENERATE    = 0x00034EB0;
    constexpr uintptr_t G_OUT          = 0x0A923120;
    constexpr uintptr_t G_AUDIO        = 0x0A924088;
    constexpr uintptr_t OUT_BUFS       = 0x28;
    constexpr uintptr_t AUDIO_TICK     = 0x1548;
    constexpr uintptr_t WP_SLOTS       = 0x08;
    constexpr uintptr_t WP_SOUND_ID    = 0x34;
    constexpr uintptr_t WP_CHANNELS    = 0x78;
    constexpr uintptr_t WP_HEADROOM    = 0xEC;

    constexpr uintptr_t FN_TITLE_KEY        = 0x04C0BBD0;
    constexpr uintptr_t FN_ARTIST_KEY       = 0x04C0BD00;
    constexpr uintptr_t FN_TITLE_STR_KEY    = 0x04C0BC70;
    constexpr uintptr_t FN_ARTIST_STR_KEY   = 0x04C0BDA0;
    constexpr uintptr_t FN_TEXT_RESOLVE     = 0x037580D0;
    constexpr uintptr_t VT_TEXT             = 0x06501A20;
    constexpr uintptr_t VT_TEXT_FIRST       = 0x03756740;

    constexpr uintptr_t FN_TLS_INIT    = 0x055DB994;
    constexpr uintptr_t G_TLS_INDEX    = 0x06E08B2C;
    constexpr uintptr_t FN_CREATE_TEX  = 0x05204E60;
    constexpr uintptr_t FN_LOOKUP_TEX  = 0x04F66960;
    constexpr uintptr_t FN_LOADED_TEX  = 0x013B8A20;
    constexpr uintptr_t FN_SLOT_ALLOC  = 0x055CC180;
    constexpr uintptr_t G_SLOTS        = 0x09C3E108;
    constexpr uintptr_t G_SLOT_N       = 0x092A7F4C;
    constexpr uintptr_t G_SLOT_USED    = 0x09C3E118;
    constexpr uintptr_t G_DESC         = 0x09C3E1D0;
    constexpr uint64_t  DESC_CLASS     = 0x10;
    constexpr uintptr_t LOOKUP_SITE_1  = 0x015BE97C;
    constexpr uintptr_t LOOKUP_SITE_2  = 0x04037A2D;
    constexpr uintptr_t LOOKUP_SITE_3  = 0x01969981;
    constexpr uintptr_t LOADED_SITE_1  = 0x013B88DC;
    constexpr uintptr_t LOADED_SITE_2  = 0x022CAD08;
    constexpr uintptr_t LOADED_SITE_3  = 0x015BE7A6;

    // Managed GameUI GC VM allocators & write barrier
    constexpr uintptr_t FN_GC_ALLOC_OBJ = 0x007CD470;
    constexpr uintptr_t FN_GC_ALLOC_ARR = 0x00AEB590;
    constexpr uintptr_t G_GC_NURSERY    = 0x0ABCE178;
    constexpr uintptr_t G_GC_HEAP_BASE  = 0x0ABCE1E8;
    constexpr uintptr_t G_GC_CARD_TABLE = 0x0ABCE1F8;
    constexpr uintptr_t MT_DELEGATE_OFF = 0x0ABC3DC0;

    // Native Carousel / UI bridge (car38+0x08)
    constexpr uintptr_t FN_CAR_RESET    = 0x02301B00; // (vt2, u8 flag)
    constexpr uintptr_t FN_CAR_INSERT   = 0x02301C40; // (vt2, int idx, int cnt)
    constexpr uintptr_t FN_CAR_REMOVE   = 0x02301CA0; // (vt2, int idx, int cnt)
    constexpr uintptr_t FN_CAR_NOTIFY   = 0x05BA9920; // (vt1, int start, int cnt, u8 flag, int reason)
    constexpr uintptr_t FN_CAR_COMMIT   = 0x02303BC0; // (vt0)
    constexpr uintptr_t FN_CAR_SETCNT   = 0x05A0EC50; // (vt1, int cnt)
}

inline uint32_t Joaat(const char* s) {
    uint32_t h = 0;
    while (*s) {
        uint8_t c = static_cast<uint8_t>(*s++);
        if (c >= 'A' && c <= 'Z') c = static_cast<uint8_t>(c - 'A' + 'a');
        h += c;
        h += (h << 10);
        h ^= (h >> 6);
    }
    h += (h << 3);
    h ^= (h >> 11);
    h += (h << 15);
    return h;
}

// Unique identifiers for Hormoz Wave custom radio channels (distinct from Spotify / vi_radio.asi!)
constexpr size_t   kMaxRadioChannels = 64;
constexpr uint32_t kRcHashBase   = 0x7A4D9B13u; // +0..63 custom FM channels
constexpr uint32_t kNameKeyBase  = 0x5C8E3A00u; // +0..63 channel name keys
constexpr uint32_t kKeyStride    = 8;
constexpr uint32_t kTitleBase       = 0x3A71B000u; // + s*8 + gen(0..7), 512 keys total
constexpr uint32_t kArtistBase      = 0x3A71B400u; // + s*8 + gen(0..7), 512 keys total
constexpr uint32_t kOdNowTitleBase  = 0x3A71B800u; // + gen(0..7) active On-Demand track title
constexpr uint32_t kOdNowArtistBase = 0x3A71B810u; // + gen(0..7) active On-Demand track artist
constexpr uint64_t kOwnIconBase  = 0xE2A4B6C8D0193700ULL; // +0..63 wheel icon keys
constexpr uint32_t kOdTitleBase = 0x3B800000u; // up to 512 dynamic album/track strings
constexpr uint32_t kOdMaxText   = 512;
constexpr uint64_t kOdIconBase  = 0xE3A0000000000000ULL; // +0..63 dynamic album cover icons
constexpr uint32_t kOdMaxIcons  = 64;
constexpr size_t   kArtW       = 256;
constexpr size_t   kArtH       = 256;
constexpr size_t   kArtBytes   = kArtW * kArtH * 4;
constexpr size_t   kFrames     = 256;
constexpr size_t   kRingFrames = 1 << 16; // 1.37 s @ 48 kHz
constexpr uint32_t kPreroll    = 2880;    // 60 ms
constexpr uint32_t kBufMax     = 0x200;

// --- Shared engine state ---
inline std::atomic<uintptr_t> g_image{ 0 };
inline std::atomic<size_t>    g_numStations{ 0 };
inline std::atomic<uintptr_t> g_odStation{ 0 };
inline std::atomic<bool>      g_odActive{ false };
inline std::atomic<uint32_t>  g_odActiveShowHash{ 0 };
inline std::atomic<uint32_t>  g_odActiveEpHash{ 0 };
inline std::atomic<uint32_t>  g_odPosMs{ 0 };
inline std::atomic<uint32_t>  g_odDurMs{ 0 };
inline std::atomic<int64_t>   g_odSeekAbsMs{ -1 };
inline std::atomic<int64_t>   g_odSeekDeltaMs{ 0 };
inline std::atomic<uintptr_t> g_guardPage{ 0 };
inline std::atomic<uintptr_t> g_hookCursor{ 0 };
inline std::atomic<bool>      g_worldRadios{ true };
inline std::atomic<bool>      g_paused{ false };
inline std::atomic<float>     g_userGain{ 1.0f };
inline std::atomic<uint64_t>  g_lastHitTickMs{ 0 };
inline std::atomic<uint64_t>  g_waveHits{ 0 };

// Optional F9 On-Demand / Podcast live tracer (lock-free SPSC ring drained on MainWorker)
struct TraceEvt {
    uint8_t  kind;     // 1=TEX_LOOKUP, 2=TEX_LOADED, 3=TEXT_RESOLVE, 4=WAVE_ID
    uint8_t  extra;
    uint16_t extra16;
    uint32_t retRva;
    uint64_t key;
    uint32_t val;
    char     text[48];
};
inline std::atomic<bool>     g_traceOn{ false };
inline std::atomic<uint32_t> g_traceW{ 0 };
inline std::atomic<uint32_t> g_traceR{ 0 };
inline TraceEvt              g_traceBuf[1024];

inline void PushTraceEvt(uint8_t kind, uint64_t key, uint32_t retRva, uint32_t val = 0, uint8_t extra = 0, uint16_t extra16 = 0, const char* txt = nullptr) {
    if (!g_traceOn.load(std::memory_order_relaxed)) return;
    uint32_t w = g_traceW.fetch_add(1, std::memory_order_relaxed);
    TraceEvt& e = g_traceBuf[w & 1023];
    e.kind = kind;
    e.extra = extra;
    e.extra16 = extra16;
    e.retRva = retRva;
    e.key = key;
    e.val = val;
    e.text[0] = 0;
    if (txt) {
        size_t n = 0;
        while (n < 47 && txt[n]) { e.text[n] = txt[n]; n++; }
        e.text[n] = 0;
    }
}

inline void SafeCopyResolvedText(uintptr_t obj, char out[48]) {
    out[0] = 0;
    if (!obj) return;
    __try {
        uintptr_t p = *reinterpret_cast<const uintptr_t*>(obj + 8);
        if (p && p > 0x10000) {
            const char* s = reinterpret_cast<const char*>(p);
            size_t n = 0;
            while (n < 47 && s[n]) { out[n] = s[n]; n++; }
            out[n] = 0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = 0;
    }
}

// Ring buffer (stereo float32 interleaved, relaxed atomics)
static std::atomic<uint32_t> g_ring[kRingFrames * 2];
static std::atomic<uint32_t> g_ringW{ 0 };
static std::atomic<uint32_t> g_ringR{ 0 };
static std::atomic<bool>     g_primed{ false };
static std::atomic<bool>     g_ringClear{ false };
static float                 g_blk[2][kFrames * 3] = {};
static std::atomic<uint32_t> g_blkClock{ 0xFFFFFFFF };
static std::atomic<uint32_t> g_blkReady{ 0xFFFFFFFF };
static std::atomic<uintptr_t> g_soloWp{ 0 };
static std::atomic<uintptr_t> g_muteWp{ 0 };
static std::atomic<uint32_t>  g_tickAt{ 0xFFFFFFFF };
static std::atomic<uint32_t>  g_tickN{ 0 };
static std::atomic<uintptr_t> g_tickWp[2];
static std::atomic<uint32_t>  g_tickH[2];

// Per-channel custom radio station state (up to kMaxRadioChannels = 64 channels)
struct RadioStationSlot {
    uint32_t hash = 0;
    uint32_t nameKey = 0;
    uint64_t iconKey = 0;
    std::atomic<uintptr_t> page{ 0 };
    std::atomic<uintptr_t> row{ 0 };
    std::atomic<uintptr_t> titleObj{ 0 };
    std::atomic<uintptr_t> artistObj{ 0 };
    std::atomic<uintptr_t> nameObj{ 0 };
    uintptr_t titleBuf = 0;
    uintptr_t artistBuf = 0;
    uintptr_t nameUiBuf = 0;
    uint32_t* songGen = nullptr;

    std::atomic<uintptr_t> iconEntry{ 0 };
    std::atomic<uintptr_t> iconSlot{ 0 };
    std::atomic<uintptr_t> iconTex{ 0 };
    std::atomic<uintptr_t> iconRecord{ 0 };
    std::atomic<uintptr_t> viewRecord{ 0 };
    std::atomic<uintptr_t> curTex{ 0 };
    std::atomic<uintptr_t> defaultIconBuf{ 0 };
    std::vector<uint8_t> pendingArt;
    bool hasPendingArt = false;
    uintptr_t coverBufs[4] = {};
    uint32_t coverIdx = 0;
};
inline RadioStationSlot* Stations() {
    static RadioStationSlot* s_arr = new RadioStationSlot[kMaxRadioChannels]();
    return s_arr;
}
#define g_stations (Stations())
static std::mutex g_stationArtMtx;
static std::mutex g_stationInstallMtx;

// Song text hooks
static uintptr_t g_origResolve = 0;
static uintptr_t g_origTitleKey = 0;
static uintptr_t g_origArtistKey = 0;
static uintptr_t g_origTitleStr = 0;
static uintptr_t g_origArtistStr = 0;
static std::atomic<uint32_t>  g_modelNameKey{ 0 };
static std::atomic<bool>      g_songsHookReady{ false };

// Icon hooks
static uintptr_t g_origLookupTex = 0;
static uintptr_t g_origLoadedTex = 0;
static std::atomic<uintptr_t> g_globalDefaultIconBuf{ 0 };

// Dynamic On-Demand (Album) text & icon tables
struct OdTextSlot {
    uintptr_t obj = 0;
    uintptr_t buf = 0;
};
static OdTextSlot g_odTextSlots[kOdMaxText];
static std::atomic<uint32_t> g_odTextCount{ 0 };
static uintptr_t g_odTextHeap = 0;
static uintptr_t g_odTextCursor = 0;
static std::mutex g_odMtx;

struct OdIconSlot {
    uint64_t  matchKey = 0; // built-in On-Demand show icon key to intercept
    uintptr_t entry = 0;
    uintptr_t tex = 0;
    uintptr_t viewRec = 0;
};
static OdIconSlot g_odIcons[kOdMaxIcons];
static std::atomic<uint32_t> g_odIconCount{ 0 };
static std::vector<std::pair<uint64_t, std::vector<uint8_t>>> g_odPendingIcons;
static std::function<void(uint32_t textSlotIdx)> g_onOdTextResolved;

struct OdEpAction {
    uint32_t epHash = 0;
    int      albumIdx = -1;
    int      trackIdx = -1;
};
static constexpr size_t kMaxOdEpActions = 512;
static OdEpAction g_odEpActions[kMaxOdEpActions];
static std::atomic<size_t> g_odEpActionCount{ 0 };
static std::function<void(int albumIdx, int trackIdx, bool isPlay)> g_onOdEpisodeCmd;
static std::atomic<uint32_t> g_odTextHits{ 0 };
static std::atomic<uint32_t> g_lastOdTextKey{ 0 };
static std::atomic<uint32_t> g_lastOdPlayEp{ 0 };
static std::atomic<uint32_t> g_lastOdStopEp{ 0 };
static std::atomic<uint32_t> g_lastOdMarkEp{ 0 };
static std::atomic<uint32_t> g_odStreamCount{ 0 };
static std::atomic<uint64_t> g_odWaveHits{ 0 };
static std::atomic<uint64_t> g_lastOdWaveMs{ 0 };
static std::atomic<int>      g_candOdAlbum{ -1 };
static std::atomic<int>      g_candOdTrack{ 0 };
static std::atomic<bool>     g_candBuiltinShow{ false };
static std::atomic<bool>     g_odCommandOwned{ false };
static std::atomic<uint32_t> g_lastCandKey{ 0 };
static std::atomic<uint32_t> g_lastCandRet{ 0 };
static std::atomic<uint32_t> g_poormazHits{ 0 };
static std::atomic<uint32_t> g_odPrepLogCnt{ 0 };
static std::atomic<uint32_t> g_odChkLogCnt{ 0 };
static std::atomic<uint32_t> g_btReadyMask{ 0 };
struct BtSample {
    uint32_t tag = 0; // 1=TEX_VCTS, 2=TXT_VCTS, 3=TEX_FINAL, 4=TXT_FINAL
    uint32_t key32 = 0;
    uint32_t count = 0;
    uintptr_t frames[14] = {};
};
static BtSample g_btSamples[4];
static std::atomic<uint32_t> g_btDoneMask{ 0 };

inline void CaptureBtSample(int slot, uint32_t tag, uint32_t key32, uintptr_t img) {
    uint32_t bit = 1u << slot;
    if (g_btDoneMask.fetch_or(bit, std::memory_order_acq_rel) & bit) return;
    void* raw[14] = {};
    USHORT n = RtlCaptureStackBackTrace(0, 14, raw, nullptr);
    BtSample& s = g_btSamples[slot];
    s.tag = tag;
    s.key32 = key32;
    s.count = n;
    for (USHORT i = 0; i < n; i++) {
        uintptr_t p = reinterpret_cast<uintptr_t>(raw[i]);
        s.frames[i] = (img && p >= img && p < img + 0xB06D000ULL) ? (p - img) : p;
    }
    g_btReadyMask.fetch_or(bit, std::memory_order_release);
}
static uintptr_t g_origOdPlay = 0;
static uintptr_t g_origOdStop = 0;
static uintptr_t g_origOdMark = 0;
static uintptr_t g_origOdStream = 0;
static uintptr_t g_origOdChk = 0;
static uintptr_t g_origOdEpChk2 = 0;
static uintptr_t g_origOdPrep = 0;
static uintptr_t g_origGetStation = 0;
static uintptr_t g_origOdGetHash = 0;
static uintptr_t g_origOdElapsed = 0;
static uintptr_t g_origOdDuration = 0;
static uintptr_t g_origOdRemaining = 0;
static uintptr_t g_origOdSeekAbs = 0;
static uintptr_t g_origOdSeekRel = 0;
static uintptr_t g_origOdSeekStr = 0;
static uintptr_t g_origOdStreamSnap = 0;
static uintptr_t g_origUtf8Text = 0;
static uintptr_t g_origPoormazTrans = 0;
static uintptr_t g_origGcAllocObj = 0;
static uintptr_t g_origGcAllocArr = 0;
static uintptr_t g_origCarReset = 0;
static uintptr_t g_origCarInsert = 0;
static uintptr_t g_origCarRemove = 0;
static uintptr_t g_origCarNotify = 0;
static uintptr_t g_origCarCommit = 0;
static uintptr_t g_origCarSetCnt = 0;
static uintptr_t g_origOd8FC0 = 0;
static uintptr_t g_origOd8A50 = 0;
static uintptr_t g_origSnd6420 = 0;
static uintptr_t g_origSnd63D0 = 0;
static uintptr_t g_origSnd63A0 = 0;
static uintptr_t g_origSnd6360 = 0;
static uintptr_t g_origSnd6320 = 0;
static uintptr_t g_origOd66A0 = 0;
static uintptr_t g_origSnd009D7290 = 0;
static uintptr_t g_origOdBB50 = 0;
static std::atomic<uint64_t> g_odDiagUntilMs{ 0 };
static std::atomic<uint32_t> g_carDiagLogs{ 0 };
static std::atomic<uintptr_t> g_injectedCar38_08{ 0 };
static std::atomic<uint32_t> g_larpTlsSlotIdx{ 16 };
static bool HasValidGcTls();

struct OdTextOverride {
    uint32_t key = 0;
    uintptr_t obj = 0;
    uintptr_t uiObj = 0; // Poormaz-reshaped if winmm Poormaz hook is present, else same as obj
    int albumIdx = -1;
    int trackIdx = -1; // -1 for show title, >=0 for episode title
};

// Visual Arabic/Persian Presentation Forms converter for GTA VI Poormaz Persian mod
inline void AppendUtf8Cp(std::string& out, uint32_t cp) {
    if (cp < 0x80u) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800u) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

inline std::string Utf8ToPoormazVisual(const std::string& utf8) {
    std::vector<uint32_t> cps;
    cps.reserve(utf8.size());
    bool hasRtl = false;
    for (size_t i = 0; i < utf8.size();) {
        uint8_t c = static_cast<uint8_t>(utf8[i]);
        uint32_t cp = 0;
        if (c < 0x80u) {
            cp = c; i += 1;
        } else if ((c & 0xE0u) == 0xC0u && i + 1 < utf8.size()) {
            cp = ((c & 0x1Fu) << 6) | (static_cast<uint8_t>(utf8[i + 1]) & 0x3Fu);
            i += 2;
        } else if ((c & 0xF0u) == 0xE0u && i + 2 < utf8.size()) {
            cp = ((c & 0x0Fu) << 12) | ((static_cast<uint8_t>(utf8[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<uint8_t>(utf8[i + 2]) & 0x3Fu);
            i += 3;
        } else if ((c & 0xF8u) == 0xF0u && i + 3 < utf8.size()) {
            cp = ((c & 0x07u) << 18) | ((static_cast<uint8_t>(utf8[i + 1]) & 0x3Fu) << 12) |
                 ((static_cast<uint8_t>(utf8[i + 2]) & 0x3Fu) << 6) | (static_cast<uint8_t>(utf8[i + 3]) & 0x3Fu);
            i += 4;
        } else {
            i += 1; continue;
        }
        if (cp >= 0x0600u && cp <= 0x06FFu) hasRtl = true;
        cps.push_back(cp);
    }
    if (!hasRtl) return utf8;

    struct ArForm { uint32_t cp, iso, fin, ini, med; };
    static const ArForm kForms[] = {
        { 0x0621, 0xFE80, 0xFE80, 0,      0      }, // hamza
        { 0x0622, 0xFE81, 0xFE82, 0,      0      }, // alef madda
        { 0x0623, 0xFE83, 0xFE84, 0,      0      }, // alef hamza above
        { 0x0624, 0xFE85, 0xFE86, 0,      0      }, // waw hamza
        { 0x0625, 0xFE87, 0xFE88, 0,      0      }, // alef hamza below
        { 0x0626, 0xFE89, 0xFE8A, 0xFE8B, 0xFE8C }, // yeh hamza
        { 0x0627, 0xFE8D, 0xFE8E, 0,      0      }, // alef
        { 0x0628, 0xFE8F, 0xFE90, 0xFE91, 0xFE92 }, // beh
        { 0x0629, 0xFE93, 0xFE94, 0,      0      }, // teh marbuta
        { 0x062A, 0xFE95, 0xFE96, 0xFE97, 0xFE98 }, // teh
        { 0x062B, 0xFE99, 0xFE9A, 0xFE9B, 0xFE9C }, // theh
        { 0x062C, 0xFE9D, 0xFE9E, 0xFE9F, 0xFEA0 }, // jeem
        { 0x062D, 0xFEA1, 0xFEA2, 0xFEA3, 0xFEA4 }, // hah
        { 0x062E, 0xFEA5, 0xFEA6, 0xFEA7, 0xFEA8 }, // khah
        { 0x062F, 0xFEA9, 0xFEAA, 0,      0      }, // dal
        { 0x0630, 0xFEAB, 0xFEAC, 0,      0      }, // thal
        { 0x0631, 0xFEAD, 0xFEAE, 0,      0      }, // reh
        { 0x0632, 0xFEAF, 0xFEB0, 0,      0      }, // zain
        { 0x0633, 0xFEB1, 0xFEB2, 0xFEB3, 0xFEB4 }, // seen
        { 0x0634, 0xFEB5, 0xFEB6, 0xFEB7, 0xFEB8 }, // sheen
        { 0x0635, 0xFEB9, 0xFEBA, 0xFEBB, 0xFEBC }, // sad
        { 0x0636, 0xFEBD, 0xFEBE, 0xFEBF, 0xFEC0 }, // dad
        { 0x0637, 0xFEC1, 0xFEC2, 0xFEC3, 0xFEC4 }, // tah
        { 0x0638, 0xFEC5, 0xFEC6, 0xFEC7, 0xFEC8 }, // zah
        { 0x0639, 0xFEC9, 0xFECA, 0xFECB, 0xFECC }, // ain
        { 0x063A, 0xFECD, 0xFECE, 0xFECF, 0xFED0 }, // ghain
        { 0x0641, 0xFED1, 0xFED2, 0xFED3, 0xFED4 }, // feh
        { 0x0642, 0xFED5, 0xFED6, 0xFED7, 0xFED8 }, // qaf
        { 0x0643, 0xFED9, 0xFEDA, 0xFEDB, 0xFEDC }, // kaf
        { 0x0644, 0xFEDD, 0xFEDE, 0xFEDF, 0xFEE0 }, // lam
        { 0x0645, 0xFEE1, 0xFEE2, 0xFEE3, 0xFEE4 }, // meem
        { 0x0646, 0xFEE5, 0xFEE6, 0xFEE7, 0xFEE8 }, // noon
        { 0x0647, 0xFEE9, 0xFEEA, 0xFEEB, 0xFEEC }, // heh
        { 0x0648, 0xFEED, 0xFEEE, 0,      0      }, // waw
        { 0x0649, 0xFEEF, 0xFEF0, 0,      0      }, // alef maksura
        { 0x064A, 0xFEF1, 0xFEF2, 0xFEF3, 0xFEF4 }, // yeh
        { 0x067E, 0xFB56, 0xFB57, 0xFB58, 0xFB59 }, // peh
        { 0x0686, 0xFB7A, 0xFB7B, 0xFB7C, 0xFB7D }, // tcheh
        { 0x0698, 0xFB8A, 0xFB8B, 0,      0      }, // jeh
        { 0x06A9, 0xFB8E, 0xFB8F, 0xFB90, 0xFB91 }, // keheh (farsi kaf)
        { 0x06AF, 0xFB92, 0xFB93, 0xFB94, 0xFB95 }, // gaf
        { 0x06C0, 0xFBA4, 0xFBA5, 0,      0      }, // heh with yeh above
        { 0x06CC, 0xFBFC, 0xFBFD, 0xFBFE, 0xFBFF }, // farsi yeh
    };
    auto findForm = [&](uint32_t c) -> const ArForm* {
        for (const auto& f : kForms) if (f.cp == c) return &f;
        return nullptr;
    };
    auto isTransp = [](uint32_t c) -> bool {
        return (c >= 0x064Bu && c <= 0x065Fu) || c == 0x0670u || (c >= 0x06D6u && c <= 0x06EDu) || c == 0x200Cu;
    };

    // Collapse Lam + Alef ligatures and shape RTL characters
    std::vector<uint32_t> shaped;
    shaped.reserve(cps.size());
    for (size_t i = 0; i < cps.size(); i++) {
        uint32_t c = cps[i];
        if (c == 0x200Cu) continue; // ZWNJ only affects joining below
        const ArForm* f = findForm(c);
        if (!f) { shaped.push_back(c); continue; }

        // Check prev connecting left
        bool connPrev = false;
        for (size_t j = i; j > 0; j--) {
            uint32_t p = cps[j - 1];
            if (p == 0x200Cu) break;
            if (isTransp(p)) continue;
            const ArForm* pf = findForm(p);
            if (pf && pf->ini != 0) connPrev = true;
            break;
        }
        // Check Lam + Alef ligature
        size_t nextIdx = i + 1;
        while (nextIdx < cps.size() && isTransp(cps[nextIdx]) && cps[nextIdx] != 0x200Cu) nextIdx++;
        if (c == 0x0644u && nextIdx < cps.size()) {
            uint32_t nc = cps[nextIdx];
            uint32_t ligIso = 0, ligFin = 0;
            if (nc == 0x0622u) { ligIso = 0xFEF5; ligFin = 0xFEF6; }
            else if (nc == 0x0623u) { ligIso = 0xFEF7; ligFin = 0xFEF8; }
            else if (nc == 0x0625u) { ligIso = 0xFEF9; ligFin = 0xFEFA; }
            else if (nc == 0x0627u) { ligIso = 0xFEFB; ligFin = 0xFEFC; }
            if (ligIso) {
                shaped.push_back(connPrev ? ligFin : ligIso);
                i = nextIdx;
                continue;
            }
        }
        // Check next connecting right
        bool connNext = false;
        if (f->ini != 0 && nextIdx < cps.size() && cps[nextIdx] != 0x200Cu) {
            const ArForm* nf = findForm(cps[nextIdx]);
            if (nf) connNext = true;
        }
        if (connPrev && connNext && f->med) shaped.push_back(f->med);
        else if (connPrev && f->fin) shaped.push_back(f->fin);
        else if (connNext && f->ini) shaped.push_back(f->ini);
        else shaped.push_back(f->iso);
    }

    // Visual RTL reorder: reverse whole sequence while keeping ASCII/digit and Persian/Arabic digit runs forward LTR
    auto isLtr = [](uint32_t c) -> bool {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
               (c >= '0' && c <= '9') || (c >= 0x06F0u && c <= 0x06F9u) ||
               (c >= 0x0660u && c <= 0x0669u);
    };
    std::vector<uint32_t> vis;
    vis.reserve(shaped.size());
    for (size_t i = shaped.size(); i > 0;) {
        if (isLtr(shaped[i - 1])) {
            size_t end = i;
            size_t start = end;
            while (start > 0) {
                uint32_t pc = shaped[start - 1];
                if (isLtr(pc) || ((pc == '.' || pc == '-' || pc == '_' || pc == ' ') && start >= 2 && isLtr(shaped[start - 2]))) {
                    start--;
                } else {
                    break;
                }
            }
            for (size_t k = start; k < end; k++) vis.push_back(shaped[k]);
            i = start;
        } else {
            uint32_t ch = shaped[i - 1];
            if (ch == '(') ch = ')';
            else if (ch == ')') ch = '(';
            else if (ch == '[') ch = ']';
            else if (ch == ']') ch = '[';
            vis.push_back(ch);
            i--;
        }
    }
    std::string out;
    out.reserve(utf8.size() * 2);
    for (uint32_t cp : vis) AppendUtf8Cp(out, cp);
    return out;
}
static constexpr size_t kMaxOdTextOverrides = 512;
static OdTextOverride g_odTextOverrides[kMaxOdTextOverrides];
static std::atomic<size_t> g_odTextOverrideCount{ 0 };

// Forward declarations for additive UI show injection
struct OdCustomShowDesc {
    uint32_t showHash = 0;
    uint64_t iconKey = 0;
    int      albumIdx = -1;
    std::vector<uint32_t> epHashes;
    std::vector<float>    epDursSec;
};
static std::mutex g_customShowMtx;
static std::vector<OdCustomShowDesc> g_customOdShows;
static std::atomic<size_t> g_customOdShowCount{ 0 };
static std::atomic<bool>   g_odShowsInjected{ false };
static std::atomic<bool>   g_odReadyToInject{ false };
static std::atomic<uintptr_t> g_odShow0Hint{ 0 };
static std::atomic<uintptr_t> g_injectedListTile{ 0 };
static std::atomic<uintptr_t> g_injectedMtListTile{ 0 };
static std::atomic<uintptr_t> g_injectedListIcon{ 0 };
static std::atomic<uintptr_t> g_injectedCarTab{ 0 };
static std::atomic<uint32_t>  g_injectedBaseCnt{ 5 };
static std::atomic<uint32_t>  g_injectedExpectedCnt{ 0 };
static std::atomic<uint32_t>  g_injectedVerifyShowHash{ 0 };
static std::atomic<bool>   g_odInjectBusy{ false };
static std::atomic<uint32_t> g_odDiagTlsMask{ 0 };
static std::atomic<uint32_t> g_odDiagMissCount{ 0 };
static std::atomic<uint32_t> g_odListTileMissCount{ 0 };
static std::atomic<bool>     g_odCarStructLogged{ false };
static std::atomic<uint64_t> g_lastBgShowScanMs{ 0 };
inline void TryInjectCustomShowsFromUiThread(uintptr_t img, uint64_t triggerKey, const char* callerTag, uint32_t tagBit, bool forceTrigger = false);

inline bool IsTriggerOdTextKey(uint32_t key) {
    return key == 0x167D345Fu || key == 0xE7C61CA5u ||
           key == 0x52F89B7Au || key == 0x8ED8DC4Eu ||
           key == 0x4229204Au || key == 0x1EE99AB1u ||
           key == 0x9B2B4F8Eu || key == 0xEDBD5CF7u ||
           key == 0x94934B51u || key == 0x00339F40u ||
           key == 0xDC1B415Bu || key == 0x38485E07u;
}

inline bool FindOdEpAction(uint32_t epHash, int* outAlbum, int* outTrack) {
    if (!epHash) return false;
    size_t n = g_odEpActionCount.load(std::memory_order_acquire);
    for (size_t i = 0; i < n; i++) {
        if (g_odEpActions[i].epHash == epHash) {
            if (outAlbum) *outAlbum = g_odEpActions[i].albumIdx;
            if (outTrack) *outTrack = g_odEpActions[i].trackIdx;
            return true;
        }
    }
    return false;
}

inline bool FindOdShowAlbum(uint32_t showHash, int* outAlbum) {
    if (!showHash) return false;
    size_t nOv = g_odTextOverrideCount.load(std::memory_order_acquire);
    for (size_t i = 0; i < nOv; i++) {
        if (g_odTextOverrides[i].key == showHash && g_odTextOverrides[i].trackIdx == -1 && g_odTextOverrides[i].albumIdx >= 0) {
            if (outAlbum) *outAlbum = g_odTextOverrides[i].albumIdx;
            return true;
        }
    }
    return false;
}

inline void RecordOdTextCandidate(uint32_t key, uint32_t retRva, int albumIdx, int trackIdx) {
    if (trackIdx == -2) return; // unused placeholder slot
    if (g_odCommandOwned.load(std::memory_order_acquire)) return; // authoritative playback hook owns selection
    if (albumIdx >= 0) {
        g_candBuiltinShow.store(false, std::memory_order_relaxed);
        g_lastCandKey.store(key, std::memory_order_relaxed);
        g_lastCandRet.store(retRva, std::memory_order_relaxed);
        if (trackIdx >= 0) {
            g_candOdAlbum.store(albumIdx, std::memory_order_relaxed);
            g_candOdTrack.store(trackIdx, std::memory_order_relaxed);
        } else if (g_candOdAlbum.load(std::memory_order_relaxed) != albumIdx) {
            g_candOdAlbum.store(albumIdx, std::memory_order_relaxed);
            g_candOdTrack.store(0, std::memory_order_relaxed);
        }
    }
}

inline void CheckBuiltinOdShowKey(uint32_t key) {
    if (g_odCommandOwned.load(std::memory_order_acquire)) return;
    // Un-overridden built-in show or episode hashes: if user activates one, yield audio to game!
    static const uint32_t kBuiltinKeys[9] = {
        0x52F89B7Au, 0x8ED8DC4Eu, 0x167D345Fu, 0xE7C61CA5u, 0x4229204Au, // 5 show names
        0x94934B51u, 0x00339F40u, 0xDC1B415Bu, 0x38485E07u               // VCTS/other episode names
    };
    bool isBuiltin = false;
    for (uint32_t s : kBuiltinKeys) if (s == key) { isBuiltin = true; break; }
    if (!isBuiltin) return;
    size_t nOv = g_odTextOverrideCount.load(std::memory_order_acquire);
    for (size_t i = 0; i < nOv; i++) {
        if (g_odTextOverrides[i].key == key) return; // overridden by one of our albums
    }
    g_candBuiltinShow.store(true, std::memory_order_relaxed);
}

inline uintptr_t Rq(uintptr_t a) { return *reinterpret_cast<const uintptr_t*>(a); }
inline uint32_t  Rd(uintptr_t a) { return *reinterpret_cast<const uint32_t*>(a); }
inline uint16_t  Rw(uintptr_t a) { return *reinterpret_cast<const uint16_t*>(a); }
inline uint8_t   Rb(uintptr_t a) { return *reinterpret_cast<const uint8_t*>(a); }
inline void Wq(uintptr_t a, uintptr_t v) { *reinterpret_cast<uintptr_t*>(a) = v; }
inline void Wd(uintptr_t a, uint32_t v)  { *reinterpret_cast<uint32_t*>(a) = v; }
inline void Ww(uintptr_t a, uint16_t v)  { *reinterpret_cast<uint16_t*>(a) = v; }

inline uintptr_t RadioObject(uintptr_t img) {
    uintptr_t r = Rq(img + off::GLOBAL_R);
    if (!r || !IsAddrReadable(r, 0x1010)) return 0;
    if (Rq(r) != img + off::VTABLE_R) return 0;
    return r;
}
inline uint32_t StationHash(uintptr_t st) {
    if (!st) return 0;
    uintptr_t a = Rq(st + off::ST_ASSET);
    return a ? Rd(a + 8) : 0;
}
inline void SetRadioChanged(uintptr_t r) {
    if (r) Wd(r + off::O_CHANGE, 0x00010001u);
}

inline uintptr_t PlayerEmitter(uintptr_t img, uintptr_t r) {
    uintptr_t veh = Rq(r + off::O_PLAYER_VEH);
    if (!veh) return 0;
    using Fn = uintptr_t(__fastcall*)(uintptr_t, uint32_t, uint32_t);
    return reinterpret_cast<Fn>(img + off::FN_VEH_EMITTER)(veh, 1, 0);
}

inline bool IsCustomStationHash(uint32_t h) {
    return h >= kRcHashBase && h < kRcHashBase + static_cast<uint32_t>(kMaxRadioChannels);
}

inline std::atomic<int> g_cachedTunedIdx{ -1 };

inline int GetTunedCustomStationIdx() {
    uintptr_t img = g_image.load(std::memory_order_relaxed);
    size_t nSt = g_numStations.load(std::memory_order_acquire);
    if (!img || nSt == 0) { g_cachedTunedIdx.store(-1, std::memory_order_relaxed); return -1; }
    uintptr_t r = RadioObject(img);
    if (!r) { g_cachedTunedIdx.store(-1, std::memory_order_relaxed); return -1; }
    uintptr_t em = PlayerEmitter(img, r);
    uintptr_t cur = em ? Rq(em + off::EM_STATION) : Rq(r + off::O_CUR);
    if (!cur) { g_cachedTunedIdx.store(-1, std::memory_order_relaxed); return -1; }
    for (size_t i = 0; i < nSt; i++) {
        if (g_stations[i].page.load(std::memory_order_relaxed) == cur) {
            int res = static_cast<int>(i);
            g_cachedTunedIdx.store(res, std::memory_order_relaxed);
            return res;
        }
    }
    g_cachedTunedIdx.store(-1, std::memory_order_relaxed);
    return -1;
}

inline bool IsPlayerTunedToOurs() {
    return GetTunedCustomStationIdx() >= 0;
}

inline int FindStationIdxBySoundId(uint16_t sid) {
    if (sid == 0xFFFF) return -1;
    size_t nSt = g_numStations.load(std::memory_order_acquire);
    for (size_t i = 0; i < nSt; i++) {
        uintptr_t pg = g_stations[i].page.load(std::memory_order_relaxed);
        if (pg && Rw(pg + off::ST_SOUND_ID) == sid) return static_cast<int>(i);
    }
    return -1;
}

inline uint16_t GetStationSoundId(size_t idx) {
    if (idx >= kMaxRadioChannels) return 0xFFFF;
    uintptr_t pg = g_stations[idx].page.load(std::memory_order_relaxed);
    return pg ? Rw(pg + off::ST_SOUND_ID) : 0xFFFF;
}

inline bool InlineStreamListHas(uintptr_t st, uintptr_t stream) {
    if (!st || !stream || !IsAddrReadable(st + 0x14, 0x18)) return false;
    uint32_t n = Rd(st + 0x14);
    if (n == 0 || n > 32) return false;
    uintptr_t arr = Rq(st + 0x18);
    if (!arr || !IsAddrReadable(arr, static_cast<size_t>(n) * 8)) return false;
    for (uint32_t i = 0; i < n; i++) {
        if (Rq(arr + i * 8) == stream) return true;
    }
    return false;
}

inline bool IsOdStreamPtr(uintptr_t stream) {
    uintptr_t od = g_odStation.load(std::memory_order_acquire);
    return od && InlineStreamListHas(od, stream);
}

inline uint32_t RingBufferedFrames() {
    uint32_t w = g_ringW.load(std::memory_order_acquire);
    uint32_t r = g_ringR.load(std::memory_order_acquire);
    uint32_t avail = w - r;
    return (avail <= kRingFrames) ? avail : 0;
}

inline int FindStationIdxByStream(uintptr_t stream) {
    if (!stream) return -1;
    size_t nSt = g_numStations.load(std::memory_order_acquire);
    for (size_t i = 0; i < nSt; i++) {
        uintptr_t pg = g_stations[i].page.load(std::memory_order_relaxed);
        if (pg && InlineStreamListHas(pg, stream)) return static_cast<int>(i);
    }
    return -1;
}

// --- Ring Buffer API (called by decoder thread) ---
inline uint32_t RingAvailForWrite() {
    uint32_t w = g_ringW.load(std::memory_order_relaxed);
    uint32_t r = g_ringR.load(std::memory_order_acquire);
    return static_cast<uint32_t>(kRingFrames) - (w - r);
}

inline void RingPushFrames(const float* stereo, size_t frames) {
    uint32_t w = g_ringW.load(std::memory_order_relaxed);
    for (size_t i = 0; i < frames; i++) {
        size_t at = (static_cast<size_t>(w) & (kRingFrames - 1)) * 2;
        uint32_t bl, br;
        memcpy(&bl, &stereo[i * 2], 4);
        memcpy(&br, &stereo[i * 2 + 1], 4);
        g_ring[at].store(bl, std::memory_order_relaxed);
        g_ring[at + 1].store(br, std::memory_order_relaxed);
        w++;
    }
    g_ringW.store(w, std::memory_order_release);
}

inline void FlushRingAndWait() {
    g_ringClear.store(true, std::memory_order_release);
    if (g_odActive.load(std::memory_order_relaxed) || IsPlayerTunedToOurs()) {
        for (int i = 0; i < 15 && g_ringClear.load(std::memory_order_acquire); i++) Sleep(2);
    }
    if (g_ringClear.exchange(false, std::memory_order_acq_rel)) {
        g_ringR.store(g_ringW.load(std::memory_order_acquire), std::memory_order_release);
        g_primed.store(false, std::memory_order_release);
    }
}

// --- Station clone + wheel insert ---
inline uintptr_t FindStationByHash(uintptr_t r, uint32_t hash, uint32_t* outIdx) {
    uint32_t n = Rd(r + off::O_COUNT);
    if (n > 255) return 0;
    for (uint32_t i = 0; i < n; i++) {
        uintptr_t s = Rq(r + off::O_LIST + 8 * i);
        if (s && StationHash(s) == hash) {
            if (outIdx) *outIdx = i;
            return s;
        }
    }
    return 0;
}

inline bool TemplateReady(uintptr_t r) {
    uint32_t count = Rd(r + off::O_COUNT);
    uint32_t wheel = Rd(r + off::O_WHEEL);
    if (count < 100 || count >= 255 || wheel < 20 || wheel > 96) return false;
    if (FindStationByHash(r, kRcHashBase, nullptr)) return true;
    uintptr_t tpl = FindStationByHash(r, off::TEMPLATE_VCRR, nullptr);
    if (!tpl) return false;
    return Rq(tpl) == tpl && Rq(tpl + 0x18) == tpl + 0x20 &&
           Rq(tpl + 0x190) == tpl + 0x198 && Rq(tpl + 0x268) == tpl + 0x270 &&
           Rq(tpl + off::ST_ASSET) != 0;
}

inline bool UiTableReady(uintptr_t r) {
    uintptr_t tab = Rq(r + off::O_TAB);
    uint32_t n = Rd(r + off::O_TAB_CNT) & 0xFFFF;
    if (!tab || n == 0 || n > 512) return false;
    for (uint32_t i = 0; i < n; i++) {
        if (Rd(tab + i * off::ROW_SIZE) == off::TEMPLATE_VCRR) return true;
    }
    return false;
}

static void EnsureStationTextSlot(uintptr_t img, size_t idx) {
    if (idx >= kMaxRadioChannels) return;
    auto& st = g_stations[idx];
    if (st.titleBuf && st.artistBuf && st.nameUiBuf && st.songGen) return;
    uintptr_t vt = img + off::VT_TEXT;
    uintptr_t data = reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!data) return;
    uintptr_t tobj = data, aobj = data + 0x10, nobj = data + 0x20;
    uintptr_t tbuf = data + 0x100;
    uintptr_t abuf = data + 0x100 + kBufMax;
    uintptr_t nbuf = data + 0x100 + kBufMax * 2;
    Wq(tobj, vt); Wq(tobj + 8, tbuf);
    Wq(aobj, vt); Wq(aobj + 8, abuf);
    Wq(nobj, vt); Wq(nobj + 8, nbuf);
    st.titleBuf = tbuf;
    st.artistBuf = abuf;
    st.nameUiBuf = nbuf;
    st.songGen = reinterpret_cast<uint32_t*>(data + 0x40);
    st.titleObj.store(tobj, std::memory_order_release);
    st.artistObj.store(aobj, std::memory_order_release);
    st.nameObj.store(nobj, std::memory_order_release);
}

inline std::string FormatUiStringForGame(const std::string& utf8) {
    if (g_origPoormazTrans == 0) return utf8;
    std::string vis = Utf8ToPoormazVisual(utf8);
    return vis.empty() ? utf8 : vis;
}

inline void WriteStationName(size_t idx, const std::string& displayName) {
    if (idx >= kMaxRadioChannels) return;
    auto& st = g_stations[idx];
    uintptr_t pg = st.page.load(std::memory_order_acquire);
    if (pg) {
        char* dst = reinterpret_cast<char*>(pg + off::NAME_OFF);
        size_t n = displayName.size();
        if (n >= off::NAME_MAX) n = off::NAME_MAX - 1;
        memcpy(dst, displayName.data(), n);
        memset(dst + n, 0, off::NAME_MAX - n);
    }
    uintptr_t img = g_image.load(std::memory_order_relaxed);
    if (img) EnsureStationTextSlot(img, idx);
    if (st.nameUiBuf) {
        std::string uiName = FormatUiStringForGame(displayName);
        size_t n = uiName.size();
        if (n >= kBufMax) n = kBufMax - 1;
        memcpy(reinterpret_cast<void*>(st.nameUiBuf), uiName.data(), n);
        memset(reinterpret_cast<void*>(st.nameUiBuf + n), 0, kBufMax - n);
    }
}

inline bool EnsureSingleStation(uintptr_t r, size_t idx, const std::string& displayName) {
    if (idx >= kMaxRadioChannels || !r) return false;
    uintptr_t img = g_image.load(std::memory_order_relaxed);
    if (!img) return false;

    uint32_t stHash = kRcHashBase + static_cast<uint32_t>(idx);
    uint32_t nmKey  = kNameKeyBase + static_cast<uint32_t>(idx);
    uint64_t icKey  = kOwnIconBase + static_cast<uint64_t>(idx);
    auto& st = g_stations[idx];
    st.hash = stHash;
    st.nameKey = nmKey;
    st.iconKey = icKey;
    EnsureStationTextSlot(img, idx);

    uintptr_t existing = FindStationByHash(r, stHash, nullptr);
    if (existing) {
        st.page.store(existing, std::memory_order_release);
        WriteStationName(idx, displayName);
        return true;
    }

    uint32_t ti = 0;
    uintptr_t tpl = FindStationByHash(r, off::TEMPLATE_VCRR, &ti);
    if (!tpl) return false;
    uint32_t count = Rd(r + off::O_COUNT);
    uint32_t wheel = Rd(r + off::O_WHEEL);
    if (count >= 254 || wheel >= 254) return false;

    uintptr_t asset = Rq(tpl + off::ST_ASSET);
    uintptr_t page = reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!page) return false;

    memcpy(reinterpret_cast<void*>(page), reinterpret_cast<const void*>(tpl), off::ST_SIZE);
    uint8_t* a = reinterpret_cast<uint8_t*>(page + off::AS_OFF);
    memcpy(a, reinterpret_cast<const void*>(asset), off::AS_MAX);
    size_t alen = off::AS_MAX;
    for (size_t k = 12; k + 5 < off::AS_MAX; k++) {
        if (a[k] == 0x10 && a[k + 2] == 0xA0 && a[k + 3] == 0xAA && a[k + 4] == 0xAA) { alen = k; break; }
    }
    memset(a + alen, 0, off::AS_MAX - alen);

    // Self pointers & cloned asset pointer
    Wq(page + 0x000, page + 0x000);
    Wq(page + 0x018, page + 0x020);
    Wq(page + 0x190, page + 0x198);
    Wq(page + 0x268, page + 0x270);
    Wq(page + off::ST_ASSET, page + off::AS_OFF);
    Ww(page + off::ST_SOUND_ID, 0xFFFF); // distinct id assigned when first played

    // Reset runtime fields
    Wd(page + 0x14, 0);
    memset(reinterpret_cast<void*>(page + 0x20), 0, 0x100);
    Wq(page + 0x330, 0xFFFFFFFF);
    Wd(page + 0x338, 0);
    Wq(page + 0x340, 0x7F);
    Wq(page + 0x348, 0x7F);
    memset(reinterpret_cast<void*>(page + 0x350), 0, 0x10);
    memset(reinterpret_cast<void*>(page + 0x368), 0, 0x38);
    Wq(page + 0x3A0, 0xBFF0000000000000ULL);
    memset(reinterpret_cast<void*>(page + 0x3E7), 0, 0x60A - 0x3E7);
    Wd(page + off::ST_SLOT, 0xFFFFFFFF);

    // Asset hash & clear tracks/effect
    Wd(page + off::AS_OFF + 8, stHash);
    if (alen > 0x48) { Wd(page + off::AS_OFF + 0x3C, 0); memset(a + 0x40, 0, alen - 0x40); }
    Wd(page + off::AS_OFF + 0x38, 0);
    Wd(page + off::AS_OFF + 0x14, 0xFFFFFFFF);
    memset(a + 0x18, 0, 0x28);
    Wd(page + off::AS_OFF + off::AS_EFFECT, 0xFFFFFFFF); // stereo clean (no mono fold)

    st.page.store(page, std::memory_order_seq_cst);
    WriteStationName(idx, displayName);

    // Also create UI row if tab table is ready
    uintptr_t tab = Rq(r + off::O_TAB);
    uint32_t tabN = Rd(r + off::O_TAB_CNT) & 0xFFFF;
    uintptr_t tplRow = 0;
    for (uint32_t i = 0; i < tabN; i++) {
        uintptr_t e = tab + i * off::ROW_SIZE;
        if (Rd(e) == off::TEMPLATE_VCRR) { tplRow = e; break; }
    }
    if (tplRow && !st.row.load(std::memory_order_acquire)) {
        uintptr_t row = reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (row) {
            Wd(row + 0x00, stHash);
            Wd(row + 0x04, nmKey);
            Wq(row + 0x08, icKey);
            Wd(row + 0x10, Rd(tplRow + 0x10));
            Wd(row + 0x14, Rd(tplRow + 0x14));
            if (g_modelNameKey.load(std::memory_order_relaxed) == 0) {
                g_modelNameKey.store(Rd(tplRow + 4), std::memory_order_seq_cst);
            }
            st.row.store(row, std::memory_order_release);
        }
    }

    // Insert at wheel slot (count -> count+1, wheel -> wheel+1)
    uintptr_t lst = r + off::O_LIST;
    Wq(lst + 8 * count, Rq(lst + 8 * wheel));
    Wd(r + off::O_COUNT, count + 1);
    Wq(lst + 8 * wheel, page);
    Wd(r + off::O_WHEEL, wheel + 1);
    Wd(r + off::O_CHANGE, 1);

    if (idx + 1 > g_numStations.load(std::memory_order_acquire)) {
        g_numStations.store(idx + 1, std::memory_order_release);
    }

    if (g_logFn) g_logFn("station[%zu]: installed '%s' (hash=0x%08X wheel=%u count=%u->%u)",
                         idx, displayName.c_str(), stHash, wheel, count, count + 1);
    return true;
}

inline size_t InstallStations(uintptr_t r, const std::vector<std::string>& names) {
    std::lock_guard<std::mutex> lk(g_stationInstallMtx);
    size_t installed = 0;
    size_t limit = std::min(names.size(), kMaxRadioChannels);
    for (size_t i = 0; i < limit; i++) {
        if (!EnsureSingleStation(r, i, names[i])) break;
        installed++;
    }
    SetRadioChanged(r);
    return installed;
}

// --- UI wheel row scan hook ---
static void __fastcall RowScanHook(uintptr_t rows, uint16_t count, uint32_t hash, uintptr_t out) {
    uintptr_t e = rows;
    for (uint16_t i = 0; i < count; i++) {
        if (Rd(e) == hash) {
            Wd(out, Rd(e));
            Wd(out + 4, Rd(e + 4));
            Wq(out + 8, Rq(e + 8));
            Wd(out + 0x10, Rd(e + 0x10));
            return;
        }
        e += off::ROW_SIZE;
    }
    size_t nSt = g_numStations.load(std::memory_order_acquire);
    for (size_t s = 0; s < nSt; s++) {
        uintptr_t rRow = g_stations[s].row.load(std::memory_order_acquire);
        if (hash == g_stations[s].hash && rRow) {
            Wd(out, Rd(rRow));
            Wd(out + 4, Rd(rRow + 4));
            Wq(out + 8, Rq(rRow + 8));
            Wd(out + 0x10, Rd(rRow + 0x10));
            return;
        }
    }
    Wd(out + 4, off::NO_TEXT);
}

inline bool InstallRow(uintptr_t img, uintptr_t r, uintptr_t& cursor) {
    uintptr_t tab = Rq(r + off::O_TAB);
    uint32_t n = Rd(r + off::O_TAB_CNT) & 0xFFFF;
    if (!tab || !n) return false;
    uintptr_t tpl = 0;
    for (uint32_t i = 0; i < n; i++) {
        uintptr_t e = tab + i * off::ROW_SIZE;
        if (Rd(e) == off::TEMPLATE_VCRR) { tpl = e; break; }
    }
    if (!tpl) return false;
    g_modelNameKey.store(Rd(tpl + 4), std::memory_order_seq_cst);

    uintptr_t site = img + off::FN_ROW_SCAN;
    uintptr_t relay = EmitAbsJmp(cursor, reinterpret_cast<uintptr_t>(&RowScanHook));
    uint8_t patch[5];
    MakeJmpRel32(site, relay, 5, patch);
    if (!PatchBytes(site, patch, 5)) return false;
    SetRadioChanged(r);
    if (g_logFn) g_logFn("ui row: installed multi-station RowScanHook (%zu stations)", g_numStations.load(std::memory_order_acquire));
    return true;
}

// --- Self-contained silence guard (passes carrier streams while inject hook replaces audio) ---
inline bool InstallSilenceGuard(uintptr_t img) {
    uintptr_t site = img + off::FN_CREATE_STR;
    static const uint8_t pro[6] = { 0x41, 0x56, 0x56, 0x57, 0x55, 0x53 };
    if (!IsAddrReadable(site, 6) || memcmp(reinterpret_cast<const void*>(site), pro, 6) != 0) {
        if (g_logFn) g_logFn("silence: create_stream prologue mismatch (skipping)");
        return false;
    }
    uintptr_t page = AllocNearPage(img);
    if (!page) return false;
    Wq(page + 0x00, 0x31304C4953524956ULL); // "VIRSIL01"
    Wq(page + 0x08, 1); // start in PASS mode so carrier stream plays and gets overwritten by us
    Wq(page + 0x10, 0);
    Wq(page + 0x18, site + 6);
    Wq(page + 0x20, 0);
    Wq(page + 0x28, 0);
    Wq(page + 0x30, 0);

    std::vector<uint8_t> b;
    uintptr_t c = page + 0x40;
    uint8_t opCmp[3]  = { 0x48, 0x3B, 0x0D };
    uint8_t opMovK[3] = { 0x48, 0x8B, 0x05 };
    uint8_t opLast[3] = { 0x48, 0x89, 0x05 };
    uint8_t opInc[4]  = { 0xF0, 0x48, 0xFF, 0x05 };
    uint8_t opJmp[2]  = { 0xFF, 0x25 };

    WriteRipRel(b, c, opCmp, 3, page + 0x08);
    b.push_back(0x75); size_t jneAt = b.size(); b.push_back(0);
    WriteRipRel(b, c, opMovK, 3, page + 0x10);
    b.insert(b.end(), { 0x48, 0x39, 0x04, 0x24 });
    b.push_back(0x74); size_t jeAt = b.size(); b.push_back(0);
    b.insert(b.end(), { 0x48, 0x8B, 0x04, 0x24 });
    WriteRipRel(b, c, opLast, 3, page + 0x30);
    WriteRipRel(b, c, opInc, 4, page + 0x20);
    b.insert(b.end(), { 0x31, 0xC0, 0xC3 });
    size_t passOff = b.size();
    WriteRipRel(b, c, opInc, 4, page + 0x28);
    size_t trampOff = b.size();
    b.insert(b.end(), pro, pro + 6);
    WriteRipRel(b, c, opJmp, 2, page + 0x18);
    b[jneAt] = static_cast<uint8_t>(trampOff - (jneAt + 1));
    b[jeAt]  = static_cast<uint8_t>(passOff - (jeAt + 1));

    memcpy(reinterpret_cast<void*>(c), b.data(), b.size());
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(c), b.size());

    uint8_t patch[6];
    MakeJmpRel32(site, c, 6, patch);
    if (!PatchBytes(site, patch, 6)) return false;
    g_guardPage.store(page, std::memory_order_seq_cst);
    if (g_logFn) g_logFn("silence: guard installed at 0x%llX (pass mode for carrier)", (unsigned long long)page);
    return true;
}

// --- audWavePlayer slot 0 PCM injection hook ---
static void BuildAudioBlock(float* blk) {
    uint32_t w = g_ringW.load(std::memory_order_acquire);
    uint32_t r = g_ringR.load(std::memory_order_relaxed);
    bool flush = g_ringClear.exchange(false, std::memory_order_acq_rel);
    uint32_t avail = w - r;
    bool ok = false;
    if (flush || g_paused.load(std::memory_order_relaxed) || avail > kRingFrames) {
        r = w;
        g_primed.store(false, std::memory_order_relaxed);
    } else {
        if (!g_primed.load(std::memory_order_relaxed) && avail >= kPreroll) {
            g_primed.store(true, std::memory_order_relaxed);
        }
        if (g_primed.load(std::memory_order_relaxed)) {
            if (avail >= kFrames) ok = true;
            else g_primed.store(false, std::memory_order_relaxed);
        }
    }
    if (ok) {
        float g = g_userGain.load(std::memory_order_relaxed);
        for (size_t k = 0; k < kFrames; k++) {
            size_t at = (static_cast<size_t>(r + k) & (kRingFrames - 1)) * 2;
            uint32_t bl = g_ring[at].load(std::memory_order_relaxed);
            uint32_t br = g_ring[at + 1].load(std::memory_order_relaxed);
            float l, rr;
            memcpy(&l, &bl, 4);
            memcpy(&rr, &br, 4);
            l *= g; rr *= g;
            blk[k] = l;
            blk[kFrames + k] = rr;
            blk[2 * kFrames + k] = (l + rr) * 0.5f;
        }
        r += static_cast<uint32_t>(kFrames);
    } else {
        memset(blk, 0, sizeof(float) * kFrames * 3);
    }
    g_ringR.store(r, std::memory_order_relaxed);
}

static void ReplaceWavePlayerFrame(uintptr_t wp) {
    uintptr_t od = g_odStation.load(std::memory_order_relaxed);
    uint16_t wpSid = Rw(wp + off::WP_SOUND_ID);
    bool matchOdRaw = (od != 0 && Rw(od + off::ST_SOUND_ID) != 0xFFFF && wpSid == Rw(od + off::ST_SOUND_ID));
    if (matchOdRaw) {
        g_odWaveHits.fetch_add(1, std::memory_order_relaxed);
        g_lastOdWaveMs.store(GetTickCount64(), std::memory_order_relaxed);
    }
    bool matchOd = matchOdRaw && g_odActive.load(std::memory_order_relaxed);
    int radioIdx = FindStationIdxBySoundId(wpSid);
    if (radioIdx < 0 && !matchOd) return;
    int tunedIdx = (radioIdx >= 0) ? g_cachedTunedIdx.load(std::memory_order_relaxed) : -1;
    bool matchRadio = (radioIdx >= 0) && ((tunedIdx >= 0) ? (radioIdx == tunedIdx) : g_worldRadios.load(std::memory_order_relaxed));
    if (!matchRadio && !matchOd) return;

    uintptr_t img = g_image.load(std::memory_order_relaxed);
    uintptr_t gOut = Rq(img + off::G_OUT); if (!gOut) return;
    uintptr_t ob = Rq(gOut + off::OUT_BUFS); if (!ob) return;
    uintptr_t gAud = Rq(img + off::G_AUDIO); if (!gAud) return;
    uint32_t tick = Rd(gAud + off::AUDIO_TICK);

    g_lastHitTickMs.store(GetTickCount64(), std::memory_order_relaxed);
    g_waveHits.fetch_add(1, std::memory_order_relaxed);

    size_t par = tick & 1;
    uint32_t old = g_blkClock.load(std::memory_order_acquire);
    bool lost = false;
    if (old != tick && g_blkClock.compare_exchange_strong(old, tick, std::memory_order_acq_rel)) {
        // Close previous tick overlap check (carrier song transitions)
        uint32_t prevTick = g_tickAt.exchange(tick, std::memory_order_relaxed);
        uint32_t n = g_tickN.exchange(0, std::memory_order_relaxed);
        bool gap = (tick - prevTick) > 1;
        uintptr_t wp0 = g_tickWp[0].load(std::memory_order_relaxed);
        uintptr_t wp1 = g_tickWp[1].load(std::memory_order_relaxed);
        uint32_t h0 = g_tickH[0].load(std::memory_order_relaxed);
        uint32_t h1 = g_tickH[1].load(std::memory_order_relaxed);
        uintptr_t solo = g_soloWp.load(std::memory_order_relaxed);
        uintptr_t mute = 0;
        if (!gap && n == 2 && solo != 0 && wp0 != wp1 && h0 != h1) {
            mute = (wp0 == solo) ? wp0 : ((wp1 == solo) ? wp1 : 0);
        }
        g_muteWp.store(mute, std::memory_order_relaxed);
        if (gap) g_soloWp.store(0, std::memory_order_relaxed);
        else if (n == 1) g_soloWp.store(wp0, std::memory_order_relaxed);

        BuildAudioBlock(g_blk[par]);
        g_blkReady.store(tick, std::memory_order_release);
    } else {
        int spin = 0;
        while (g_blkReady.load(std::memory_order_acquire) != tick) {
            if (++spin > 20000) { lost = true; break; }
            _mm_pause();
        }
    }

    bool muted = !lost && (wp == g_muteWp.load(std::memory_order_relaxed));
    static const float kSilent[kFrames * 3] = {};
    const float* blk = (lost || muted) ? kSilent : g_blk[par];

    float hDb = 0.0f;
    uint32_t hBits = Rd(wp + off::WP_HEADROOM);
    memcpy(&hDb, &hBits, 4);
    float hg = (std::isfinite(hDb) && std::fabs(hDb) <= 24.0f) ? std::pow(10.0f, hDb / 20.0f) : 1.0f;

    uint32_t i = g_tickN.fetch_add(1, std::memory_order_relaxed);
    if (i < 2) {
        g_tickWp[i].store(wp, std::memory_order_relaxed);
        g_tickH[i].store(hBits, std::memory_order_relaxed);
    }

    uint16_t ch = Rw(wp + off::WP_CHANNELS);
    if (ch > 8) ch = 8;
    for (uint16_t ci = 0; ci < ch; ci++) {
        uint16_t slot = Rw(wp + off::WP_SLOTS + 2 * ci);
        if (slot == 0xFFFF) continue;
        const float* src = (ch == 1) ? &blk[2 * kFrames] : &blk[(ci & 1) * kFrames];
        float* dst = reinterpret_cast<float*>(ob + static_cast<size_t>(slot) * 0x400);
        for (size_t k = 0; k < kFrames; k++) dst[k] = src[k] * hg;
    }
}

static uintptr_t __fastcall GenerateFrameHook(uintptr_t wp) {
    using Fn = uintptr_t(__fastcall*)(uintptr_t);
    uintptr_t img = g_image.load(std::memory_order_relaxed);
    uintptr_t r = reinterpret_cast<Fn>(img + off::FN_GENERATE)(wp);
    if ((r & 0xFF) != 0) {
        if (g_traceOn.load(std::memory_order_relaxed)) {
            uint16_t sid = Rw(wp + off::WP_SOUND_ID);
            if (FindStationIdxBySoundId(sid) < 0) {
                uint16_t ch = Rw(wp + off::WP_CHANNELS);
                uint32_t h = Rd(wp + off::WP_HEADROOM);
                PushTraceEvt(4, sid, static_cast<uint32_t>(wp & 0xFFFFFFFF), h, 0, ch, nullptr);
            }
        }
        ReplaceWavePlayerFrame(wp);
    }
    return r;
}

inline bool InstallWavePlayerHook(uintptr_t img) {
    uintptr_t slot = img + off::VT_WAVE_PLAYER;
    if (Rq(slot) != img + off::FN_GENERATE) {
        if (g_logFn) g_logFn("inject: vtable slot 0 mismatch (0x%llX)", (unsigned long long)Rq(slot));
        return false;
    }
    uintptr_t fnPtr = reinterpret_cast<uintptr_t>(&GenerateFrameHook);
    if (!PatchBytes(slot, reinterpret_cast<const uint8_t*>(&fnPtr), 8)) return false;
    if (g_logFn) g_logFn("inject: audWavePlayer GenerateFrame hook installed (vtable+0 -> PCM ring @ 48kHz)");
    return true;
}

// --- Song Title, Artist & Station Name hooks (multi-station, chained safely in front of VISE!) ---
static uint32_t StationGen(size_t idx) {
    if (idx >= kMaxRadioChannels) return 0;
    uint32_t* g = g_stations[idx].songGen;
    return g ? (*g % kKeyStride) : 0;
}

static std::atomic<uintptr_t> g_odNowTitleObj{ 0 };
static std::atomic<uintptr_t> g_odNowArtistObj{ 0 };
static uintptr_t g_odNowTitleBuf = 0;
static uintptr_t g_odNowArtistBuf = 0;
static uint32_t* g_odNowGen = nullptr;

inline void EnsureOdNowPlayingSlot(uintptr_t img) {
    if (g_odNowTitleBuf && g_odNowArtistBuf && g_odNowGen) return;
    uintptr_t vt = img + off::VT_TEXT;
    uintptr_t data = reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!data) return;
    uintptr_t tobj = data, aobj = data + 0x10;
    uintptr_t tbuf = data + 0x100, abuf = data + 0x100 + kBufMax;
    Wq(tobj, vt); Wq(tobj + 8, tbuf);
    Wq(aobj, vt); Wq(aobj + 8, abuf);
    g_odNowTitleBuf = tbuf;
    g_odNowArtistBuf = abuf;
    g_odNowGen = reinterpret_cast<uint32_t*>(data + 0x40);
    g_odNowTitleObj.store(tobj, std::memory_order_release);
    g_odNowArtistObj.store(aobj, std::memory_order_release);
}

inline void SetOdNowPlayingText(const char* title, const char* artist) {
    uintptr_t img = g_image.load(std::memory_order_relaxed);
    if (!img) return;
    EnsureOdNowPlayingSlot(img);
    std::string tStr = FormatUiStringForGame(title ? title : "");
    std::string aStr = FormatUiStringForGame(artist ? artist : "");
    if (g_odNowTitleBuf) {
        size_t n = tStr.size(); if (n >= kBufMax) n = kBufMax - 1;
        memcpy(reinterpret_cast<void*>(g_odNowTitleBuf), tStr.data(), n);
        memset(reinterpret_cast<void*>(g_odNowTitleBuf + n), 0, kBufMax - n);
    }
    if (g_odNowArtistBuf) {
        size_t n = aStr.size(); if (n >= kBufMax) n = kBufMax - 1;
        memcpy(reinterpret_cast<void*>(g_odNowArtistBuf), aStr.data(), n);
        memset(reinterpret_cast<void*>(g_odNowArtistBuf + n), 0, kBufMax - n);
    }
    if (g_odNowGen) (*g_odNowGen)++;
}

static uintptr_t __fastcall ResolveTextHook(uintptr_t ctx, uint32_t key, uintptr_t flag, uintptr_t out) {
    using Fn = uintptr_t(__fastcall*)(uintptr_t, uint32_t, uintptr_t, uintptr_t);
    Fn orig = reinterpret_cast<Fn>(g_origResolve);
    if (key >= kOdNowTitleBase && key < kOdNowTitleBase + kKeyStride) {
        uintptr_t o = g_odNowTitleObj.load(std::memory_order_relaxed);
        if (o) {
            uint32_t m = g_modelNameKey.load(std::memory_order_relaxed);
            if (out && m && orig) { uint64_t any = 0; if (!orig(ctx, m, flag, out)) orig(reinterpret_cast<uintptr_t>(&any), m, flag, out); }
            return o;
        }
    }
    if (key >= kOdNowArtistBase && key < kOdNowArtistBase + kKeyStride) {
        uintptr_t o = g_odNowArtistObj.load(std::memory_order_relaxed);
        if (o) {
            uint32_t m = g_modelNameKey.load(std::memory_order_relaxed);
            if (out && m && orig) { uint64_t any = 0; if (!orig(ctx, m, flag, out)) orig(reinterpret_cast<uintptr_t>(&any), m, flag, out); }
            return o;
        }
    }
    if (key >= kNameKeyBase && key < kNameKeyBase + static_cast<uint32_t>(kMaxRadioChannels)) {
        size_t si = static_cast<size_t>(key - kNameKeyBase);
        uintptr_t o = g_stations[si].nameObj.load(std::memory_order_relaxed);
        if (o) {
            uint32_t m = g_modelNameKey.load(std::memory_order_relaxed);
            if (out && m && orig) {
                uintptr_t res = orig(ctx, m, flag, out);
                if (!res) { uint64_t any = 0; orig(reinterpret_cast<uintptr_t>(&any), m, flag, out); }
            }
            return o;
        }
    }
    if (key >= kTitleBase && key < kTitleBase + static_cast<uint32_t>(kMaxRadioChannels) * kKeyStride) {
        size_t si = static_cast<size_t>(key - kTitleBase) / kKeyStride;
        uintptr_t o = g_stations[si].titleObj.load(std::memory_order_relaxed);
        if (o) return o;
    }
    if (key >= kArtistBase && key < kArtistBase + static_cast<uint32_t>(kMaxRadioChannels) * kKeyStride) {
        size_t si = static_cast<size_t>(key - kArtistBase) / kKeyStride;
        uintptr_t o = g_stations[si].artistObj.load(std::memory_order_relaxed);
        if (o) return o;
    }
    if ((key - kOdTitleBase) < kOdMaxText) {
        uint32_t slot = key - kOdTitleBase;
        uintptr_t o = g_odTextSlots[slot].obj;
        if (o) {
            if (g_onOdTextResolved) g_onOdTextResolved(slot);
            return o;
        }
    }
    uintptr_t img = g_image.load(std::memory_order_relaxed);
    uint32_t ret = img ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(_ReturnAddress()) - img) : 0;
    if (img && !g_odShowsInjected.load(std::memory_order_acquire) && g_customOdShowCount.load(std::memory_order_acquire) > 0 && IsTriggerOdTextKey(key)) {
        TryInjectCustomShowsFromUiThread(img, key, "res_txt", 0, false);
    }
    size_t nOv = g_odTextOverrideCount.load(std::memory_order_acquire);
    for (size_t i = 0; i < nOv; i++) {
        uintptr_t retObj = g_odTextOverrides[i].uiObj ? g_odTextOverrides[i].uiObj : g_odTextOverrides[i].obj;
        if (g_odTextOverrides[i].key == key && retObj) {
            if (out && orig) {
                // Populate caller's packId handle (`*out`) using a valid base-game key so
                // ScaleformText::GetString (0x015047E5 -> 0x00C3F740) accepts [rsi+20h] instead of returning ""!
                uint32_t donorKey = 0xE7C61CA5u;
                uintptr_t r = orig(ctx, donorKey, flag, out);
                if (!r) {
                    uint64_t any = 0;
                    r = orig(reinterpret_cast<uintptr_t>(&any), donorKey, flag, out);
                }
                if (!r) {
                    uint32_t m = g_modelNameKey.load(std::memory_order_relaxed);
                    if (m) {
                        uint64_t any = 0;
                        orig(reinterpret_cast<uintptr_t>(&any), m, flag, out);
                    }
                }
            }
            // Ignore Scaleform Poormaz dropdown-draw caller (0x00C3F600) so rendering list rows doesn't hot-swap tracks
            if (ret != 0x00C3F600u) {
                RecordOdTextCandidate(key, ret, g_odTextOverrides[i].albumIdx, g_odTextOverrides[i].trackIdx);
            }
            g_odTextHits.fetch_add(1, std::memory_order_relaxed);
            g_lastOdTextKey.store(key, std::memory_order_relaxed);
            return retObj;
        }
    }
    if (ret != 0x00C3F600u) CheckBuiltinOdShowKey(key);
    uintptr_t res = orig ? orig(ctx, key, flag, out) : 0;
    if (g_traceOn.load(std::memory_order_relaxed) && key != 0 && key != off::NO_TEXT) {
        char txt[48];
        SafeCopyResolvedText(res, txt);
        uint32_t ret = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(_ReturnAddress()) - g_image.load(std::memory_order_relaxed));
        PushTraceEvt(3, key, ret, static_cast<uint32_t>(flag & 0xFFFFFFFF), 0, 0, txt);
    }
    return res;
}

static uint32_t __fastcall TitleKeyHook(uintptr_t handle) {
    using Fn = uint32_t(__fastcall*)(uintptr_t);
    uint32_t k = reinterpret_cast<Fn>(g_origTitleKey)(handle);
    int si = GetTunedCustomStationIdx();
    if (si >= 0) return kTitleBase + static_cast<uint32_t>(si) * kKeyStride + StationGen(static_cast<size_t>(si));
    return k;
}
static uint32_t __fastcall ArtistKeyHook(uintptr_t handle) {
    using Fn = uint32_t(__fastcall*)(uintptr_t);
    uint32_t k = reinterpret_cast<Fn>(g_origArtistKey)(handle);
    int si = GetTunedCustomStationIdx();
    if (si >= 0) return kArtistBase + static_cast<uint32_t>(si) * kKeyStride + StationGen(static_cast<size_t>(si));
    return k;
}
static void __fastcall TitleStrKeyHook(uint32_t* out, uintptr_t stream) {
    using Fn = void(__fastcall*)(uint32_t*, uintptr_t);
    reinterpret_cast<Fn>(g_origTitleStr)(out, stream);
    if (!out) return;
    int si = FindStationIdxByStream(stream);
    if (si >= 0) {
        *out = kTitleBase + static_cast<uint32_t>(si) * kKeyStride + StationGen(static_cast<size_t>(si));
        return;
    }
    if (IsOdStreamPtr(stream) && g_odActive.load(std::memory_order_acquire)) {
        uint32_t origK = *out;
        uint32_t gen = g_odNowGen ? (*g_odNowGen % kKeyStride) : 0;
        *out = kOdNowTitleBase + gen;
        static std::atomic<uint32_t> s_odTitleLogs{ 0 };
        uint32_t n = s_odTitleLogs.fetch_add(1, std::memory_order_relaxed);
        if (n < 12 && g_logFn) {
            g_logFn("ondemand: TitleStrKeyHook orig=0x%08X -> 0x%08X (stream=0x%llX)", origK, *out, (unsigned long long)stream);
        }
    }
}
static void __fastcall ArtistStrKeyHook(uint32_t* out, uintptr_t stream) {
    using Fn = void(__fastcall*)(uint32_t*, uintptr_t);
    reinterpret_cast<Fn>(g_origArtistStr)(out, stream);
    if (!out) return;
    int si = FindStationIdxByStream(stream);
    if (si >= 0) {
        *out = kArtistBase + static_cast<uint32_t>(si) * kKeyStride + StationGen(static_cast<size_t>(si));
        return;
    }
    if (IsOdStreamPtr(stream) && g_odActive.load(std::memory_order_acquire)) {
        uint32_t origK = *out;
        uint32_t gen = g_odNowGen ? (*g_odNowGen % kKeyStride) : 0;
        *out = kOdNowArtistBase + gen;
        static std::atomic<uint32_t> s_odArtistLogs{ 0 };
        uint32_t n = s_odArtistLogs.fetch_add(1, std::memory_order_relaxed);
        if (n < 12 && g_logFn) {
            g_logFn("ondemand: ArtistStrKeyHook orig=0x%08X -> 0x%08X (stream=0x%llX)", origK, *out, (unsigned long long)stream);
        }
    }
}

inline void SetStationNowPlayingText(size_t idx, const char* title, const char* artist) {
    if (idx >= kMaxRadioChannels) return;
    auto& st = g_stations[idx];
    uintptr_t img = g_image.load(std::memory_order_relaxed);
    if (img) EnsureStationTextSlot(img, idx);
    std::string tStr = FormatUiStringForGame(title ? title : "");
    std::string aStr = FormatUiStringForGame(artist ? artist : "");
    if (st.titleBuf) {
        size_t n = tStr.size(); if (n >= kBufMax) n = kBufMax - 1;
        memcpy(reinterpret_cast<void*>(st.titleBuf), tStr.data(), n);
        memset(reinterpret_cast<void*>(st.titleBuf + n), 0, kBufMax - n);
    }
    if (st.artistBuf) {
        size_t n = aStr.size(); if (n >= kBufMax) n = kBufMax - 1;
        memcpy(reinterpret_cast<void*>(st.artistBuf), aStr.data(), n);
        memset(reinterpret_cast<void*>(st.artistBuf + n), 0, kBufMax - n);
    }
    if (st.songGen) (*st.songGen)++;
}

inline void SetNowPlayingText(const char* title, const char* artist) {
    int si = GetTunedCustomStationIdx();
    if (si >= 0) SetStationNowPlayingText(static_cast<size_t>(si), title, artist);
}

static const char* __fastcall Utf8TextHook(uintptr_t ctx, uint32_t key) {
    uintptr_t img = g_image.load(std::memory_order_relaxed);
    uint32_t ret = img ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(_ReturnAddress()) - img) : 0;
    if (img && !g_odShowsInjected.load(std::memory_order_acquire) && g_customOdShowCount.load(std::memory_order_acquire) > 0 && IsTriggerOdTextKey(key)) {
        TryInjectCustomShowsFromUiThread(img, key, "utf8_txt", 1, false);
    }
    size_t nOv = g_odTextOverrideCount.load(std::memory_order_acquire);
    for (size_t i = 0; i < nOv; i++) {
        uintptr_t useObj = g_odTextOverrides[i].uiObj ? g_odTextOverrides[i].uiObj : g_odTextOverrides[i].obj;
        if (g_odTextOverrides[i].key == key && useObj) {
            uintptr_t strPtr = Rq(useObj + 8);
            if (strPtr) {
                RecordOdTextCandidate(key, ret, g_odTextOverrides[i].albumIdx, g_odTextOverrides[i].trackIdx);
                g_odTextHits.fetch_add(1, std::memory_order_relaxed);
                g_lastOdTextKey.store(key, std::memory_order_relaxed);
                return reinterpret_cast<const char*>(strPtr);
            }
        }
    }
    // Skip CheckBuiltinOdShowKey in Utf8TextHook: in additive mode all 5 built-in carousel tiles render concurrently!
    using Fn = const char* (__fastcall*)(uintptr_t, uint32_t);
    return g_origUtf8Text ? reinterpret_cast<Fn>(g_origUtf8Text)(ctx, key) : nullptr;
}

static const char* __fastcall PoormazTextFilterHook(uint32_t key, const char* engStr) {
    uintptr_t img = g_image.load(std::memory_order_relaxed);
    if (img && !g_odShowsInjected.load(std::memory_order_acquire) && g_customOdShowCount.load(std::memory_order_acquire) > 0 && IsTriggerOdTextKey(key)) {
        TryInjectCustomShowsFromUiThread(img, key, "pm_txt", 2, false);
    }
    size_t nOv = g_odTextOverrideCount.load(std::memory_order_acquire);
    for (size_t i = 0; i < nOv; i++) {
        uintptr_t useObj = g_odTextOverrides[i].uiObj ? g_odTextOverrides[i].uiObj : g_odTextOverrides[i].obj;
        if (g_odTextOverrides[i].key == key && useObj) {
            uintptr_t strPtr = Rq(useObj + 8);
            if (strPtr) {
                // Visual UI override only: do NOT trigger track switches from Poormaz dropdown row rendering!
                g_poormazHits.fetch_add(1, std::memory_order_relaxed);
                g_lastOdTextKey.store(key, std::memory_order_relaxed);
                return reinterpret_cast<const char*>(strPtr);
            }
        }
    }
    using Fn = const char* (__fastcall*)(uint32_t, const char*);
    return g_origPoormazTrans ? reinterpret_cast<Fn>(g_origPoormazTrans)(key, engStr) : engStr;
}

inline bool InstallUtf8TextHooks(uintptr_t img, uintptr_t& cursor) {
    uintptr_t firstTarget = 0;
    int patched = 0;
    uintptr_t relay = EmitAbsJmp(cursor, reinterpret_cast<uintptr_t>(&Utf8TextHook));
    for (int i = 0; i < 4; i++) {
        uintptr_t site = img + off::UTF8_TEXT_SITES[i];
        if (!IsAddrReadable(site, 5) || Rb(site) != 0xE8) continue;
        int32_t oldRel = 0;
        memcpy(&oldRel, reinterpret_cast<const void*>(site + 1), 4);
        uintptr_t oldTgt = static_cast<uintptr_t>(static_cast<int64_t>(site + 5) + oldRel);
        if (!firstTarget) {
            firstTarget = oldTgt;
            g_origUtf8Text = firstTarget;
        }
        int32_t newRel = static_cast<int32_t>(static_cast<int64_t>(relay) - static_cast<int64_t>(site + 5));
        if (PatchBytes(site + 1, reinterpret_cast<const uint8_t*>(&newRel), 4)) patched++;
    }

    // Hook Poormaz Persian translator stub at 0x00C3F49E (`mov rax, winmm+0x34D0; call rax`)
    bool poormazHooked = false;
    uintptr_t pSite = img + off::POORMAZ_LABEL_SITE;
    if (IsAddrReadable(pSite, 5) && Rb(pSite) == 0xE8) {
        int32_t rel = 0;
        memcpy(&rel, reinterpret_cast<const void*>(pSite + 1), 4);
        uintptr_t stub = static_cast<uintptr_t>(static_cast<int64_t>(pSite + 5) + rel);
        if (IsAddrReadable(stub, 0x30)) {
            for (size_t k = 0; k + 12 <= 0x30; k++) {
                if (Rb(stub + k) == 0x48 && Rb(stub + k + 1) == 0xB8 &&
                    Rb(stub + k + 10) == 0xFF && Rb(stub + k + 11) == 0xD0) {
                    uintptr_t slot = stub + k + 2;
                    g_origPoormazTrans = Rq(slot);
                    uintptr_t hookAddr = reinterpret_cast<uintptr_t>(&PoormazTextFilterHook);
                    if (PatchBytes(slot, reinterpret_cast<const uint8_t*>(&hookAddr), 8)) {
                        poormazHooked = true;
                    }
                    break;
                }
            }
        }
    }
    if (g_logFn) g_logFn("songs: utf8 text sites=%d/4 poormaz_filter=%d (orig=0x%llX)",
                         patched, poormazHooked ? 1 : 0, (unsigned long long)g_origPoormazTrans);
    return patched > 0 || poormazHooked;
}

inline bool InstallSongsHooks(uintptr_t img, uintptr_t& cursor) {
    uintptr_t vt = img + off::VT_TEXT;
    if (Rq(vt) != img + off::VT_TEXT_FIRST) {
        if (g_logFn) g_logFn("songs: text vtable mismatch (skipping)");
        return false;
    }
    size_t nSt = g_numStations.load(std::memory_order_acquire);
    for (size_t i = 0; i < nSt; i++) EnsureStationTextSlot(img, i);
    g_songsHookReady.store(true, std::memory_order_release);

    static const uint8_t proRes[6] = { 0x41, 0x57, 0x41, 0x56, 0x41, 0x55 };
    static const uint8_t proKey[5] = { 0x56, 0x48, 0x83, 0xEC, 0x50 };
    static const uint8_t proStr[6] = { 0x56, 0x57, 0x48, 0x83, 0xEC, 0x38 };

    bool ok1 = InstallDetour(cursor, img + off::FN_TEXT_RESOLVE, proRes, 6, reinterpret_cast<uintptr_t>(&ResolveTextHook), g_origResolve, "text_resolve", g_logFn);
    bool ok2 = InstallDetour(cursor, img + off::FN_TITLE_KEY, proKey, 5, reinterpret_cast<uintptr_t>(&TitleKeyHook), g_origTitleKey, "title_key", g_logFn);
    bool ok3 = InstallDetour(cursor, img + off::FN_ARTIST_KEY, proKey, 5, reinterpret_cast<uintptr_t>(&ArtistKeyHook), g_origArtistKey, "artist_key", g_logFn);
    InstallDetour(cursor, img + off::FN_TITLE_STR_KEY, proStr, 6, reinterpret_cast<uintptr_t>(&TitleStrKeyHook), g_origTitleStr, "title_stream_key", g_logFn);
    InstallDetour(cursor, img + off::FN_ARTIST_STR_KEY, proStr, 6, reinterpret_cast<uintptr_t>(&ArtistStrKeyHook), g_origArtistStr, "artist_stream_key", g_logFn);

    if (g_logFn) g_logFn("songs: resolve=%d title=%d artist=%d", ok1 ? 1 : 0, ok2 ? 1 : 0, ok3 ? 1 : 0);
    return ok1 && ok2 && ok3;
}

// --- Wheel Icon & Live Embedded Cover Art Texture Swap ---
static void TlsReady(uintptr_t img) {
    thread_local bool s_done = false;
    if (s_done) return;
    s_done = true;
    uintptr_t* tlsArray = reinterpret_cast<uintptr_t*>(__readgsqword(0x58));
    uintptr_t block = tlsArray[Rd(img + off::G_TLS_INDEX)];
    if (!block || Rb(block + 8) == 0) {
        using Fn = uintptr_t(__fastcall*)();
        reinterpret_cast<Fn>(img + off::FN_TLS_INIT)();
    }
}

static uintptr_t CreateRgbaTextureWithKey(uintptr_t img, uint64_t iconKey, uintptr_t pixelBuf) {
    // 256x256 R8G8B8A8_UNORM linear (swizzle byte 0) with 256-byte spare room!
    uint8_t desc[256] = {};
    static const uint8_t kDesc[16] = { 0x00,0x01,0x00,0x01,0x01,0x00,0x01,0x1C,0x00,0x00,0x01,0x00,0x40,0x00,0x00,0x00 };
    memcpy(desc, kDesc, 16);
    uint8_t placement[256] = {};
    uint64_t b = pixelBuf, sz = kArtBytes;
    memcpy(placement + 0x10, &b, 8);
    memcpy(placement + 0x18, &sz, 8);
    uint8_t clearBuf[256] = {};
    using Fn = uint64_t(__fastcall*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
    return static_cast<uintptr_t>(reinterpret_cast<Fn>(img + off::FN_CREATE_TEX)(
        iconKey, reinterpret_cast<uint64_t>(desc), 1, 2, reinterpret_cast<uint64_t>(placement), 8, 0,
        reinterpret_cast<uint64_t>(clearBuf), 0, 0));
}

inline std::atomic<int32_t> g_odPoolIdx{ -1 };

static uint64_t __fastcall LookupTexHook(uint64_t key, uint64_t a2) {
    uintptr_t img = g_image.load(std::memory_order_relaxed);
    uintptr_t ret = reinterpret_cast<uintptr_t>(_ReturnAddress()) - img;
    if (g_traceOn.load(std::memory_order_relaxed) && key != 0) {
        PushTraceEvt(1, key, static_cast<uint32_t>(ret), static_cast<uint32_t>(a2 & 0xFFFFFFFF));
    }
    bool matchSite = (ret == off::LOOKUP_SITE_1 || ret == off::LOOKUP_SITE_2 || ret == off::LOOKUP_SITE_3);
    bool allowOdSite = matchSite;
    if (img && !g_odShowsInjected.load(std::memory_order_acquire) && g_customOdShowCount.load(std::memory_order_acquire) > 0 &&
        (ret == off::LOOKUP_SITE_3 || key == 0xD24270890C94617AULL || key == 0x18B5B78AD0F5E6F6ULL)) {
        TryInjectCustomShowsFromUiThread(img, key, "lkp_tex", 3, true);
    }
    if (key >= kOwnIconBase && key < kOwnIconBase + static_cast<uint64_t>(kMaxRadioChannels)) {
        uintptr_t e = g_stations[key - kOwnIconBase].iconEntry.load(std::memory_order_acquire);
        if (e && matchSite) return static_cast<uint64_t>(e);
    }
    if (key >= kOdIconBase && key < kOdIconBase + kOdMaxIcons) {
        uintptr_t e = g_odIcons[key - kOdIconBase].entry;
        if (e && allowOdSite) return static_cast<uint64_t>(e);
    }
    {
        uint32_t nIc = g_odIconCount.load(std::memory_order_acquire);
        for (uint32_t i = 0; i < nIc; i++) {
            if (g_odIcons[i].matchKey == key && g_odIcons[i].entry) {
                if (allowOdSite) {
                    static std::atomic<uint32_t> s_lkpLog{ 0 };
                    uint32_t n = s_lkpLog.fetch_add(1, std::memory_order_relaxed);
                    if (n < 12 && g_logFn) {
                        g_logFn("icon: LookupTex od[%u] key=0x%llX ret=0x%llX -> entry=0x%llX",
                                i, (unsigned long long)key, (unsigned long long)ret, (unsigned long long)g_odIcons[i].entry);
                    }
                    return static_cast<uint64_t>(g_odIcons[i].entry);
                }
                static std::atomic<uint32_t> s_lkpSkipLog{ 0 };
                uint32_t sn = s_lkpSkipLog.fetch_add(1, std::memory_order_relaxed);
                if (sn < 8 && g_logFn) {
                    g_logFn("icon: LookupTex SKIP od[%u] key=0x%llX ret=0x%llX (pool=%d)",
                            i, (unsigned long long)key, (unsigned long long)ret, g_odPoolIdx.load(std::memory_order_relaxed));
                }
                break;
            }
        }
    }
    using Fn = uint64_t(__fastcall*)(uint64_t, uint64_t);
    return reinterpret_cast<Fn>(g_origLookupTex)(key, a2);
}

static uint64_t __fastcall LoadedTexHook(uint64_t obj, uint64_t a2) {
    if (obj) {
        uintptr_t img = g_image.load(std::memory_order_relaxed);
        uintptr_t ret = reinterpret_cast<uintptr_t>(_ReturnAddress()) - img;
        uint64_t key = Rq(static_cast<uintptr_t>(obj) + 8);
        if (img && !g_odShowsInjected.load(std::memory_order_acquire) && g_customOdShowCount.load(std::memory_order_acquire) > 0 &&
            (key == 0xD24270890C94617AULL || key == 0x18B5B78AD0F5E6F6ULL)) {
            TryInjectCustomShowsFromUiThread(img, key, "ldd_tex", 4, true);
        }
        if (g_traceOn.load(std::memory_order_relaxed) && key != 0) {
            PushTraceEvt(2, key, static_cast<uint32_t>(ret), static_cast<uint32_t>(a2 & 0xFFFFFFFF));
        }
        bool matchLoadedSite = (ret == off::LOADED_SITE_1 || ret == off::LOADED_SITE_2 || ret == off::LOADED_SITE_3);
        if (key >= kOwnIconBase && key < kOwnIconBase + static_cast<uint64_t>(kMaxRadioChannels)) {
            if (g_stations[key - kOwnIconBase].iconEntry.load(std::memory_order_acquire) && matchLoadedSite) return 1;
        }
        if (key >= kOdIconBase && key < kOdIconBase + kOdMaxIcons) {
            if (g_odIcons[key - kOdIconBase].entry && matchLoadedSite) return 1;
        }
        {
            uint32_t nIc = g_odIconCount.load(std::memory_order_acquire);
            for (uint32_t i = 0; i < nIc; i++) {
                if (g_odIcons[i].matchKey == key && g_odIcons[i].entry) {
                    if (matchLoadedSite) {
                        static std::atomic<uint32_t> s_lddLog{ 0 };
                        uint32_t n = s_lddLog.fetch_add(1, std::memory_order_relaxed);
                        if (n < 8 && g_logFn) {
                            g_logFn("icon: LoadedTex od[%u] key=0x%llX ret=0x%llX -> 1",
                                    i, (unsigned long long)key, (unsigned long long)ret);
                        }
                        return 1;
                    }
                    static std::atomic<uint32_t> s_lddSkipLog{ 0 };
                    uint32_t sn = s_lddSkipLog.fetch_add(1, std::memory_order_relaxed);
                    if (sn < 8 && g_logFn) {
                        g_logFn("icon: LoadedTex SKIP od[%u] key=0x%llX ret=0x%llX",
                                i, (unsigned long long)key, (unsigned long long)ret);
                    }
                    break;
                }
            }
        }
    }
    using Fn = uint64_t(__fastcall*)(uint64_t, uint64_t);
    return reinterpret_cast<Fn>(g_origLoadedTex)(obj, a2);
}

inline bool InstallIconHooks(uintptr_t img, const std::vector<uint8_t>& defaultRgba, uintptr_t& cursor) {
    if (defaultRgba.size() != kArtBytes) return false;
    uintptr_t buf = reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr, 0x40000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!buf) return false;
    memcpy(reinterpret_cast<void*>(buf), defaultRgba.data(), kArtBytes);
    g_globalDefaultIconBuf.store(buf, std::memory_order_seq_cst);

    static const uint8_t proLkp[5] = { 0x56, 0x48, 0x83, 0xEC, 0x20 };
    static const uint8_t proLdd[6] = { 0x41, 0x57, 0x41, 0x56, 0x41, 0x55 };
    bool ok1 = InstallDetour(cursor, img + off::FN_LOOKUP_TEX, proLkp, 5, reinterpret_cast<uintptr_t>(&LookupTexHook), g_origLookupTex, "lookup_tex", g_logFn);
    bool ok2 = InstallDetour(cursor, img + off::FN_LOADED_TEX, proLdd, 6, reinterpret_cast<uintptr_t>(&LoadedTexHook), g_origLoadedTex, "loaded_tex", g_logFn);
    if (g_logFn) g_logFn("icon: hooks installed (lookup=%d loaded=%d)", ok1 ? 1 : 0, ok2 ? 1 : 0);
    return ok1 && ok2;
}

inline void QueueStationCoverArt(size_t idx, const std::vector<uint8_t>& rgba256) {
    if (idx >= kMaxRadioChannels || rgba256.size() != kArtBytes) return;
    auto& st = g_stations[idx];
    std::lock_guard<std::mutex> lk(g_stationArtMtx);
    st.pendingArt = rgba256;
    st.hasPendingArt = true;
}

inline void SetStationInitialCover(size_t idx, const std::vector<uint8_t>& rgba256) {
    if (idx >= kMaxRadioChannels || rgba256.size() != kArtBytes) return;
    auto& st = g_stations[idx];
    uintptr_t buf = st.defaultIconBuf.load(std::memory_order_acquire);
    if (!buf) {
        buf = reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr, 0x40000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (buf) st.defaultIconBuf.store(buf, std::memory_order_release);
    }
    if (buf) memcpy(reinterpret_cast<void*>(buf), rgba256.data(), kArtBytes);
    if (st.iconEntry.load(std::memory_order_acquire) != 0) {
        QueueStationCoverArt(idx, rgba256);
    }
}

inline bool AnyStationIconPublished() {
    size_t nSt = g_numStations.load(std::memory_order_acquire);
    for (size_t i = 0; i < nSt; i++) {
        if (g_stations[i].iconEntry.load(std::memory_order_acquire) != 0) return true;
    }
    return false;
}

inline void KeepWheelIcon(uintptr_t img) {
    uintptr_t globalDefBuf = g_globalDefaultIconBuf.load(std::memory_order_seq_cst);
    if (!globalDefBuf || !Rq(img + off::G_SLOTS)) return;
    size_t nSt = g_numStations.load(std::memory_order_acquire);
    if (nSt == 0) return;
    TlsReady(img);

    uintptr_t r = RadioObject(img);
    if (!r) return;
    uintptr_t slots = Rq(img + off::G_SLOTS);

    // Check if any stock wheel icon is resident before publishing custom station icons
    static std::atomic<bool> s_stockReady{ false };
    if (!s_stockReady.load(std::memory_order_acquire)) {
        uintptr_t tab = Rq(r + off::O_TAB);
        uint32_t n = Rd(r + off::O_TAB_CNT) & 0xFFFF;
        bool ready = false;
        using LkpFn = uint64_t(__fastcall*)(uint64_t, uint64_t);
        auto lkp = reinterpret_cast<LkpFn>(g_origLookupTex ? g_origLookupTex : (img + off::FN_LOOKUP_TEX));
        for (uint32_t i = 0; i < n && i < 64; i++) {
            uintptr_t row = tab + i * off::ROW_SIZE;
            uint32_t rowHash = Rd(row);
            uint64_t key = Rq(row + 8);
            if (IsCustomStationHash(rowHash) || !key ||
                (key >= kOwnIconBase && key < kOwnIconBase + static_cast<uint64_t>(kMaxRadioChannels))) continue;
            uintptr_t e = static_cast<uintptr_t>(lkp(key, 0));
            if (!e) continue;
            uint16_t sidx = Rw(e + 6);
            uintptr_t s = slots + 16 * static_cast<size_t>(sidx);
            if (sidx && Rq(s) && Rb(s + 0xC) && Rb(s + 0xE)) { ready = true; break; }
        }
        if (!ready) return;
        s_stockReady.store(true, std::memory_order_release);
    }

    bool anyPublished = false;
    for (size_t i = 0; i < nSt; i++) {
        auto& st = g_stations[i];
        if (st.iconEntry.load(std::memory_order_acquire) == 0) {
            uintptr_t initBuf = st.defaultIconBuf.load(std::memory_order_acquire);
            if (!initBuf) initBuf = globalDefBuf;
            uint32_t total = Rd(img + off::G_SLOT_N);
            uint32_t used  = Rd(img + off::G_SLOT_USED);
            if (total <= used + 256) break;

            uintptr_t tex = CreateRgbaTextureWithKey(img, st.iconKey, initBuf);
            if (!tex) continue;
            uintptr_t view = Rq(tex + 0x28);
            uintptr_t rec  = view ? Rq(view + 0x18) : 0;
            if (!rec) continue;

            uintptr_t entry = reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
            if (!entry) continue;
            Wq(entry, off::DESC_CLASS);
            using AllocFn = void(__fastcall*)(uintptr_t);
            reinterpret_cast<AllocFn>(img + off::FN_SLOT_ALLOC)(entry);
            uint16_t idx = Rw(entry + 6);
            if (!idx) continue;

            uintptr_t s = slots + 16 * static_cast<size_t>(idx);
            Wq(s, tex);
            Wd(s + 8, 1);
            *reinterpret_cast<uint8_t*>(s + 0xC) = 1;
            *reinterpret_cast<uint8_t*>(s + 0xD) = 1;
            *reinterpret_cast<uint8_t*>(s + 0xE) = 1;
            *reinterpret_cast<uint8_t*>(s + 0xF) = 0;

            st.iconRecord.store(rec);
            st.viewRecord.store(rec);
            st.iconTex.store(tex);
            st.curTex.store(tex);
            st.iconSlot.store(s);
            st.iconEntry.store(entry, std::memory_order_release);
            anyPublished = true;
            if (g_logFn) g_logFn("icon: published wheel texture[%zu] 0x%llX in slot %u", i, (unsigned long long)tex, idx);
            continue;
        }

        // Apply pending cover art swap safely via stable view's descriptor record pointer (+0x18)
        std::vector<uint8_t> newPx;
        {
            std::lock_guard<std::mutex> lk(g_stationArtMtx);
            if (st.hasPendingArt) { newPx.swap(st.pendingArt); st.hasPendingArt = false; }
        }
        if (!newPx.empty() && newPx.size() == kArtBytes) {
            uint32_t slotId = st.coverIdx & 3u;
            if (!st.coverBufs[slotId]) {
                st.coverBufs[slotId] = reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr, 0x40000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
            }
            uintptr_t b = st.coverBufs[slotId];
            if (b) {
                st.coverIdx++;
                memcpy(reinterpret_cast<void*>(b), newPx.data(), kArtBytes);
                uintptr_t t = CreateRgbaTextureWithKey(img, st.iconKey, b);
                if (t) {
                    uintptr_t v = Rq(t + 0x28);
                    uintptr_t rec = v ? Rq(v + 0x18) : 0;
                    uintptr_t baseTex = st.iconTex.load(std::memory_order_relaxed);
                    uintptr_t baseView = baseTex ? Rq(baseTex + 0x28) : 0;
                    uintptr_t left = st.viewRecord.load(std::memory_order_relaxed);
                    if (rec && baseView && left && Rq(baseView + 0x18) == left) {
                        Wq(baseView + 0x18, rec);
                        st.viewRecord.store(rec, std::memory_order_relaxed);
                        st.curTex.store(t, std::memory_order_relaxed);
                    }
                }
            }
        }
    }
    if (anyPublished) SetRadioChanged(r);
}

// --- On-Demand (ALBUM) Dynamic Text, Cover Icon & ST141_OD Helpers ---
inline uint32_t AllocOdText(uintptr_t img, const std::string& utf8) {
    std::lock_guard<std::mutex> lk(g_odMtx);
    uint32_t idx = g_odTextCount.load(std::memory_order_relaxed);
    if (idx >= kOdMaxText) return off::NO_TEXT;
    if (!g_odTextHeap) {
        g_odTextHeap = reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr, 0x40000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!g_odTextHeap) return off::NO_TEXT;
        g_odTextCursor = g_odTextHeap;
    }
    size_t len = utf8.size();
    if (len > 220) len = 220;
    uintptr_t obj = g_odTextCursor;
    uintptr_t strBuf = obj + 0x10;
    g_odTextCursor += 0x100;
    Wq(obj, img + off::VT_TEXT);
    Wq(obj + 8, strBuf);
    memcpy(reinterpret_cast<void*>(strBuf), utf8.data(), len);
    *reinterpret_cast<char*>(strBuf + len) = 0;
    g_odTextSlots[idx].obj = obj;
    g_odTextSlots[idx].buf = strBuf;
    g_odTextCount.store(idx + 1, std::memory_order_release);
    return kOdTitleBase + idx;
}

static constexpr uint32_t kOdPoolCap = 128;
struct alignas(16) OdPoolHeader {
    uint64_t entriesPtr;   // +0x00
    uint64_t pad08;        // +0x08
    uint64_t keysPtr;      // +0x10
    uint64_t sizesPtr;     // +0x18 (21-bit packed per 3 entries, read by 0x04ED3230)
    uint32_t count;        // +0x20
    uint32_t pad24;        // +0x24
    uint64_t pad28;        // +0x28
    uint8_t  active30;     // +0x30
    uint8_t  pad31[7];     // +0x31..0x37
};
inline OdPoolHeader g_odPoolHdr = {};
alignas(16) inline uint64_t g_odPoolEntries[kOdPoolCap] = {};
alignas(16) inline uint64_t g_odPoolKeys[kOdPoolCap] = {};
alignas(16) inline uint64_t g_odPoolSizes[(kOdPoolCap + 2) / 3] = {};
inline std::atomic<uint32_t> g_odPoolNextSlot{ 0 };

inline int32_t EnsureOdPool(uintptr_t img) {
    int32_t cur = g_odPoolIdx.load(std::memory_order_acquire);
    if (cur >= 0) return cur;
    uint32_t nPools = Rd(img + 0x0929CF18);
    // Reserve an unused tail slot inside the 256-entry G_POOL / HANDLE_PAGES tables so 0x03E42300 handles validate cleanly.
    for (int32_t p = 250; p >= 200; p--) {
        if (static_cast<uint32_t>(p) <= nPools + 8) break;
        if (Rq(img + 0x0929CF20 + static_cast<size_t>(p) * 8) == 0 &&
            Rq(img + 0x098D4B40 + static_cast<size_t>(p + 1) * 8) == 0) {
            g_odPoolHdr.entriesPtr = reinterpret_cast<uintptr_t>(g_odPoolEntries);
            g_odPoolHdr.keysPtr    = reinterpret_cast<uintptr_t>(g_odPoolKeys);
            g_odPoolHdr.sizesPtr   = reinterpret_cast<uintptr_t>(g_odPoolSizes);
            g_odPoolHdr.count      = kOdPoolCap;
            g_odPoolHdr.active30   = 1;
            Wq(img + 0x0929CF20 + static_cast<size_t>(p) * 8, reinterpret_cast<uintptr_t>(&g_odPoolHdr));
            Wq(img + 0x098D4B40 + static_cast<size_t>(p + 1) * 8, reinterpret_cast<uintptr_t>(g_odPoolEntries));
            g_odPoolIdx.store(p, std::memory_order_release);
            if (g_logFn) g_logFn("icon: registered OD descriptor pool at idx=%d (nPools=%u)", p, nPools);
            return p;
        }
    }
    return -1;
}

inline uintptr_t RegisterOdSlotEntry(uintptr_t img, uint64_t matchKey, uintptr_t tex) {
    int32_t poolIdx = EnsureOdPool(img);
    uint32_t pSlot = g_odPoolNextSlot.load(std::memory_order_relaxed);
    uintptr_t entry = 0;
    bool inPool = (poolIdx >= 0 && pSlot < kOdPoolCap);
    if (inPool) {
        g_odPoolNextSlot.store(pSlot + 1, std::memory_order_relaxed);
        entry = reinterpret_cast<uintptr_t>(&g_odPoolEntries[pSlot]);
        g_odPoolEntries[pSlot] = 0;
        g_odPoolKeys[pSlot] = matchKey;
    } else {
        entry = reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!entry) return 0;
    }
    Wq(entry, off::DESC_CLASS);
    if (inPool) *reinterpret_cast<uint8_t*>(entry + 4) = static_cast<uint8_t>(poolIdx);
    using AllocFn = void(__fastcall*)(uintptr_t);
    reinterpret_cast<AllocFn>(img + off::FN_SLOT_ALLOC)(entry);
    uint16_t idx = Rw(entry + 6);
    if (!idx) return 0;

    uintptr_t slots = Rq(img + off::G_SLOTS);
    uintptr_t s = slots + 16 * static_cast<size_t>(idx);
    Wq(s, tex);
    // Keep a safe refcount floor so 0x000E9BE0(+1) / 0x00108700(-1) UI handle churn never frees the GPU slot.
    Wd(s + 8, 0x100);
    *reinterpret_cast<uint8_t*>(s + 0xC) = 1;
    *reinterpret_cast<uint8_t*>(s + 0xD) = 1;
    *reinterpret_cast<uint8_t*>(s + 0xE) = 1;
    *reinterpret_cast<uint8_t*>(s + 0xF) = 0;
    return entry;
}

inline uint64_t PublishOdIcon(uintptr_t img, uint32_t slotIdx, const std::vector<uint8_t>& rgba256) {
    if (slotIdx >= kOdMaxIcons || rgba256.size() != kArtBytes || !Rq(img + off::G_SLOTS)) return 0;
    TlsReady(img);
    uint64_t key = kOdIconBase + slotIdx;
    uintptr_t pxBuf = reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr, 0x40000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!pxBuf) return 0;
    memcpy(reinterpret_cast<void*>(pxBuf), rgba256.data(), kArtBytes);

    uintptr_t tex = CreateRgbaTextureWithKey(img, key, pxBuf);
    if (!tex) return 0;
    uintptr_t view = Rq(tex + 0x28);
    uintptr_t rec  = view ? Rq(view + 0x18) : 0;
    if (!rec) return 0;

    uint32_t total = Rd(img + off::G_SLOT_N);
    uint32_t used  = Rd(img + off::G_SLOT_USED);
    if (total <= used + 256) return 0;

    uintptr_t entry = RegisterOdSlotEntry(img, key, tex);
    if (!entry) return 0;

    g_odIcons[slotIdx].matchKey = key;
    g_odIcons[slotIdx].tex = tex;
    g_odIcons[slotIdx].viewRec = rec;
    g_odIcons[slotIdx].entry = entry;
    return key;
}

inline bool PublishOdOverrideIcon(uintptr_t img, uint32_t slotIdx, uint64_t targetBuiltinIconKey, const std::vector<uint8_t>& rgba256) {
    if (slotIdx >= kOdMaxIcons || rgba256.size() != kArtBytes || !Rq(img + off::G_SLOTS)) return false;
    TlsReady(img);
    // Create GPU texture using custom key directly when in custom range, else kOdIconBase + slotIdx
    uint64_t gpuKey = (targetBuiltinIconKey >= 0xE3B0000000000000ULL) ? targetBuiltinIconKey : (kOdIconBase + slotIdx);
    uintptr_t pxBuf = reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr, 0x40000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!pxBuf) return false;
    memcpy(reinterpret_cast<void*>(pxBuf), rgba256.data(), kArtBytes);

    uintptr_t tex = CreateRgbaTextureWithKey(img, gpuKey, pxBuf);
    if (!tex) return false;
    uintptr_t view = Rq(tex + 0x28);
    uintptr_t rec  = view ? Rq(view + 0x18) : 0;
    if (!rec) return false;

    uint32_t total = Rd(img + off::G_SLOT_N);
    uint32_t used  = Rd(img + off::G_SLOT_USED);
    if (total <= used + 256) return false;

    uintptr_t entry = RegisterOdSlotEntry(img, targetBuiltinIconKey, tex);
    if (!entry) return false;

    g_odIcons[slotIdx].matchKey = targetBuiltinIconKey;
    g_odIcons[slotIdx].tex = tex;
    g_odIcons[slotIdx].viewRec = rec;
    g_odIcons[slotIdx].entry = entry;
    uint32_t prev = g_odIconCount.load(std::memory_order_relaxed);
    if (slotIdx + 1 > prev) g_odIconCount.store(slotIdx + 1, std::memory_order_release);
    return true;
}

static uintptr_t __fastcall OdPlayHook(uintptr_t st, uint32_t* pEpHash, uintptr_t a3, uintptr_t a4) {
    uint32_t epHash = pEpHash ? *pEpHash : 0;
    uintptr_t img = g_image.load(std::memory_order_relaxed);
    if (img && !g_odShowsInjected.load(std::memory_order_acquire) && g_customOdShowCount.load(std::memory_order_acquire) > 0) {
        TryInjectCustomShowsFromUiThread(img, epHash, "od_play", 5, true);
    }
    int foundA = -1, foundT = -1;
    if (epHash) {
        g_lastOdPlayEp.store(epHash, std::memory_order_relaxed);
        size_t n = g_odEpActionCount.load(std::memory_order_acquire);
        for (size_t i = 0; i < n; i++) {
            if (g_odEpActions[i].epHash == epHash) {
                foundA = g_odEpActions[i].albumIdx;
                foundT = g_odEpActions[i].trackIdx;
                break;
            }
        }
    }
    uint32_t donorEp = 0xEDBD5CF7u;
    uint32_t* passPtr = (foundA >= 0) ? &donorEp : pEpHash;
    if (foundA >= 0) {
        g_odCommandOwned.store(true, std::memory_order_release);
        g_candBuiltinShow.store(false, std::memory_order_release);
        g_candOdAlbum.store(foundA, std::memory_order_relaxed);
        g_candOdTrack.store(foundT, std::memory_order_relaxed);
    } else if (epHash) {
        g_odCommandOwned.store(false, std::memory_order_release);
        g_candBuiltinShow.store(true, std::memory_order_release);
    }
    using Fn = uintptr_t(__fastcall*)(uintptr_t, uint32_t*, uintptr_t, uintptr_t);
    uintptr_t res = reinterpret_cast<Fn>(g_origOdPlay)(st, passPtr, a3, a4);
    if (epHash && g_onOdEpisodeCmd) g_onOdEpisodeCmd(foundA, foundT, true);
    return res;
}

static uintptr_t __fastcall GetStationByHashHook(uintptr_t mgr, uint32_t hash) {
    int alb = -1;
    if (hash && FindOdShowAlbum(hash, &alb)) {
        uintptr_t od = g_odStation.load(std::memory_order_acquire);
        if (od) return od;
    }
    using Fn = uintptr_t(__fastcall*)(uintptr_t, uint32_t);
    return reinterpret_cast<Fn>(g_origGetStation)(mgr, hash);
}

static uint8_t __fastcall OdChkHook(uintptr_t st, uint32_t epHash) {
    int foundA = -1, foundT = -1;
    uint32_t passHash = epHash;
    if (FindOdEpAction(epHash, &foundA, &foundT)) {
        passHash = 0xEDBD5CF7u;
    }
    using Fn = uint8_t(__fastcall*)(uintptr_t, uint32_t);
    uint8_t res = reinterpret_cast<Fn>(g_origOdChk)(st, passHash);
    if (g_logFn && st == g_odStation.load(std::memory_order_relaxed)) {
        static std::atomic<uint32_t> s_chkLogs{ 0 };
        static std::atomic<uint32_t> s_lastLoggedEp{ 0 };
        uint32_t prev = s_lastLoggedEp.load(std::memory_order_relaxed);
        if (epHash != prev && s_chkLogs.fetch_add(1, std::memory_order_relaxed) < 32) {
            s_lastLoggedEp.store(epHash, std::memory_order_relaxed);
            uintptr_t img = g_image.load(std::memory_order_relaxed);
            uint32_t ret = img ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(_ReturnAddress()) - img) : 0;
            g_logFn("ondemand: OdChkHook ep=0x%08X (a=%d t=%d) origRes=%u ret=0x%08X", epHash, foundA, foundT, res, ret);
        }
    }
    if (foundA >= 0) {
        return 1;
    }
    return res;
}

static uintptr_t __fastcall OdEpChk2Hook(uintptr_t st, uint32_t epHash) {
    int foundA = -1, foundT = -1;
    uint32_t passHash = epHash;
    if (FindOdEpAction(epHash, &foundA, &foundT)) {
        passHash = 0xEDBD5CF7u;
    }
    using Fn = uintptr_t(__fastcall*)(uintptr_t, uint32_t);
    return reinterpret_cast<Fn>(g_origOdEpChk2)(st, passHash);
}

static void LogOdBtOnce(const char* tag, std::atomic<uint32_t>& guard, uintptr_t img) {
    if (guard.fetch_add(1, std::memory_order_relaxed) != 0 || !g_logFn) return;
    void* raw[14] = {};
    USHORT n = RtlCaptureStackBackTrace(1, 14, raw, nullptr);
    char buf[512] = {};
    int pos = snprintf(buf, sizeof(buf), "ondemand: BT[%s] n=%u:", tag, n);
    for (USHORT i = 0; i < n && pos < (int)sizeof(buf) - 24; i++) {
        uintptr_t p = reinterpret_cast<uintptr_t>(raw[i]);
        if (img && p >= img && p < img + 0xB06D000ULL) {
            pos += snprintf(buf + pos, sizeof(buf) - pos, " +0x%llX", (unsigned long long)(p - img));
        } else {
            pos += snprintf(buf + pos, sizeof(buf) - pos, " 0x%llX", (unsigned long long)p);
        }
    }
    g_logFn("%s", buf);
}

static uint32_t __fastcall Od8FC0Hook(uint32_t stHash, uint32_t epHash) {
    using Fn = uint32_t(__fastcall*)(uint32_t, uint32_t);
    uint32_t r = reinterpret_cast<Fn>(g_origOd8FC0)(stHash, epHash);
    if (GetTickCount64() < g_odDiagUntilMs.load(std::memory_order_relaxed)) {
        static std::atomic<uint32_t> s_c{ 0 };
        if (s_c.fetch_add(1, std::memory_order_relaxed) < 24 && g_logFn) {
            g_logFn("ondemand: [0x04C08FC0] st=0x%08X ep=0x%08X -> 0x%08X (%d)", stHash, epHash, r, (int)r);
        }
    }
    return r;
}

static uint32_t __fastcall Od8A50Hook(uintptr_t a1, uint32_t a2, uintptr_t a3, uintptr_t a4) {
    using Fn = uint32_t(__fastcall*)(uintptr_t, uint32_t, uintptr_t, uintptr_t);
    uint32_t r = reinterpret_cast<Fn>(g_origOd8A50)(a1, a2, a3, a4);
    if (GetTickCount64() < g_odDiagUntilMs.load(std::memory_order_relaxed)) {
        static std::atomic<uint32_t> s_c{ 0 };
        if (s_c.fetch_add(1, std::memory_order_relaxed) < 16 && g_logFn) {
            g_logFn("ondemand: [0x04C08A50] a2=0x%08X -> %u", a2, r);
        }
    }
    return r;
}

static uint8_t __fastcall Od66A0Hook(uintptr_t ctx) {
    using Fn = uint8_t(__fastcall*)(uintptr_t);
    uint8_t r = reinterpret_cast<Fn>(g_origOd66A0)(ctx);
    if (GetTickCount64() < g_odDiagUntilMs.load(std::memory_order_relaxed)) {
        static std::atomic<uint32_t> s_c{ 0 };
        uint32_t n = s_c.fetch_add(1, std::memory_order_relaxed);
        if ((n < 4 || (n % 120) == 0) && g_logFn) {
            g_logFn("ondemand: [0x04BF66A0 inOD?] -> %u", r);
        }
    }
    return r;
}

static uint8_t __fastcall Snd6420Hook(int32_t s) {
    using Fn = uint8_t(__fastcall*)(int32_t);
    uint8_t r = reinterpret_cast<Fn>(g_origSnd6420)(s);
    if (GetTickCount64() < g_odDiagUntilMs.load(std::memory_order_relaxed)) {
        static std::atomic<uint32_t> s_c{ 0 };
        uint32_t n = s_c.fetch_add(1, std::memory_order_relaxed);
        if ((n < 8 || (n % 120) == 0) && g_logFn) g_logFn("ondemand: [0x04C06420] s=%d -> %u", s, r);
    }
    return r;
}
static uint8_t __fastcall Snd63D0Hook(int32_t s) {
    using Fn = uint8_t(__fastcall*)(int32_t);
    uint8_t r = reinterpret_cast<Fn>(g_origSnd63D0)(s);
    if (GetTickCount64() < g_odDiagUntilMs.load(std::memory_order_relaxed)) {
        static std::atomic<uint32_t> s_c{ 0 };
        uint32_t n = s_c.fetch_add(1, std::memory_order_relaxed);
        if ((n < 8 || (n % 120) == 0) && g_logFn) g_logFn("ondemand: [0x04C063D0] s=%d -> %u", s, r);
    }
    return r;
}
static uint8_t __fastcall Snd63A0Hook(int32_t s) {
    using Fn = uint8_t(__fastcall*)(int32_t);
    uint8_t r = reinterpret_cast<Fn>(g_origSnd63A0)(s);
    if (GetTickCount64() < g_odDiagUntilMs.load(std::memory_order_relaxed)) {
        static std::atomic<uint32_t> s_c{ 0 };
        uint32_t n = s_c.fetch_add(1, std::memory_order_relaxed);
        if ((n < 8 || (n % 120) == 0) && g_logFn) g_logFn("ondemand: [0x04C063A0] s=%d -> %u", s, r);
    }
    return r;
}
static uint8_t __fastcall Snd6360Hook(int32_t s) {
    using Fn = uint8_t(__fastcall*)(int32_t);
    uint8_t r = reinterpret_cast<Fn>(g_origSnd6360)(s);
    if (GetTickCount64() < g_odDiagUntilMs.load(std::memory_order_relaxed)) {
        static std::atomic<uint32_t> s_c{ 0 };
        uint32_t n = s_c.fetch_add(1, std::memory_order_relaxed);
        if ((n < 8 || (n % 120) == 0) && g_logFn) g_logFn("ondemand: [0x04C06360] s=%d -> %u", s, r);
    }
    return r;
}
static uint32_t __fastcall Snd6320Hook(int32_t s) {
    using Fn = uint32_t(__fastcall*)(int32_t);
    uint32_t r = reinterpret_cast<Fn>(g_origSnd6320)(s);
    if (GetTickCount64() < g_odDiagUntilMs.load(std::memory_order_relaxed)) {
        static std::atomic<uint32_t> s_c{ 0 };
        uint32_t n = s_c.fetch_add(1, std::memory_order_relaxed);
        if ((n < 8 || (n % 120) == 0) && g_logFn) g_logFn("ondemand: [0x04C06320] s=%d -> %u", s, r);
    }
    return r;
}

static double __fastcall Snd009D7290Hook(uintptr_t mgr, uint32_t idx) {
    using Fn = double(__fastcall*)(uintptr_t, uint32_t);
    double r = reinterpret_cast<Fn>(g_origSnd009D7290)(mgr, idx);
    if (GetTickCount64() < g_odDiagUntilMs.load(std::memory_order_relaxed)) {
        static std::atomic<uint32_t> s_c{ 0 };
        if (s_c.fetch_add(1, std::memory_order_relaxed) < 8 && g_logFn) {
            g_logFn("ondemand: [0x009D7290] idx=%u -> %.3f", idx, r);
        }
    }
    return r;
}

static uintptr_t __fastcall OdBB50Hook(uintptr_t outPtr, uintptr_t inPtr) {
    using Fn = uintptr_t(__fastcall*)(uintptr_t, uintptr_t);
    uintptr_t r = reinterpret_cast<Fn>(g_origOdBB50)(outPtr, inPtr);
    if (GetTickCount64() < g_odDiagUntilMs.load(std::memory_order_relaxed)) {
        static std::atomic<uint32_t> s_c{ 0 };
        if (s_c.fetch_add(1, std::memory_order_relaxed) < 12 && g_logFn) {
            g_logFn("ondemand: [0x04C0BB50] in=(0x%08X,0x%08X) -> out=0x%llX",
                    inPtr ? Rd(inPtr) : 0, inPtr ? Rd(inPtr + 8) : 0, outPtr ? (unsigned long long)Rq(outPtr) : 0ULL);
        }
    }
    return r;
}

static void __fastcall OdGetHashHook(uint32_t* outHash, uint32_t stHash) {
    using Fn = void(__fastcall*)(uint32_t*, uint32_t);
    reinterpret_cast<Fn>(g_origOdGetHash)(outHash, stHash);
    uint32_t origH = outHash ? *outHash : 0;
    bool odOwned = g_odActive.load(std::memory_order_acquire) || g_odCommandOwned.load(std::memory_order_acquire);
    if (outHash && odOwned &&
        (stHash == off::HASH_ON_DEMAND || FindOdShowAlbum(stHash, nullptr))) {
        // Test: keep origH (donor stream hash 0x13EE0A98) so YSC script recognizes active playback
        // and calls OdDuration/OdElapsed/OdRemaining every frame.
        (void)origH;
    }
    if (origH != 0) {
        uintptr_t img = g_image.load(std::memory_order_relaxed);
        if (odOwned) {
            static std::atomic<uint32_t> g_btCustom{ 0 };
            LogOdBtOnce("GETHASH_CUSTOM", g_btCustom, img);
        } else {
            static std::atomic<uint32_t> g_btBuiltin{ 0 };
            LogOdBtOnce("GETHASH_BUILTIN", g_btBuiltin, img);
        }
    }
    static std::atomic<uint32_t> s_logs{ 0 };
    static std::atomic<uint64_t> s_lastTriplet{ 0 };
    uint32_t h = outHash ? *outHash : 0;
    uint64_t trip = (static_cast<uint64_t>(origH) << 32) ^ (static_cast<uint64_t>(h) << 1) ^ (odOwned ? 1ULL : 0ULL) ^ (static_cast<uint64_t>(stHash) * 1315423911ULL);
    if (trip != s_lastTriplet.load(std::memory_order_relaxed) &&
        s_logs.fetch_add(1, std::memory_order_relaxed) < 128 && g_logFn) {
        s_lastTriplet.store(trip, std::memory_order_relaxed);
        uintptr_t img = g_image.load(std::memory_order_relaxed);
        uint32_t ret = img ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(_ReturnAddress()) - img) : 0;
        uint32_t gE6C = img ? Rd(img + 0x076D0E6CULL) : 0;
        g_logFn("ondemand: [0x04C08F20] st=0x%08X orig=0x%08X -> *out=0x%08X ret=0x%08X gE6C=0x%08X (odAct=%d own=%d curShow=0x%08X)",
                stHash, origH, h, ret, gE6C, g_odActive.load(std::memory_order_relaxed) ? 1 : 0,
                g_odCommandOwned.load(std::memory_order_relaxed) ? 1 : 0,
                g_odActiveShowHash.load(std::memory_order_relaxed));
    }
}

static float __fastcall OdElapsedHook(uint32_t stHash) {
    using Fn = float(__fastcall*)(uint32_t);
    float r = reinterpret_cast<Fn>(g_origOdElapsed)(stHash);
    bool odOwned = g_odActive.load(std::memory_order_acquire) || g_odCommandOwned.load(std::memory_order_acquire);
    if (odOwned && (stHash == off::HASH_ON_DEMAND || FindOdShowAlbum(stHash, nullptr))) {
        return static_cast<float>(g_odPosMs.load(std::memory_order_relaxed)) / 1000.0f;
    }
    return r;
}

static float __fastcall OdDurationHook(uint32_t stHash) {
    using Fn = float(__fastcall*)(uint32_t);
    float r = reinterpret_cast<Fn>(g_origOdDuration)(stHash);
    bool odOwned = g_odActive.load(std::memory_order_acquire) || g_odCommandOwned.load(std::memory_order_acquire);
    if (odOwned && (stHash == off::HASH_ON_DEMAND || FindOdShowAlbum(stHash, nullptr))) {
        uint32_t dms = g_odDurMs.load(std::memory_order_relaxed);
        if (dms > 0) return static_cast<float>(dms) / 1000.0f;
    }
    return r;
}

static float __fastcall OdRemainingHook(uint32_t stHash) {
    using Fn = float(__fastcall*)(uint32_t);
    float r = reinterpret_cast<Fn>(g_origOdRemaining)(stHash);
    bool odOwned = g_odActive.load(std::memory_order_acquire) || g_odCommandOwned.load(std::memory_order_acquire);
    if (odOwned && (stHash == off::HASH_ON_DEMAND || FindOdShowAlbum(stHash, nullptr))) {
        uint32_t dms = g_odDurMs.load(std::memory_order_relaxed);
        uint32_t pms = g_odPosMs.load(std::memory_order_relaxed);
        return (dms > pms) ? (static_cast<float>(dms - pms) / 1000.0f) : 0.0f;
    }
    return r;
}

static uint8_t __fastcall OdSeekAbsHook(uint32_t stHash, float targetSec) {
    using Fn = uint8_t(__fastcall*)(uint32_t, float);
    uint8_t r = reinterpret_cast<Fn>(g_origOdSeekAbs)(stHash, targetSec);
    if (g_logFn) g_logFn("ondemand: [0x04C02A60 SEEK_ABS] st=0x%08X sec=%.3f origRes=%u", stHash, targetSec, r);
    bool odOwned = g_odActive.load(std::memory_order_acquire) || g_odCommandOwned.load(std::memory_order_acquire);
    if (odOwned && (stHash == off::HASH_ON_DEMAND || FindOdShowAlbum(stHash, nullptr))) {
        int64_t ms = (targetSec >= 0.0f) ? static_cast<int64_t>(targetSec * 1000.0f) : 0;
        g_odSeekAbsMs.store(ms, std::memory_order_release);
        return 1;
    }
    return r;
}

static uint8_t __fastcall OdSeekRelHook(uint32_t stHash, float deltaSec) {
    using Fn = uint8_t(__fastcall*)(uint32_t, float);
    uint8_t r = reinterpret_cast<Fn>(g_origOdSeekRel)(stHash, deltaSec);
    if (g_logFn) g_logFn("ondemand: [0x04C029F0 SEEK_REL] st=0x%08X delta=%.3f origRes=%u", stHash, deltaSec, r);
    bool odOwned = g_odActive.load(std::memory_order_acquire) || g_odCommandOwned.load(std::memory_order_acquire);
    if (odOwned && (stHash == off::HASH_ON_DEMAND || FindOdShowAlbum(stHash, nullptr))) {
        int64_t dms = static_cast<int64_t>(deltaSec * 1000.0f);
        g_odSeekDeltaMs.fetch_add(dms, std::memory_order_acq_rel);
        return 1;
    }
    return r;
}

static uint8_t __fastcall OdSeekStrHook(uintptr_t st, double targetSec) {
    using Fn = uint8_t(__fastcall*)(uintptr_t, double);
    uint8_t r = reinterpret_cast<Fn>(g_origOdSeekStr)(st, targetSec);
    if (st && st == g_odStation.load(std::memory_order_relaxed)) {
        if (g_logFn) g_logFn("ondemand: [0x02460B30 SEEK_STR] ST141_OD target=%.3f origRes=%u", targetSec, r);
    }
    return r;
}

static void __fastcall OdStreamSnapHook(uintptr_t st, uintptr_t outSnap) {
    using Fn = void(__fastcall*)(uintptr_t, uintptr_t);
    reinterpret_cast<Fn>(g_origOdStreamSnap)(st, outSnap);
    if (st && st == g_odStation.load(std::memory_order_relaxed) && outSnap) {
        uint32_t h8 = Rd(outSnap + 0x08);
        uint32_t hC = Rd(outSnap + 0x0C);
        float prog = 0.0f;
        uint32_t pBits = Rd(outSnap + 0x10);
        memcpy(&prog, &pBits, 4);
        bool odOwned = g_odActive.load(std::memory_order_acquire) || g_odCommandOwned.load(std::memory_order_acquire);
        if (odOwned && h8 != 0) {
            uint32_t epH = g_odActiveEpHash.load(std::memory_order_acquire);
            uint32_t shH = g_odActiveShowHash.load(std::memory_order_acquire);
            uint32_t dms = g_odDurMs.load(std::memory_order_relaxed);
            uint32_t pms = g_odPosMs.load(std::memory_order_relaxed);
            if (epH) Wd(outSnap + 0x08, epH);
            if (shH) Wd(outSnap + 0x0C, shH);
            if (dms > 0) {
                float p = static_cast<float>(pms) / static_cast<float>(dms);
                if (p > 1.0f) p = 1.0f;
                uint32_t pb = 0; memcpy(&pb, &p, 4);
                Wd(outSnap + 0x10, pb);
            }
        }
        static std::atomic<uint32_t> s_logs{ 0 };
        static std::atomic<uint64_t> s_lastPair{ 0 };
        uint64_t pair = ((static_cast<uint64_t>(h8) << 32) | hC) ^ (odOwned ? 1ULL : 0ULL);
        if (pair != s_lastPair.load(std::memory_order_relaxed) && s_logs.fetch_add(1, std::memory_order_relaxed) < 32 && g_logFn) {
            s_lastPair.store(pair, std::memory_order_relaxed);
            g_logFn("ondemand: [0x02460180 SNAP] orig+08=0x%08X +0C=0x%08X +10=%.3f -> out+08=0x%08X +0C=0x%08X (own=%d)",
                    h8, hC, prog, Rd(outSnap + 0x08), Rd(outSnap + 0x0C), odOwned ? 1 : 0);
        }
    }
}

static uintptr_t __fastcall OdPrepHook(uint32_t showHash, uint32_t epHash, uint32_t a3, uint32_t a4) {
    int foundA = -1, foundT = -1;
    if (epHash) FindOdEpAction(epHash, &foundA, &foundT);
    bool isActiveSel = (a4 & 1u) != 0;
    if (foundA >= 0) {
        g_odDiagUntilMs.store(GetTickCount64() + 12000ULL, std::memory_order_relaxed);
        if (isActiveSel) {
            uint32_t lc = g_odPrepLogCnt.fetch_add(1, std::memory_order_relaxed);
            if (lc < 24 && g_logFn) {
                g_logFn("ondemand: OdPrepHook ACTIVE show=0x%08X ep=0x%08X (a=%d t=%d) a3=%u a4=0x%X",
                        showHash, epHash, foundA, foundT, a3, a4);
            }
            g_odCommandOwned.store(true, std::memory_order_release);
            g_candBuiltinShow.store(false, std::memory_order_release);
            g_candOdAlbum.store(foundA, std::memory_order_relaxed);
            g_candOdTrack.store(foundT, std::memory_order_relaxed);
            if (g_onOdEpisodeCmd) g_onOdEpisodeCmd(foundA, foundT, true);
        }
    } else if (isActiveSel && epHash) {
        int shA = -1;
        if (!FindOdShowAlbum(showHash, &shA)) {
            g_odCommandOwned.store(false, std::memory_order_release);
            g_candBuiltinShow.store(true, std::memory_order_release);
        }
    }
    uint32_t passEp = (foundA >= 0) ? 0xEDBD5CF7u : epHash;
    using Fn = uintptr_t(__fastcall*)(uint32_t, uint32_t, uint32_t, uint32_t);
    return reinterpret_cast<Fn>(g_origOdPrep)(showHash, passEp, a3, a4);
}

static uintptr_t __fastcall OdStopHook(uintptr_t st, uint32_t* pEpHash, uintptr_t a3, uintptr_t a4) {
    uint32_t epHash = pEpHash ? *pEpHash : 0;
    uintptr_t img = g_image.load(std::memory_order_relaxed);
    if (img && !g_odShowsInjected.load(std::memory_order_acquire) && g_customOdShowCount.load(std::memory_order_acquire) > 0) {
        TryInjectCustomShowsFromUiThread(img, epHash, "od_stop", 6, true);
    }
    int foundA = -1, foundT = -1;
    if (epHash) {
        g_lastOdStopEp.store(epHash, std::memory_order_relaxed);
        size_t n = g_odEpActionCount.load(std::memory_order_acquire);
        for (size_t i = 0; i < n; i++) {
            if (g_odEpActions[i].epHash == epHash) {
                foundA = g_odEpActions[i].albumIdx;
                foundT = g_odEpActions[i].trackIdx;
                break;
            }
        }
    }
    uint32_t donorEp = 0xEDBD5CF7u;
    uint32_t* passPtr = (foundA >= 0) ? &donorEp : pEpHash;
    if (foundA < 0 && epHash) {
        g_odCommandOwned.store(false, std::memory_order_release);
    }
    using Fn = uintptr_t(__fastcall*)(uintptr_t, uint32_t*, uintptr_t, uintptr_t);
    uintptr_t res = reinterpret_cast<Fn>(g_origOdStop)(st, passPtr, a3, a4);
    if (epHash && g_onOdEpisodeCmd) g_onOdEpisodeCmd(foundA, foundT, false);
    return res;
}

static uintptr_t __fastcall OdMarkHook(uintptr_t rObj, uint32_t hash, uintptr_t a3, uintptr_t a4) {
    uintptr_t img = g_image.load(std::memory_order_relaxed);
    if (img && !g_odShowsInjected.load(std::memory_order_acquire) && g_customOdShowCount.load(std::memory_order_acquire) > 0) {
        TryInjectCustomShowsFromUiThread(img, hash, "od_mark", 7, true);
    }
    int foundA = -1, foundT = -1;
    if (hash) {
        g_lastOdMarkEp.store(hash, std::memory_order_relaxed);
        size_t n = g_odEpActionCount.load(std::memory_order_acquire);
        for (size_t i = 0; i < n; i++) {
            if (g_odEpActions[i].epHash == hash) {
                foundA = g_odEpActions[i].albumIdx;
                foundT = g_odEpActions[i].trackIdx;
                break;
            }
        }
    }
    uint32_t passHash = (foundA >= 0) ? 0xEDBD5CF7u : hash;
    if (foundA >= 0) {
        g_odCommandOwned.store(true, std::memory_order_release);
        g_candBuiltinShow.store(false, std::memory_order_release);
        g_candOdAlbum.store(foundA, std::memory_order_relaxed);
        g_candOdTrack.store(foundT, std::memory_order_relaxed);
    }
    using Fn = uintptr_t(__fastcall*)(uintptr_t, uint32_t, uintptr_t, uintptr_t);
    uintptr_t res = reinterpret_cast<Fn>(g_origOdMark)(rObj, passHash, a3, a4);
    if (foundA >= 0 && g_onOdEpisodeCmd) g_onOdEpisodeCmd(foundA, foundT, true);
    return res;
}

static uintptr_t __fastcall OdStreamHook(uintptr_t st, double startOff, uint8_t flag, uintptr_t obj) {
    if (!g_odShowsInjected.load(std::memory_order_relaxed) &&
        g_customOdShowCount.load(std::memory_order_acquire) > 0 &&
        HasValidGcTls()) {
        uintptr_t img = g_image.load(std::memory_order_relaxed);
        if (img) TryInjectCustomShowsFromUiThread(img, st, "od_stream", 11, true);
    }
    using Fn = uintptr_t(__fastcall*)(uintptr_t, double, uint8_t, uintptr_t);
    uintptr_t res = reinterpret_cast<Fn>(g_origOdStream)(st, startOff, flag, obj);
    if (st && st == g_odStation.load(std::memory_order_relaxed)) {
        g_odStreamCount.fetch_add(1, std::memory_order_relaxed);
    }
    return res;
}

static thread_local int t_inCarSync = 0;

static void LogCarDiag(const char* fn, uintptr_t car38_08, int a, int b, int c) {
    uint32_t k = g_carDiagLogs.fetch_add(1, std::memory_order_relaxed);
    if (k < 24 && g_logFn && car38_08 && IsAddrReadable(car38_08 + 0x22C, 4)) {
        g_logFn("ondemand: [car_%s] obj=0x%llX a=%d b=%d c=%d (cnt138=%u sel130=%d st128=%u end12C=%u slots114=%u max228=%u)",
                fn, (unsigned long long)car38_08, a, b, c,
                Rd(car38_08 + 0x138), static_cast<int>(Rd(car38_08 + 0x130)),
                Rd(car38_08 + 0x128), Rd(car38_08 + 0x12C),
                Rd(car38_08 + 0x114), Rd(car38_08 + 0x228));
    }
}

static bool CheckInjectedListReadable(uintptr_t listObj, uintptr_t expectedMt, uint32_t exp, bool checkSlots, bool& outNeed) {
    __try {
        if (!listObj || !IsAddrReadable(listObj, 0x20)) return false;
        uintptr_t mt = *reinterpret_cast<const uintptr_t*>(listObj);
        // Reject freed/poisoned GC slots (e.g. 0x52D5C2C452D5C2C4) or mismatched types
        if (mt < 0x10000ULL || mt >= 0x00007FFFFFFFFFFFULL) return false;
        if (expectedMt && mt != expectedMt) return false;
        uint32_t cnt = *reinterpret_cast<const uint32_t*>(listObj + 0x10);
        if (cnt >= 5 && cnt < exp) { outNeed = true; return true; }
        if (checkSlots && cnt >= exp) {
            uintptr_t arr = *reinterpret_cast<const uintptr_t*>(listObj + 0x08);
            if (!arr || !IsAddrReadable(arr + 0x28, static_cast<size_t>(exp) * 8)) return false;
            uint32_t arrLen = *reinterpret_cast<const uint32_t*>(arr + 0x08);
            if (arrLen < exp) { outNeed = true; return true; }
            for (uint32_t k = 5; k < exp; k++) {
                if (!*reinterpret_cast<const uintptr_t*>(arr + 0x28 + k * 8)) { outNeed = true; return true; }
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void MaybeSyncCarOnUiEvent(uintptr_t car38_08, const char* tag, uint32_t bit) {
    if (t_inCarSync || !car38_08 || !IsAddrReadable(car38_08 + 0x22C, 4)) return;
    size_t nShows = g_customOdShowCount.load(std::memory_order_acquire);
    if (nShows == 0) return;
    uintptr_t img = g_image.load(std::memory_order_relaxed);
    if (!img) return;
    uint32_t baseCnt = g_injectedBaseCnt.load(std::memory_order_acquire);
    if (baseCnt < 5u || baseCnt > 10u) baseCnt = 5u;
    uint32_t exp = g_injectedExpectedCnt.load(std::memory_order_acquire);
    if (exp < 5u + static_cast<uint32_t>(nShows)) exp = baseCnt + static_cast<uint32_t>(nShows);
    uint32_t maxCeiling = 10u + static_cast<uint32_t>(nShows);
    uint32_t curNat = Rd(car38_08 + 0x138);
    // Never touch Carousel while it is displaying another tab (e.g. Radio Stations=23 or Wait/Empty!=5..10)
    if (curNat > maxCeiling || curNat < 5) return;
    uintptr_t known = g_injectedCar38_08.load(std::memory_order_acquire);
    if (known && car38_08 == known) {
        uintptr_t lt = g_injectedListTile.load(std::memory_order_acquire);
        uintptr_t li = g_injectedListIcon.load(std::memory_order_acquire);
        uintptr_t ct = g_injectedCarTab.load(std::memory_order_acquire);
        uintptr_t mtLt = g_injectedMtListTile.load(std::memory_order_acquire);
        bool needReinject = (curNat < exp);
        if (!needReinject) CheckInjectedListReadable(lt, mtLt, exp, false, needReinject);
        if (!needReinject) CheckInjectedListReadable(li, 0, exp, true, needReinject);
        if (!needReinject) CheckInjectedListReadable(ct, 0, exp, false, needReinject);
        if (needReinject) {
            // Re-arm immediately even if this UI thread lacks GC TLS so the next GC hook syncs without waiting 100ms
            g_odShowsInjected.store(false, std::memory_order_release);
            if (HasValidGcTls()) {
                TryInjectCustomShowsFromUiThread(img, car38_08, tag, bit, true);
            }
        }
    } else if (!g_odShowsInjected.load(std::memory_order_acquire) && curNat == 5 && HasValidGcTls()) {
        TryInjectCustomShowsFromUiThread(img, car38_08, tag, bit, true);
    }
}

static void __fastcall CarResetHook(uintptr_t vt2, uint8_t flag) {
    uintptr_t car38_08 = vt2 ? (vt2 - 0x18) : 0;
    LogCarDiag("reset", car38_08, flag, 0, 0);
    using Fn = void(__fastcall*)(uintptr_t, uint8_t);
    reinterpret_cast<Fn>(g_origCarReset)(vt2, flag);
    MaybeSyncCarOnUiEvent(car38_08, "car_reset", 13);
}

static void __fastcall CarInsertHook(uintptr_t vt2, int idx, int cnt) {
    uintptr_t car38_08 = vt2 ? (vt2 - 0x18) : 0;
    LogCarDiag("insert", car38_08, idx, cnt, 0);
    using Fn = void(__fastcall*)(uintptr_t, int, int);
    reinterpret_cast<Fn>(g_origCarInsert)(vt2, idx, cnt);
    MaybeSyncCarOnUiEvent(car38_08, "car_insert", 14);
}

static void __fastcall CarRemoveHook(uintptr_t vt2, int idx, int cnt) {
    uintptr_t car38_08 = vt2 ? (vt2 - 0x18) : 0;
    LogCarDiag("remove", car38_08, idx, cnt, 0);
    using Fn = void(__fastcall*)(uintptr_t, int, int);
    reinterpret_cast<Fn>(g_origCarRemove)(vt2, idx, cnt);
}

static void __fastcall CarNotifyHook(uintptr_t vt1, int start, int cnt, uint8_t flag, int reason) {
    uintptr_t car38_08 = vt1 ? (vt1 - 0x10) : 0;
    LogCarDiag("notify", car38_08, start, cnt, reason);
    bool preStEndZero = (car38_08 && IsAddrReadable(car38_08 + 0x13C, 4) &&
                         Rd(car38_08 + 0x128) == 0 && Rd(car38_08 + 0x12C) == 0);
    if (((start == 0 && (cnt == 5 || cnt == 6 || cnt == 30)) || cnt == 21 || cnt == 17) &&
        car38_08 && IsAddrReadable(car38_08 + 0x13C, 4)) {
        MaybeSyncCarOnUiEvent(car38_08, "car_notify", 15);
        size_t nShows = g_customOdShowCount.load(std::memory_order_acquire);
        uint32_t exp = g_injectedExpectedCnt.load(std::memory_order_acquire);
        if (exp == 0) exp = 5u + static_cast<uint32_t>(nShows);
        uint32_t postCnt = Rd(car38_08 + 0x138);
        if (preStEndZero && nShows > 0 && postCnt == exp && Rd(car38_08 + 0x12C) == exp) {
            // TryInjectCustomShowsSeh inside MaybeSyncCarOnUiEvent already notified [0, exp)
            return;
        }
        if ((cnt == 5 || cnt == 6) && nShows > 0 && postCnt == exp) {
            cnt = static_cast<int>(exp);
        }
    }
    using Fn = void(__fastcall*)(uintptr_t, int, int, uint8_t, int);
    reinterpret_cast<Fn>(g_origCarNotify)(vt1, start, cnt, flag, reason);
}

static void __fastcall CarCommitHook(uintptr_t vt1) {
    uintptr_t car38_08 = vt1 ? (vt1 - 0x10) : 0;
    LogCarDiag("commit", car38_08, 0, 0, 0);
    using Fn = void(__fastcall*)(uintptr_t);
    reinterpret_cast<Fn>(g_origCarCommit)(vt1);
    MaybeSyncCarOnUiEvent(car38_08, "car_commit", 16);
}

static void __fastcall CarSetCntHook(uintptr_t vt1, int cnt) {
    uintptr_t car38_08 = vt1 ? (vt1 - 0x10) : 0;
    using Fn = void(__fastcall*)(uintptr_t, int);
    reinterpret_cast<Fn>(g_origCarSetCnt)(vt1, cnt);
    if (cnt >= 5 && cnt <= 10) {
        MaybeSyncCarOnUiEvent(car38_08, "car_setcnt", 17);
    }
}

inline void InitLarpTlsSlotIndex(uintptr_t img) {
    uint32_t idx = 0;
    __try {
        uintptr_t site = img + 0x0536924Cu;
        if (Rb(site) == 0xE8) {
            int32_t rel = 0;
            memcpy(&rel, reinterpret_cast<const void*>(site + 1), 4);
            uintptr_t stub = site + 5 + static_cast<int64_t>(rel);
            // 65 4C 8B 0C 25 58 00 00 00 4D 8D 89 <disp32>
            if (Rb(stub + 9) == 0x4D && Rb(stub + 10) == 0x8D && Rb(stub + 11) == 0x89) {
                uint32_t disp = Rd(stub + 12);
                if (disp <= 0x400 && (disp % 8) == 0) idx = disp / 8;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    g_larpTlsSlotIdx.store(idx, std::memory_order_release);
    if (g_logFn) g_logFn("ondemand: detected larp TLS slot=%u (offset=+0x%X)", idx, idx * 8);
}

inline bool InstallOnDemandHooks(uintptr_t img, uintptr_t& cursor) {
    InitLarpTlsSlotIndex(img);
    // 0x024618B0 starts with: 41 56 (push r14) 56 (push rsi) 57 (push rdi) 53 (push rbx) [5 bytes!]
    static const uint8_t proPlay[5]      = { 0x41, 0x56, 0x56, 0x57, 0x53 };
    static const uint8_t proStop[6]      = { 0x41, 0x57, 0x41, 0x56, 0x56, 0x57 };
    static const uint8_t proMark[7]      = { 0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53 };
    static const uint8_t proStream[7]    = { 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x70 };
    static const uint8_t proCarReset[7]  = { 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30 };
    static const uint8_t proCarInsert[7] = { 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30 };
    static const uint8_t proCarRemove[8] = { 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28 };
    static const uint8_t proCarNotify[6]  = { 0x41, 0x56, 0x56, 0x57, 0x55, 0x53 };
    static const uint8_t proCarCommit[7]  = { 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x40 };
    static const uint8_t proCarSetCnt[5]  = { 0x56, 0x48, 0x83, 0xEC, 0x30 };
    static const uint8_t proOdChk[7]      = { 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x40 };
    static const uint8_t proOdEpChk2[6]   = { 0x56, 0x57, 0x48, 0x83, 0xEC, 0x28 };
    static const uint8_t proOdPrep[6]     = { 0x41, 0x56, 0x56, 0x57, 0x55, 0x53 };
    static const uint8_t proGetSt[5]      = { 0x56, 0x48, 0x83, 0xEC, 0x20 };
    bool ok1 = InstallDetour(cursor, img + off::FN_OD_PLAY, proPlay, 5, reinterpret_cast<uintptr_t>(&OdPlayHook), g_origOdPlay, "od_play", g_logFn);
    bool ok2 = InstallDetour(cursor, img + off::FN_OD_STOP, proStop, 6, reinterpret_cast<uintptr_t>(&OdStopHook), g_origOdStop, "od_stop", g_logFn);
    bool ok3 = InstallDetour(cursor, img + off::FN_OD_MARK, proMark, 7, reinterpret_cast<uintptr_t>(&OdMarkHook), g_origOdMark, "od_mark", g_logFn);
    bool ok4 = InstallDetour(cursor, img + off::FN_OD_STREAM, proStream, 7, reinterpret_cast<uintptr_t>(&OdStreamHook), g_origOdStream, "od_stream", g_logFn);
    bool ok5 = InstallDetour(cursor, img + off::FN_OD_CHK, proOdChk, 7, reinterpret_cast<uintptr_t>(&OdChkHook), g_origOdChk, "od_chk", g_logFn);
    bool ok6 = InstallDetour(cursor, img + off::FN_OD_EP_CHK2, proOdEpChk2, 6, reinterpret_cast<uintptr_t>(&OdEpChk2Hook), g_origOdEpChk2, "od_epchk2", g_logFn);
    bool ok7 = InstallDetour(cursor, img + off::FN_OD_PREP, proOdPrep, 6, reinterpret_cast<uintptr_t>(&OdPrepHook), g_origOdPrep, "od_prep", g_logFn);
    bool ok8 = InstallDetour(cursor, img + off::FN_GET_STATION, proGetSt, 5, reinterpret_cast<uintptr_t>(&GetStationByHashHook), g_origGetStation, "get_station", g_logFn);
    static const uint8_t proGetHash[6]   = { 0x56, 0x57, 0x48, 0x83, 0xEC, 0x28 };
    static const uint8_t proFlt[10]      = { 0x48, 0x83, 0xEC, 0x38, 0xC5, 0xF8, 0x29, 0x74, 0x24, 0x20 };
    static const uint8_t proSeekStr[6]   = { 0x56, 0x57, 0x48, 0x83, 0xEC, 0x38 };
    static const uint8_t proSnap[6]      = { 0x41, 0x57, 0x41, 0x56, 0x41, 0x54 };
    bool okU1 = InstallDetour(cursor, img + off::FN_OD_GET_HASH,    proGetHash, 6,  reinterpret_cast<uintptr_t>(&OdGetHashHook),    g_origOdGetHash,    "od_gethash", g_logFn);
    bool okU2 = InstallDetour(cursor, img + off::FN_OD_ELAPSED,     proFlt,     10, reinterpret_cast<uintptr_t>(&OdElapsedHook),    g_origOdElapsed,    "od_elapsed", g_logFn);
    bool okU3 = InstallDetour(cursor, img + off::FN_OD_DURATION,    proFlt,     10, reinterpret_cast<uintptr_t>(&OdDurationHook),   g_origOdDuration,   "od_dur",     g_logFn);
    bool okU4 = InstallDetour(cursor, img + off::FN_OD_REMAINING,   proFlt,     10, reinterpret_cast<uintptr_t>(&OdRemainingHook),  g_origOdRemaining,  "od_rem",     g_logFn);
    bool okU5 = InstallDetour(cursor, img + off::FN_OD_SEEK_ABS,    proFlt,     10, reinterpret_cast<uintptr_t>(&OdSeekAbsHook),    g_origOdSeekAbs,    "od_seekabs", g_logFn);
    bool okU6 = InstallDetour(cursor, img + off::FN_OD_SEEK_REL,    proFlt,     10, reinterpret_cast<uintptr_t>(&OdSeekRelHook),    g_origOdSeekRel,    "od_seekrel", g_logFn);
    bool okU7 = InstallDetour(cursor, img + off::FN_OD_SEEK_STR,    proSeekStr, 6,  reinterpret_cast<uintptr_t>(&OdSeekStrHook),    g_origOdSeekStr,    "od_seekstr", g_logFn);
    bool okU8 = InstallDetour(cursor, img + off::FN_OD_STREAM_SNAP, proSnap,    6,  reinterpret_cast<uintptr_t>(&OdStreamSnapHook), g_origOdStreamSnap, "od_snap",    g_logFn);
    bool okC1 = InstallDetour(cursor, img + off::FN_CAR_RESET,  proCarReset,  7, reinterpret_cast<uintptr_t>(&CarResetHook),  g_origCarReset,  "car_reset",  g_logFn);
    bool okC2 = InstallDetour(cursor, img + off::FN_CAR_INSERT, proCarInsert, 7, reinterpret_cast<uintptr_t>(&CarInsertHook), g_origCarInsert, "car_insert", g_logFn);
    bool okC3 = InstallDetour(cursor, img + off::FN_CAR_REMOVE, proCarRemove, 8, reinterpret_cast<uintptr_t>(&CarRemoveHook), g_origCarRemove, "car_remove", g_logFn);
    bool okC4 = InstallDetour(cursor, img + off::FN_CAR_NOTIFY, proCarNotify, 6, reinterpret_cast<uintptr_t>(&CarNotifyHook), g_origCarNotify, "car_notify", g_logFn);
    bool okC5 = InstallDetour(cursor, img + off::FN_CAR_COMMIT, proCarCommit, 7, reinterpret_cast<uintptr_t>(&CarCommitHook), g_origCarCommit, "car_commit", g_logFn);
    bool okC6 = InstallDetour(cursor, img + off::FN_CAR_SETCNT, proCarSetCnt, 5, reinterpret_cast<uintptr_t>(&CarSetCntHook), g_origCarSetCnt, "car_setcnt", g_logFn);
    if (g_logFn) g_logFn("ondemand: hooks installed (play=%d stop=%d mark=%d stream=%d chk=%d/%d prep=%d getst=%d ui=%d/%d/%d/%d/%d/%d/%d/%d car=%d/%d/%d/%d/%d/%d)",
                         ok1 ? 1 : 0, ok2 ? 1 : 0, ok3 ? 1 : 0, ok4 ? 1 : 0,
                         ok5 ? 1 : 0, ok6 ? 1 : 0, ok7 ? 1 : 0, ok8 ? 1 : 0,
                         okU1 ? 1 : 0, okU2 ? 1 : 0, okU3 ? 1 : 0, okU4 ? 1 : 0,
                         okU5 ? 1 : 0, okU6 ? 1 : 0, okU7 ? 1 : 0, okU8 ? 1 : 0,
                         okC1 ? 1 : 0, okC2 ? 1 : 0, okC3 ? 1 : 0, okC4 ? 1 : 0, okC5 ? 1 : 0, okC6 ? 1 : 0);
    return ok1;
}

inline bool InitOnDemandStation(uintptr_t img, uintptr_t r) {
    uint32_t idx = 0;
    uintptr_t od = FindStationByHash(r, off::HASH_ON_DEMAND, &idx);
    if (!od) {
        if (g_logFn) g_logFn("ondemand: ST141_OD (0x%08X) not found", off::HASH_ON_DEMAND);
        return false;
    }
    g_odStation.store(od, std::memory_order_release);
    if (g_logFn) g_logFn("ondemand: ST141_OD found at list[%u] (0x%llX, snd=0x%X)",
                         idx, (unsigned long long)od, Rw(od + off::ST_SOUND_ID));
    return true;
}

// --- On-Demand (درخواستی) Show & Episode DataModel Finder + Safe Injector ---
struct OdAlbumBinding {
    uint32_t showHash = 0;
    uint32_t nameKey = 0;
    uint64_t iconKey = 0;
    std::vector<uint32_t> epTitleKeys;
    std::vector<uint32_t> epHashes;
};

static std::atomic<uintptr_t> g_odShowsBase{ 0 };
static std::atomic<int>       g_odSelectedAlbum{ -1 };
static std::atomic<int>       g_odSelectedTrack{ -1 };
static std::vector<OdAlbumBinding> g_odBindings;

inline uintptr_t FindOnDemandShowsInHeap() {
    uintptr_t cached = g_odShowsBase.load(std::memory_order_acquire);
    if (cached) return cached;

    // Signature of the 5 contiguous 0x30-byte Show structs in GameUI DataModel:
    // SHOW[0]+0x08 == 0x167D345F, +0x10 == 0xD24270890C94617A, SHOW[1]+0x08 == 0xE7C61CA5
    MEMORY_BASIC_INFORMATION mbi = {};
    uintptr_t addr = 0x200000000ULL;
    const uintptr_t endAddr = 0x400000000ULL;
    while (addr < endAddr && VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi))) {
        uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        size_t rsz = mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && mbi.Protect == PAGE_READWRITE && rsz <= 256 * 1024 * 1024) {
            __try {
                for (size_t off = 0; off + 0xF0 <= rsz; off += 8) {
                    uintptr_t p = base + off;
                    if (Rd(p + 0x08) == 0x167D345Fu &&
                        Rd(p + 0x0C) == 0x167D345Fu &&
                        Rq(p + 0x10) == 0xD24270890C94617AULL &&
                        Rq(p + 0x18) != 0) {
                        g_odShowsBase.store(p, std::memory_order_release);
                        if (g_logFn) g_logFn("ondemand: found 5-show UI table at 0x%llX", (unsigned long long)p);
                        return p;
                    }
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
        if (base + rsz <= base) break;
        addr = base + rsz;
    }
    return 0;
}

inline bool IsOnDemandTableAlive(uint32_t expectedShow0Hash = 0x167D345Fu) {
    uintptr_t p = g_odShowsBase.load(std::memory_order_acquire);
    if (!p) return false;
    __try {
        return Rd(p + 0x08) == expectedShow0Hash && Rq(p + 0x18) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline void ResetOnDemandShowsCache() {
    g_odShowsBase.store(0, std::memory_order_release);
}

struct OdSlotCand {
    size_t idx = 0;
    uintptr_t ptr = 0;
    uint32_t origHash = 0;
    uintptr_t epPtrs[32] = {};
    uint32_t epCount = 0;
};

inline bool TryCollectOdSlots(uintptr_t showsBase, OdSlotCand out[5], uint32_t* outN) {
    __try {
        uint32_t n = 0;
        for (size_t s = 0; s < 5; s++) {
            uintptr_t sp = showsBase + s * 0x30;
            uint32_t sh = Rd(sp + 0x08);
            uintptr_t eps = Rq(sp + 0x18);
            uint32_t cnt = Rd(sp + 0x20);
            if (!eps || cnt == 0 || cnt > 32) continue;
            OdSlotCand& sc = out[n++];
            sc.idx = s;
            sc.ptr = sp;
            sc.origHash = sh;
            sc.epCount = 0;
            for (uint32_t j = 0; j < cnt && sc.epCount < 32; j++) {
                uintptr_t ep = eps + 0x20 + j * 0x20;
                uint32_t eh = Rd(ep + 0x0C);
                uint32_t tk = Rd(ep + 0x10);
                uint32_t fl = Rd(ep + 0x14);
                if (fl == 1 && eh > 0x100 && tk > 0x100) {
                    sc.epPtrs[sc.epCount++] = ep;
                }
            }
        }
        *outN = n;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool TryPatchOdSlotInPlace(const OdSlotCand& sc, uint32_t nameKey, uint64_t iconKey, const uint32_t* epKeys, size_t nEpKeys, size_t* outMapped) {
    __try {
        Wd(sc.ptr + 0x0C, nameKey);
        if (iconKey) Wq(sc.ptr + 0x10, iconKey);
        size_t nMap = sc.epCount < nEpKeys ? sc.epCount : nEpKeys;
        for (size_t k = 0; k < nMap; k++) {
            Wd(sc.epPtrs[k] + 0x10, epKeys[k]);
        }
        *outMapped = nMap;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool InstallOnDemandAlbums(uintptr_t img, const std::vector<OdAlbumBinding>& bindings) {
    (void)img;
    if (bindings.empty()) return true;
    uintptr_t showsBase = FindOnDemandShowsInHeap();
    if (!showsBase) return false;

    OdSlotCand raw[5];
    uint32_t nRaw = 0;
    if (!TryCollectOdSlots(showsBase, raw, &nRaw) || nRaw == 0) return false;

    std::vector<OdSlotCand> cands(raw, raw + nRaw);
    std::sort(cands.begin(), cands.end(), [](const OdSlotCand& a, const OdSlotCand& b) {
        if (a.epCount != b.epCount) return a.epCount > b.epCount;
        return a.idx > b.idx;
    });

    size_t maxAssign = std::min(bindings.size(), cands.size());
    for (size_t i = 0; i < maxAssign; i++) {
        const auto& b = bindings[i];
        const auto& sc = cands[i];
        if (b.epTitleKeys.empty()) continue;
        size_t nMap = 0;
        if (TryPatchOdSlotInPlace(sc, b.nameKey, b.iconKey, b.epTitleKeys.data(), b.epTitleKeys.size(), &nMap)) {
            if (g_logFn) g_logFn("ondemand: mapped album[%zu] onto show[%zu] (origHash=0x%08X, mapped=%zu/%zu tracks, icon=0x%llX)",
                                 i, sc.idx, sc.origHash, nMap, b.epTitleKeys.size(), (unsigned long long)b.iconKey);
        } else {
            if (g_logFn) g_logFn("ondemand: exception mapping album[%zu] onto show[%zu]", i, sc.idx);
        }
    }
    return true;
}

inline void SetCustomOdShows(std::vector<OdCustomShowDesc> shows) {
    std::lock_guard<std::mutex> lk(g_customShowMtx);
    g_customOdShows = std::move(shows);
    g_customOdShowCount.store(g_customOdShows.size(), std::memory_order_release);
    g_odShow0Hint.store(0, std::memory_order_release);
    g_injectedListTile.store(0, std::memory_order_release);
    g_injectedCarTab.store(0, std::memory_order_release);
    g_injectedCar38_08.store(0, std::memory_order_release);
    g_injectedBaseCnt.store(5, std::memory_order_release);
    g_injectedExpectedCnt.store(0, std::memory_order_release);
    g_odListTileMissCount.store(0, std::memory_order_relaxed);
    g_odCarStructLogged.store(false, std::memory_order_relaxed);
    g_odReadyToInject.store(false, std::memory_order_release);
    g_odShowsInjected.store(false, std::memory_order_release);
}

static inline void GcStore(uintptr_t dstAddr, uintptr_t val, uintptr_t img) {
    Wq(dstAddr, val);
    uintptr_t nursery = Rq(img + off::G_GC_NURSERY);
    if (val >= nursery && val <= nursery + 0x1FFFFFULL) {
        uintptr_t heapBase = Rq(img + off::G_GC_HEAP_BASE);
        uintptr_t d = dstAddr - heapBase;
        if (d < 0x1000000ULL) {
            uint8_t* cardTable = reinterpret_cast<uint8_t*>(Rq(img + off::G_GC_CARD_TABLE));
            if (cardTable) cardTable[d >> 9] = 1;
        }
    }
}

static bool HasValidGcTls() {
    __try {
        uintptr_t* tlsArray = reinterpret_cast<uintptr_t*>(__readgsqword(0x58));
        if (!tlsArray) return false;
        uint32_t idx = g_larpTlsSlotIdx.load(std::memory_order_relaxed);
        uintptr_t slot = tlsArray[idx];
        if (slot < 0x10000 || slot > 0x7FFFFFFFFFFFULL) return false;
        return Rq(slot + 0x1470) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct OdCustomShowPod {
    uint32_t showHash;
    uint64_t iconKey;
    const uint32_t* epHashes;
    const float* epDursSec;
    uint32_t nEps;
};

static size_t CollectShow0InRange(uintptr_t startAddr, uintptr_t endAddr, uintptr_t* outArr, size_t cap, size_t cur) {
    MEMORY_BASIC_INFORMATION mbi = {};
    uintptr_t addr = startAddr;
    while (addr < endAddr && cur < cap && VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi))) {
        uintptr_t b = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        size_t rsz = mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && mbi.Protect == PAGE_READWRITE && rsz <= 256 * 1024 * 1024) {
            size_t scanOff = (b < startAddr) ? static_cast<size_t>(startAddr - b) : 0;
            size_t scanEnd = (b + rsz > endAddr) ? static_cast<size_t>(endAddr - b) : rsz;
            scanOff = (scanOff + 7) & ~static_cast<size_t>(7);
            for (size_t i = scanOff; i + 0x30 <= scanEnd && cur < cap; i += 8) {
                uintptr_t p = b + i;
                if (Rd(p + 0x08) == 0x167D345Fu &&
                    Rd(p + 0x0C) == 0x167D345Fu &&
                    Rq(p + 0x10) == 0xD24270890C94617AULL &&
                    Rq(p + 0x18) != 0) {
                    bool dup = false;
                    for (size_t k = 0; k < cur; k++) if (outArr[k] == p) { dup = true; break; }
                    if (!dup) outArr[cur++] = p;
                }
            }
        }
        if (b + rsz <= b) break;
        addr = b + rsz;
    }
    return cur;
}

static uintptr_t FindShow0InRange(uintptr_t startAddr, uintptr_t endAddr) {
    uintptr_t first = 0;
    CollectShow0InRange(startAddr, endAddr, &first, 1, 0);
    return first;
}

static bool TryInjectCustomShowsSeh(uintptr_t img, const OdCustomShowPod* shows, size_t nShows, const char* callerTag, uint64_t triggerKey) {
    using AllocObjFn = void(__fastcall*)(uintptr_t*, uintptr_t);
    using AllocArrFn = uintptr_t(__fastcall*)(uint32_t, uint32_t, uintptr_t);
    auto allocObj = reinterpret_cast<AllocObjFn>(g_origGcAllocObj ? g_origGcAllocObj : (img + off::FN_GC_ALLOC_OBJ));
    auto allocArr = reinterpret_cast<AllocArrFn>(g_origGcAllocArr ? g_origGcAllocArr : (img + off::FN_GC_ALLOC_ARR));

    __try {
        // 1. Find live SHOW[0] + Tile[0] directly from known listTile, or resolve across all SHOW0 candidates (ignoring evacuated GC copies)
        uintptr_t heapBase = Rq(img + off::G_GC_HEAP_BASE);
        uintptr_t nursery = Rq(img + off::G_GC_NURSERY);
        uintptr_t show0 = 0;
        uintptr_t tile0 = 0;
        uintptr_t hintListTile = g_injectedListTile.load(std::memory_order_acquire);
        uintptr_t hintMtLt = g_injectedMtListTile.load(std::memory_order_acquire);
        if (hintListTile && hintMtLt && Rq(hintListTile) == hintMtLt) {
            uint32_t hCnt = Rd(hintListTile + 0x10);
            uintptr_t hArr = Rq(hintListTile + 0x08);
            if (hArr && hCnt >= 5 && hCnt <= 64) {
                for (uint32_t k = 0; k < hCnt; k++) {
                    uintptr_t tk = Rq(hArr + 0x28 + k * 8);
                    uintptr_t sk = tk ? Rq(tk + 0x10) : 0;
                    if (sk && Rd(sk + 0x08) == 0x167D345Fu && Rq(sk + 0x10) == 0xD24270890C94617AULL && Rq(tk + 0x18) != 0) {
                        tile0 = tk;
                        show0 = sk;
                        break;
                    }
                }
            }
        }

        uintptr_t cands[16] = {};
        size_t nCands = 0;
        if (!show0) {
            uintptr_t h0 = g_odShow0Hint.load(std::memory_order_acquire);
            if (h0 && Rd(h0 + 0x08) == 0x167D345Fu && Rd(h0 + 0x0C) == 0x167D345Fu &&
                Rq(h0 + 0x10) == 0xD24270890C94617AULL && Rq(h0 + 0x18) != 0) {
                cands[nCands++] = h0;
            }
            if (heapBase) nCands = CollectShow0InRange(heapBase, heapBase + 0x08000000ULL, cands, 16, nCands);
            if (nursery) nCands = CollectShow0InRange(nursery, nursery + 0x400000ULL, cands, 16, nCands);
            if (nCands == 0) {
                uint32_t mc = g_odDiagMissCount.fetch_add(1, std::memory_order_relaxed);
                if ((mc < 5 || (mc % 50) == 0) && g_logFn) {
                    g_logFn("ondemand: show0 not found (trigger=%s key=0x%llX heap=0x%llX nursery=0x%llX attempt=%u)",
                            callerTag ? callerTag : "?", (unsigned long long)triggerKey,
                            (unsigned long long)heapBase, (unsigned long long)nursery, mc);
                }
                return false;
            }
            uintptr_t uiModCand = Rq(Rq(cands[0]) + 0x50);
            uintptr_t mtTileCand = uiModCand + 0x3255D0;
            uintptr_t baseScan = heapBase ? heapBase : ((cands[0] > 0x10000000ULL) ? (cands[0] - 0x10000000ULL) : 0x100000000ULL);
            uintptr_t endScan = baseScan + 0x20000000ULL;
            MEMORY_BASIC_INFORMATION mbi = {};
            uintptr_t addr = baseScan;
            while (addr < endScan && !tile0 && VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi))) {
                uintptr_t b = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
                size_t rsz = mbi.RegionSize;
                if (mbi.State == MEM_COMMIT && mbi.Protect == PAGE_READWRITE && rsz <= 256 * 1024 * 1024) {
                    for (size_t i = 0; i + 0x50 <= rsz; i += 8) {
                        uintptr_t p = b + i;
                        if (Rq(p) == mtTileCand && Rq(p + 0x18) != 0) {
                            uintptr_t s = Rq(p + 0x10);
                            for (size_t ci = 0; ci < nCands; ci++) {
                                if (s == cands[ci]) {
                                    show0 = s;
                                    tile0 = p;
                                    break;
                                }
                            }
                            if (tile0) break;
                        }
                    }
                }
                if (b + rsz <= b) break;
                addr = b + rsz;
            }
            if (!tile0 || !show0) {
                if (g_logFn) g_logFn("ondemand: tile0 not found across %zu show0 candidates (first=0x%llX)",
                                     nCands, (unsigned long long)cands[0]);
                return false;
            }
        }

        uintptr_t mtShow = Rq(show0);
        uintptr_t uiMod = Rq(mtShow + 0x50);
        uintptr_t eps0 = Rq(show0 + 0x18);
        uintptr_t mtListEp = Rq(eps0);
        uintptr_t epArr0 = Rq(eps0 + 0x08);
        uintptr_t mtArray = Rq(epArr0);
        uintptr_t ep0 = Rq(epArr0 + 0x28);
        uintptr_t mtEp = Rq(ep0);
        uintptr_t st0 = Rq(show0 + 0x28);
        uintptr_t mtDel = st0 ? Rq(st0) : (img + off::MT_DELEGATE_OFF);
        uintptr_t mtTile = uiMod + 0x3255D0;
        uintptr_t scanLo = (heapBase && show0 >= heapBase && show0 < heapBase + 0x20000000ULL)
            ? heapBase
            : ((show0 > 0x10000000ULL) ? (show0 - 0x10000000ULL) : 0x100000000ULL);
        uintptr_t endAddr = scanLo + 0x20000000ULL;
        MEMORY_BASIC_INFORMATION mbi = {};
        uintptr_t addr = scanLo;

        uintptr_t iconDesc0 = Rq(tile0 + 0x18);
        uintptr_t mtIconDesc = Rq(iconDesc0);
        uintptr_t coreMod = Rq(mtIconDesc + 0x50);
        uintptr_t mtListTile = coreMod + 0xC258F0;

        // 3. Find Tile[] array holding tile0 & List<Tile> owning it
        uintptr_t tileArr = 0, listTile = 0;
        addr = scanLo;
        while (addr < endAddr && !tileArr && VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi))) {
            uintptr_t b = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
            size_t rsz = mbi.RegionSize;
            if (mbi.State == MEM_COMMIT && mbi.Protect == PAGE_READWRITE && rsz <= 256 * 1024 * 1024) {
                for (size_t i = 0; i + 0x60 <= rsz; i += 8) {
                    uintptr_t p = b + i;
                    if (Rq(p) == mtArray) {
                        uint32_t alen = Rd(p + 0x08);
                        if (alen >= 5 && alen <= 64) {
                            for (uint32_t k = 0; k < 8 && k < alen; k++) {
                                if (p + 0x28 + k * 8 + 8 <= b + rsz && Rq(p + 0x28 + k * 8) == tile0) {
                                    tileArr = p;
                                    break;
                                }
                            }
                            if (tileArr) break;
                        }
                    }
                }
            }
            if (b + rsz <= b) break;
            addr = b + rsz;
        }
        if (tileArr) {
            addr = scanLo;
            while (addr < endAddr && !listTile && VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi))) {
                uintptr_t b = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
                size_t rsz = mbi.RegionSize;
                if (mbi.State == MEM_COMMIT && mbi.Protect == PAGE_READWRITE && rsz <= 256 * 1024 * 1024) {
                    for (size_t i = 0; i + 0x20 <= rsz; i += 8) {
                        uintptr_t p = b + i;
                        if (Rq(p) == mtListTile && Rq(p + 0x08) == tileArr) {
                            listTile = p;
                            break;
                        }
                    }
                }
                if (b + rsz <= b) break;
                addr = b + rsz;
            }
        }
        if (!listTile) {
            uint32_t lmc = g_odListTileMissCount.fetch_add(1, std::memory_order_relaxed);
            if ((lmc < 3 || (lmc % 100) == 0) && g_logFn) {
                g_logFn("ondemand: listTile not found (tile0=0x%llX tileArr=0x%llX miss=%u)",
                        (unsigned long long)tile0, (unsigned long long)tileArr, lmc);
            }
            return false;
        }
        g_odListTileMissCount.store(0, std::memory_order_relaxed);

        // Locate optional PodcastDB (from dbCtrl + 0x10)
        uintptr_t dbCtrl = Rq(tile0 + 0x40);
        uintptr_t podcastDb = (dbCtrl && IsAddrReadable(dbCtrl + 0x18, 8)) ? Rq(dbCtrl + 0x10) : 0;
        uintptr_t se0 = 0, mtShowEntry = 0, mtListRawEp = 0, mtRawEp = 0;
        if (podcastDb && IsAddrReadable(podcastDb + 0x18, 8)) {
            uintptr_t pArr = Rq(podcastDb + 0x08);
            if (pArr && IsAddrReadable(pArr + 0x30, 8)) {
                se0 = Rq(pArr + 0x28);
                if (se0 && IsAddrReadable(se0 + 0x20, 8)) {
                    mtShowEntry = Rq(se0);
                    uintptr_t rl0 = Rq(se0 + 0x10);
                    if (rl0 && IsAddrReadable(rl0 + 0x18, 8)) {
                        mtListRawEp = Rq(rl0);
                        uintptr_t ra0 = Rq(rl0 + 0x08);
                        if (ra0 && IsAddrReadable(ra0 + 0x30, 8)) {
                            uintptr_t re0 = Rq(ra0 + 0x28);
                            if (re0) mtRawEp = Rq(re0);
                        }
                    }
                }
            }
        }

        // Locate Carousel's List<IconDesc> (car+0x38 -> +0x10), CarouselTab (car+0x38->+0x18 / car+0x28), and native bridge car38+0x08
        uint32_t ltInitCnt = Rd(listTile + 0x10);
        if (ltInitCnt < 5 || ltInitCnt > 32) return false;
        uintptr_t ltInitArr = Rq(listTile + 0x08);
        if (!ltInitArr || !IsAddrReadable(ltInitArr + 0x28, static_cast<size_t>(ltInitCnt) * 8)) return false;
        uint32_t baseCnt = 0;
        for (uint32_t k = 0; k < ltInitCnt; k++) {
            uintptr_t tk = Rq(ltInitArr + 0x28 + k * 8);
            uintptr_t sk = tk ? Rq(tk + 0x10) : 0;
            uint32_t sh = sk ? Rd(sk + 0x08) : 0;
            bool isCustom = false;
            for (size_t sIdx = 0; sIdx < nShows; sIdx++) {
                if (sh == shows[sIdx].showHash) { isCustom = true; break; }
            }
            if (!isCustom) baseCnt++;
        }
        if (baseCnt < 5 || baseCnt > 10) return false;
        uintptr_t stRefTile = tile0;
        if (!st0) {
            for (uint32_t k = 0; k < ltInitCnt; k++) {
                uintptr_t tk = Rq(ltInitArr + 0x28 + k * 8);
                uintptr_t sk = tk ? Rq(tk + 0x10) : 0;
                if (!sk) continue;
                uint32_t sh = Rd(sk + 0x08);
                bool isCustom = false;
                for (size_t sIdx = 0; sIdx < nShows; sIdx++) {
                    if (sh == shows[sIdx].showHash) { isCustom = true; break; }
                }
                if (!isCustom) {
                    uintptr_t candDel = Rq(sk + 0x28);
                    if (candDel) {
                        st0 = candDel;
                        mtDel = Rq(candDel);
                        stRefTile = tk;
                        break;
                    }
                }
            }
        }
        const uint32_t maxExpectedTiles = baseCnt + static_cast<uint32_t>(nShows);
        if (ltInitCnt > maxExpectedTiles) return false;

        uintptr_t carObj = Rq(tile0 + 0x08);
        uintptr_t listIcon = 0, carTab = 0, car38 = 0, car38_08 = 0;
        if (!carObj || !IsAddrReadable(carObj + 0x60, 8)) return false;
        car38 = Rq(carObj + 0x38);
        if (!car38 || !IsAddrReadable(car38 + 0x20, 8)) return false;
        car38_08 = Rq(car38 + 0x08);
        listIcon = Rq(car38 + 0x10);
        carTab = Rq(car38 + 0x18);
        if (!carTab) carTab = Rq(carObj + 0x28);
        if (!car38_08 || !IsAddrReadable(car38_08 + 0x22C, 4)) return false;
        uint32_t natCur = Rd(car38_08 + 0x138);
        if (natCur < 5 || natCur > maxExpectedTiles) return false; // Carousel is currently on another tab (e.g. Radio Stations) or mid-rebuild
        if (!listIcon || !IsAddrReadable(listIcon + 0x18, 8)) return false;
        uint32_t icInitCnt = Rd(listIcon + 0x10);
        uintptr_t icInitArr = Rq(listIcon + 0x08);
        if (icInitCnt < 5 || !icInitArr) return false;
        if (icInitCnt >= 5) {
            // Trim trailing NULL slots (whether cnt==16 or cnt==7 with NULL[5..6]) left over from other Carousel tabs
            bool hasNonNullAbove = false;
            uint32_t validPrefix = 0;
            for (uint32_t k = 0; k < icInitCnt && k < 64; k++) {
                uintptr_t p = Rq(icInitArr + 0x28 + k * 8);
                if (p) {
                    if (k >= maxExpectedTiles) { hasNonNullAbove = true; break; }
                    validPrefix = k + 1;
                }
            }
            if (hasNonNullAbove || validPrefix < baseCnt) return false;
            if (icInitCnt > validPrefix) {
                Wd(listIcon + 0x10, validPrefix);
                icInitCnt = validPrefix;
            }
        }
        if (!carTab || !IsAddrReadable(carTab + 0x18, 8)) return false;
        uint32_t ctInitCnt = Rd(carTab + 0x10);
        if (ctInitCnt < 5 || ctInitCnt > maxExpectedTiles) return false;

        if (!g_odCarStructLogged.exchange(true, std::memory_order_relaxed) && g_logFn) {
            uintptr_t c48 = Rq(carObj + 0x48);
            uintptr_t c48_08 = (c48 && IsAddrReadable(c48 + 0x10, 8)) ? Rq(c48 + 0x08) : 0;
            uintptr_t c48_10 = (c48 && IsAddrReadable(c48 + 0x18, 8)) ? Rq(c48 + 0x10) : 0;
            g_logFn("ondemand: car=0x%llX (+28=0x%llX +30=0x%llX +38=0x%llX +40=0x%llX +48=0x%llX +50=0x%llX +58=0x%llX) car38_08=0x%llX c48_08=0x%llX c48_10=0x%llX",
                    (unsigned long long)carObj,
                    (unsigned long long)Rq(carObj + 0x28), (unsigned long long)Rq(carObj + 0x30),
                    (unsigned long long)Rq(carObj + 0x38), (unsigned long long)Rq(carObj + 0x40),
                    (unsigned long long)c48, (unsigned long long)Rq(carObj + 0x50),
                    (unsigned long long)Rq(carObj + 0x58),
                    (unsigned long long)car38_08, (unsigned long long)c48_08, (unsigned long long)c48_10);
            g_logFn("ondemand: car38_08 pre (cnt138=%u sel130=%d st128=%u end12C=%u slots114=%u max228=%u)",
                    Rd(car38_08 + 0x138), static_cast<int>(Rd(car38_08 + 0x130)),
                    Rd(car38_08 + 0x128), Rd(car38_08 + 0x12C),
                    Rd(car38_08 + 0x114), Rd(car38_08 + 0x228));
        }

        uint64_t iconFlagsTemplate = Rq(iconDesc0 + 0x18);
        if (!iconFlagsTemplate) iconFlagsTemplate = 0x101ULL;

        int added = 0, icAdded = 0, ctAdded = 0;
        for (size_t sIdx = 0; sIdx < nShows; sIdx++) {
            const OdCustomShowPod& desc = shows[sIdx];
            if (!desc.epHashes || desc.nEps == 0) continue;

            uintptr_t curArr = Rq(listTile + 0x08);
            uint32_t curCnt = Rd(listTile + 0x10);
            uintptr_t tileObj = 0;
            uintptr_t iconObj = 0;
            for (uint32_t k = 0; k < curCnt; k++) {
                uintptr_t tk = Rq(curArr + 0x28 + k * 8);
                uintptr_t sk = tk ? Rq(tk + 0x10) : 0;
                if (sk && Rd(sk + 0x08) == desc.showHash) {
                    tileObj = tk;
                    iconObj = Rq(tk + 0x18);
                    break;
                }
            }

            uint32_t nTr = desc.nEps;
            if (!tileObj) {
                if (curCnt >= maxExpectedTiles) continue;

                // Ensure listTile capacity BEFORE allocating children, rooting newArr immediately
                uint32_t arrLen = Rd(curArr + 0x08);
                if (curCnt >= arrLen) {
                    uint32_t newCap = arrLen ? arrLen * 2 : 16;
                    if (newCap < maxExpectedTiles) newCap = maxExpectedTiles;
                    uintptr_t elemMt = Rq(curArr + 0x20);
                    uintptr_t newArr = allocArr(newCap, 0, elemMt);
                    if (!newArr) break;
                    for (uint32_t k = 0; k < curCnt; k++) {
                        GcStore(newArr + 0x28 + k * 8, Rq(curArr + 0x28 + k * 8), img);
                    }
                    GcStore(listTile + 0x08, newArr, img);
                    curArr = newArr;
                }

                // Top-down allocation + immediate GC rooting so no minor GC can sweep unrooted locals
                allocObj(&tileObj, mtTile);
                if (!tileObj) break;
                GcStore(tileObj + 0x08, Rq(tile0 + 0x08), img);
                Wq(tileObj + 0x20, Rq(tile0 + 0x20));
                Wq(tileObj + 0x28, 0);
                GcStore(tileObj + 0x30, Rq(tile0 + 0x30), img);
                GcStore(tileObj + 0x38, Rq(tile0 + 0x38), img);
                GcStore(tileObj + 0x40, Rq(tile0 + 0x40), img);
                GcStore(curArr + 0x28 + curCnt * 8, tileObj, img);

                allocObj(&iconObj, mtIconDesc);
                if (!iconObj) break;
                Wq(iconObj + 0x08, curCnt);
                Wq(iconObj + 0x10, desc.iconKey);
                Wq(iconObj + 0x18, iconFlagsTemplate);
                GcStore(tileObj + 0x18, iconObj, img);

                uintptr_t showObj = 0;
                allocObj(&showObj, mtShow);
                if (!showObj) break;
                Wd(showObj + 0x08, desc.showHash);
                Wd(showObj + 0x0C, desc.showHash);
                Wq(showObj + 0x10, desc.iconKey);
                Wq(showObj + 0x20, nTr);
                GcStore(tileObj + 0x10, showObj, img);

                uintptr_t epList = 0;
                allocObj(&epList, mtListEp);
                if (!epList) break;
                GcStore(showObj + 0x18, epList, img);

                uintptr_t epArr = allocArr(nTr, 0, mtEp);
                if (!epArr) break;
                GcStore(epList + 0x08, epArr, img);
                for (uint32_t t = 0; t < nTr; t++) {
                    uintptr_t epObj = 0;
                    allocObj(&epObj, mtEp);
                    if (!epObj) break;
                    Wd(epObj + 0x08, desc.showHash);
                    Wd(epObj + 0x0C, desc.epHashes[t]);
                    Wd(epObj + 0x10, desc.epHashes[t]);
                    Wd(epObj + 0x14, 1u);
                    GcStore(epArr + 0x28 + t * 8, epObj, img);
                }
                Wd(epList + 0x10, nTr);
                Wd(epList + 0x14, nTr);

                if (st0) {
                    uintptr_t stObj = 0;
                    allocObj(&stObj, mtDel);
                    if (stObj) {
                        GcStore(showObj + 0x28, stObj, img);
                        uint32_t delSz = Rd(mtDel + 0x68);
                        if (delSz < 0x38 || delSz > 0x80) delSz = 0x38;
                        for (uint32_t k = 0x08; k + 8 <= delSz; k += 8) {
                            uintptr_t v = Rq(st0 + k);
                            if (v == stRefTile || v == tile0) GcStore(stObj + k, tileObj, img);
                            else if (heapBase && v >= heapBase && v < heapBase + 0x20000000ULL) GcStore(stObj + k, v, img);
                            else Wq(stObj + k, v);
                        }
                    }
                }

                Wd(listTile + 0x10, curCnt + 1);
                Wd(listTile + 0x14, Rd(listTile + 0x14) + 2);
                added++;
            }
            if (!iconObj) continue;

            if (listIcon) {
                uintptr_t icArr = Rq(listIcon + 0x08);
                uint32_t icCnt = Rd(listIcon + 0x10);
                int icAt = -1;
                for (uint32_t k = 0; k < icCnt; k++) {
                    uintptr_t ik = Rq(icArr + 0x28 + k * 8);
                    if (ik && Rq(ik + 0x10) == desc.iconKey) { icAt = static_cast<int>(k); break; }
                }
                if (icAt >= 0) {
                    Wq(iconObj + 0x08, static_cast<uint64_t>(icAt));
                    GcStore(icArr + 0x28 + static_cast<size_t>(icAt) * 8, iconObj, img);
                } else {
                    int nullHole = -1;
                    for (uint32_t k = baseCnt; k < icCnt; k++) {
                        if (!Rq(icArr + 0x28 + k * 8)) { nullHole = static_cast<int>(k); break; }
                    }
                    if (nullHole >= 0) {
                        Wq(iconObj + 0x08, static_cast<uint64_t>(nullHole));
                        GcStore(icArr + 0x28 + static_cast<size_t>(nullHole) * 8, iconObj, img);
                        Wd(listIcon + 0x14, Rd(listIcon + 0x14) + 2);
                        icAdded++;
                    } else if (icCnt < maxExpectedTiles) {
                        uint32_t icLen = Rd(icArr + 0x08);
                        if (icCnt >= icLen) {
                            uint32_t newCap = icLen ? icLen * 2 : 16;
                            if (newCap < maxExpectedTiles) newCap = maxExpectedTiles;
                            uintptr_t newIcArr = allocArr(newCap, 0, Rq(icArr + 0x20));
                            if (newIcArr) {
                                for (uint32_t k = 0; k < icCnt; k++) {
                                    GcStore(newIcArr + 0x28 + k * 8, Rq(icArr + 0x28 + k * 8), img);
                                }
                                GcStore(listIcon + 0x08, newIcArr, img);
                                icArr = newIcArr;
                            }
                        }
                        if (icCnt < Rd(icArr + 0x08)) {
                            Wq(iconObj + 0x08, icCnt);
                            GcStore(icArr + 0x28 + icCnt * 8, iconObj, img);
                            Wd(listIcon + 0x10, icCnt + 1);
                            Wd(listIcon + 0x14, Rd(listIcon + 0x14) + 2);
                            icAdded++;
                        }
                    }
                }
            }

            if (carTab && IsAddrReadable(carTab + 0x18, 8)) {
                uintptr_t sArr = Rq(carTab + 0x08);
                uint32_t sCnt = Rd(carTab + 0x10);
                if (sArr && sCnt >= 5 && IsAddrReadable(sArr + 0x30, 8)) {
                    uintptr_t slot0 = Rq(sArr + 0x28);
                    uintptr_t mtSlot = slot0 ? Rq(slot0) : 0;
                    uint64_t slotTag = slot0 ? Rq(slot0 + 0x10) : 0;
                    uintptr_t sSlotHit = 0;
                    for (uint32_t k = 0; k < sCnt; k++) {
                        uintptr_t sk = Rq(sArr + 0x28 + k * 8);
                        uintptr_t ik = sk ? Rq(sk + 0x08) : 0;
                        if (ik && Rq(ik + 0x10) == desc.iconKey) { sSlotHit = sk; break; }
                    }
                    if (sSlotHit) {
                        GcStore(sSlotHit + 0x08, iconObj, img);
                    } else if (sCnt < maxExpectedTiles && mtSlot) {
                        uint32_t sLen = Rd(sArr + 0x08);
                        if (sCnt >= sLen) {
                            uint32_t newCap = sLen ? sLen * 2 : 32;
                            if (newCap < maxExpectedTiles) newCap = maxExpectedTiles;
                            uintptr_t newSArr = allocArr(newCap, 0, Rq(sArr + 0x20));
                            if (newSArr) {
                                for (uint32_t k = 0; k < sCnt; k++) {
                                    GcStore(newSArr + 0x28 + k * 8, Rq(sArr + 0x28 + k * 8), img);
                                }
                                GcStore(carTab + 0x08, newSArr, img);
                                sArr = newSArr;
                            }
                        }
                        if (sCnt < Rd(sArr + 0x08)) {
                            uintptr_t slotObj = 0;
                            allocObj(&slotObj, mtSlot);
                            if (slotObj) {
                                GcStore(slotObj + 0x08, iconObj, img);
                                Wq(slotObj + 0x10, slotTag);
                                GcStore(sArr + 0x28 + sCnt * 8, slotObj, img);
                                Wd(carTab + 0x10, sCnt + 1);
                                Wd(carTab + 0x14, Rd(carTab + 0x14) + 1);
                                ctAdded++;
                            }
                        }
                    }
                }
            }

            if (mtShowEntry && mtListRawEp && mtRawEp) {
                uintptr_t chkArr = Rq(podcastDb + 0x08);
                uint32_t chkCnt = Rd(podcastDb + 0x10);
                bool dbExists = false;
                for (uint32_t k = 0; k < chkCnt; k++) {
                    uintptr_t se = Rq(chkArr + 0x28 + k * 8);
                    if (se && Rd(se + 0x08) == desc.showHash) { dbExists = true; break; }
                }
                if (!dbExists && chkCnt < 16u + static_cast<uint32_t>(nShows)) {
                    uintptr_t pArr = Rq(podcastDb + 0x08);
                    uint32_t pCnt = Rd(podcastDb + 0x10);
                    uint32_t pLen = Rd(pArr + 0x08);
                    if (pCnt >= pLen) {
                        uint32_t newPCap = pLen ? pLen * 2 : 16;
                        if (newPCap < pCnt + static_cast<uint32_t>(nShows)) newPCap = pCnt + static_cast<uint32_t>(nShows);
                        uintptr_t newPArr = allocArr(newPCap, 0, Rq(pArr + 0x20));
                        if (newPArr) {
                            for (uint32_t k = 0; k < pCnt; k++) {
                                GcStore(newPArr + 0x28 + k * 8, Rq(pArr + 0x28 + k * 8), img);
                            }
                            GcStore(podcastDb + 0x08, newPArr, img);
                            pArr = newPArr;
                        }
                    }
                    if (pCnt < Rd(pArr + 0x08)) {
                        uintptr_t seObj = 0;
                        allocObj(&seObj, mtShowEntry);
                        if (seObj) {
                            Wq(seObj + 0x08, static_cast<uint64_t>(desc.showHash));
                            Wq(seObj + 0x18, static_cast<uint64_t>(desc.epHashes[0]));
                            GcStore(pArr + 0x28 + pCnt * 8, seObj, img);

                            uintptr_t rawList = 0;
                            allocObj(&rawList, mtListRawEp);
                            if (rawList) {
                                GcStore(seObj + 0x10, rawList, img);
                                uintptr_t rawArr = allocArr(nTr, 0, mtRawEp);
                                if (rawArr) {
                                    GcStore(rawList + 0x08, rawArr, img);
                                    for (uint32_t t = 0; t < nTr; t++) {
                                        uintptr_t reObj = 0;
                                        allocObj(&reObj, mtRawEp);
                                        if (reObj) {
                                            Wd(reObj + 0x08, desc.epHashes[t]);
                                            Wd(reObj + 0x0C, 0u);
                                            Wd(reObj + 0x10, 0u);
                                            Wd(reObj + 0x14, 0u);
                                            GcStore(rawArr + 0x28 + t * 8, reObj, img);
                                        }
                                    }
                                    Wd(rawList + 0x10, nTr);
                                    Wd(rawList + 0x14, nTr);
                                    Wd(podcastDb + 0x10, pCnt + 1);
                                    Wd(podcastDb + 0x14, Rd(podcastDb + 0x14) + 1);
                                }
                            }
                        }
                    }
                }
            }
        }

        uint32_t finalCnt = Rd(listTile + 0x10);
        uint32_t finalIconCnt = listIcon ? Rd(listIcon + 0x10) : 0;
        uint32_t finalCarTabCnt = carTab ? Rd(carTab + 0x10) : 0;

        // Notify native Carousel bridge (car38+0x08: +08=vt0, +10=vt1, +18=vt2, +138=cnt)
        uint32_t natBefore = 0, natAfter = 0;
        if (car38_08 && IsAddrReadable(car38_08 + 0x22C, 4)) {
            g_injectedCar38_08.store(car38_08, std::memory_order_release);
            natBefore = Rd(car38_08 + 0x138);
            bool needCarRefresh = (natBefore < finalCnt) || (Rd(car38_08 + 0x12C) < finalCnt) || (added > 0) || (icAdded > 0) || (ctAdded > 0);
            if (needCarRefresh) {
                t_inCarSync++;
                using SetCntFn = void(__fastcall*)(uintptr_t, int);
                using NotifyFn = void(__fastcall*)(uintptr_t, int, int, uint8_t, int);
                auto fnSetCnt = reinterpret_cast<SetCntFn>(g_origCarSetCnt ? g_origCarSetCnt : (img + off::FN_CAR_SETCNT));
                auto fnNotify = reinterpret_cast<NotifyFn>(g_origCarNotify ? g_origCarNotify : (img + off::FN_CAR_NOTIFY));
                if (natBefore < finalCnt || Rd(car38_08 + 0x12C) < finalCnt) {
                    // Reset native window [st, end] -> [0, 0] WITHOUT calling CarClear (which fires Scaleform reset-to-0 event 0x1461AFB80)
                    Wd(car38_08 + 0x128, 0);
                    Wd(car38_08 + 0x12C, 0);
                    fnSetCnt(car38_08 + 0x10, static_cast<int>(finalCnt));
                    if (Rd(car38_08 + 0x138) != finalCnt) {
                        Wd(car38_08 + 0x138, finalCnt);
                    }
                    if (fnNotify) {
                        fnNotify(car38_08 + 0x10, 0, static_cast<int>(finalCnt), 1, 0);
                    }
                } else if (fnNotify && (added > 0 || icAdded > 0 || ctAdded > 0) && finalCnt > baseCnt) {
                    // Native bridge already has cnt==finalCnt, but carTab/listTile/listIcon was rebuilt:
                    // notify only the custom slice [baseCnt, finalCnt) WITHOUT resetting [st, end] to 0
                    // so Scaleform updates the custom titles/icons without jumping the user's selection.
                    fnNotify(car38_08 + 0x10, static_cast<int>(baseCnt), static_cast<int>(finalCnt - baseCnt), 0, 0);
                }
                t_inCarSync--;
            }
            natAfter = Rd(car38_08 + 0x138);
        }

        g_injectedListTile.store(listTile, std::memory_order_release);
        g_injectedMtListTile.store(mtListTile, std::memory_order_release);
        g_injectedListIcon.store(listIcon, std::memory_order_release);
        g_injectedCarTab.store(carTab, std::memory_order_release);
        g_injectedBaseCnt.store(baseCnt, std::memory_order_release);
        g_injectedExpectedCnt.store(finalCnt, std::memory_order_release);
        g_injectedVerifyShowHash.store(shows[0].showHash, std::memory_order_release);
        g_odShow0Hint.store(show0, std::memory_order_release);
        bool icValid = (finalIconCnt == maxExpectedTiles);
        if (icValid && listIcon) {
            uintptr_t chkIcArr = Rq(listIcon + 0x08);
            if (chkIcArr) {
                for (uint32_t k = baseCnt; k < finalIconCnt; k++) {
                    if (!Rq(chkIcArr + 0x28 + k * 8)) { icValid = false; break; }
                }
            }
        }
        if (g_logFn && (added > 0 || icAdded > 0 || ctAdded > 0 || natBefore != natAfter || finalIconCnt != icInitCnt || finalCarTabCnt != ctInitCnt)) {
            g_logFn("ondemand: synced %d custom shows via %s (key=0x%llX tiles=%u icons=%u(+%d) carTab=%u(+%d) nat=%u->%u listTile=0x%llX)",
                    added, callerTag ? callerTag : "?", (unsigned long long)triggerKey,
                    finalCnt, finalIconCnt, icAdded, finalCarTabCnt, ctAdded, natBefore, natAfter, (unsigned long long)listTile);
        }
        return (finalCnt == maxExpectedTiles && icValid &&
                finalCarTabCnt == maxExpectedTiles && natAfter == maxExpectedTiles);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (g_logFn) g_logFn("ondemand: SEH exception in TryInjectCustomShowsSeh");
        return false;
    }
}

inline void TryInjectCustomShowsFromUiThread(uintptr_t img, uint64_t triggerKey, const char* callerTag, uint32_t tagBit, bool forceTrigger) {
    if (g_odShowsInjected.load(std::memory_order_acquire)) return;
    if (!forceTrigger && !IsTriggerOdTextKey(static_cast<uint32_t>(triggerKey))) return;
    if (!HasValidGcTls()) {
        uint32_t bit = 1u << (tagBit & 31u);
        if ((g_odDiagTlsMask.fetch_or(bit, std::memory_order_relaxed) & bit) == 0 && g_logFn) {
            g_logFn("ondemand: [%s] key=0x%llX skipped (no GC TLS on tid=%lu)",
                    callerTag ? callerTag : "?", (unsigned long long)triggerKey, GetCurrentThreadId());
        }
        return;
    }
    static std::atomic<uint64_t> s_lastAttemptMs{ 0 };
    bool isDirectUiEvent = callerTag && (strncmp(callerTag, "car_", 4) == 0 || strncmp(callerTag, "od_", 3) == 0);
    uint64_t cooldownMs = isDirectUiEvent ? 25ULL : 250ULL;
    uint64_t nowMs = GetTickCount64();
    uint64_t prevMs = s_lastAttemptMs.load(std::memory_order_relaxed);
    if (prevMs != 0 && nowMs >= prevMs && (nowMs - prevMs) < cooldownMs) return;
    if (g_odInjectBusy.exchange(true, std::memory_order_acq_rel)) return;
    nowMs = GetTickCount64();
    prevMs = s_lastAttemptMs.load(std::memory_order_relaxed);
    if (prevMs != 0 && nowMs >= prevMs && (nowMs - prevMs) < cooldownMs) {
        g_odInjectBusy.store(false, std::memory_order_release);
        return;
    }

    std::vector<OdCustomShowDesc> shows;
    {
        std::lock_guard<std::mutex> lk(g_customShowMtx);
        shows = g_customOdShows;
    }
    if (shows.empty()) {
        g_odShowsInjected.store(true, std::memory_order_release);
        g_odInjectBusy.store(false, std::memory_order_release);
        return;
    }
    std::vector<OdCustomShowPod> pods;
    pods.reserve(shows.size());
    for (const auto& s : shows) {
        pods.push_back({ s.showHash, s.iconKey, s.epHashes.data(), s.epDursSec.empty() ? nullptr : s.epDursSec.data(), static_cast<uint32_t>(s.epHashes.size()) });
    }
    if (TryInjectCustomShowsSeh(img, pods.data(), pods.size(), callerTag, triggerKey)) {
        g_odShowsInjected.store(true, std::memory_order_release);
    }
    s_lastAttemptMs.store(GetTickCount64(), std::memory_order_relaxed);
    g_odInjectBusy.store(false, std::memory_order_release);
}

static uintptr_t FindShow0Seh(uintptr_t img) {
    __try {
        uintptr_t heapBase = Rq(img + off::G_GC_HEAP_BASE);
        uintptr_t nursery = Rq(img + off::G_GC_NURSERY);
        uintptr_t s = 0;
        if (heapBase) s = FindShow0InRange(heapBase, heapBase + 0x08000000ULL);
        if (!s && nursery) s = FindShow0InRange(nursery, nursery + 0x400000ULL);
        return s;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static bool IsListTileStillInjectedSeh(uintptr_t lt, uintptr_t mtLt, uintptr_t li, uintptr_t ct, uintptr_t c38_08, uint32_t expCnt, uint32_t verifyHash, uint32_t* outCurCnt) {
    __try {
        if (!lt || Rq(lt) != mtLt) return false;
        uint32_t cnt = Rd(lt + 0x10);
        *outCurCnt = cnt;
        if (cnt < expCnt) return false;
        if (li && IsAddrReadable(li + 0x14, 4)) {
            uint32_t ic = Rd(li + 0x10);
            if (ic >= 5 && ic < expCnt) { *outCurCnt = ic; return false; }
            uintptr_t liArr = Rq(li + 0x08);
            if (liArr) {
                for (uint32_t k = 5; k < expCnt; k++) {
                    if (!Rq(liArr + 0x28 + k * 8)) { *outCurCnt = k; return false; }
                }
            }
        }
        if (ct && IsAddrReadable(ct + 0x14, 4)) {
            uint32_t cc = Rd(ct + 0x10);
            if (cc >= 5 && cc < expCnt) { *outCurCnt = cc; return false; }
        }
        if (c38_08 && IsAddrReadable(c38_08 + 0x13C, 4)) {
            uint32_t nc = Rd(c38_08 + 0x138);
            if (nc >= 5 && nc < expCnt) { *outCurCnt = nc; return false; }
        }
        uintptr_t arr = Rq(lt + 0x08);
        if (!arr) return false;
        for (uint32_t k = 0; k < cnt && k < 64; k++) {
            uintptr_t tk = Rq(arr + 0x28 + k * 8);
            uintptr_t sk = tk ? Rq(tk + 0x10) : 0;
            if (sk && Rd(sk + 0x08) == verifyHash) return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline void PollReadyForOnDemandInject(uintptr_t img) {
    if (g_customOdShowCount.load(std::memory_order_acquire) == 0) return;

    uint64_t now = GetTickCount64();
    uint64_t prev = g_lastBgShowScanMs.load(std::memory_order_relaxed);

    if (g_odShowsInjected.load(std::memory_order_acquire)) {
        if (now - prev < 100) return;
        g_lastBgShowScanMs.store(now, std::memory_order_relaxed);
        uintptr_t lt = g_injectedListTile.load(std::memory_order_acquire);
        uintptr_t mtLt = g_injectedMtListTile.load(std::memory_order_acquire);
        uint32_t expCnt = g_injectedExpectedCnt.load(std::memory_order_acquire);
        uint32_t vHash = g_injectedVerifyShowHash.load(std::memory_order_acquire);
        uint32_t curCnt = 0;
        uintptr_t li = g_injectedListIcon.load(std::memory_order_acquire);
        uintptr_t ct = g_injectedCarTab.load(std::memory_order_acquire);
        uintptr_t c38 = g_injectedCar38_08.load(std::memory_order_acquire);
        if (lt && !IsListTileStillInjectedSeh(lt, mtLt, li, ct, c38, expCnt, vHash, &curCnt)) {
            uint32_t maxExp = 10u + static_cast<uint32_t>(g_customOdShowCount.load(std::memory_order_acquire));
            if (curCnt < maxExp) {
                if (g_logFn) g_logFn("ondemand: reset detected (cnt=%u exp=%u), re-arming inject", curCnt, expCnt);
                if (Rq(lt) != mtLt) g_injectedListTile.store(0, std::memory_order_release);
                g_odShow0Hint.store(0, std::memory_order_release);
                g_injectedListIcon.store(0, std::memory_order_release);
                g_injectedCarTab.store(0, std::memory_order_release);
                g_odReadyToInject.store(true, std::memory_order_release);
                g_odShowsInjected.store(false, std::memory_order_release);
            }
        }
        return;
    }

    if (g_odReadyToInject.load(std::memory_order_relaxed)) return;
    if (now - prev < 1000) return;
    g_lastBgShowScanMs.store(now, std::memory_order_relaxed);

    uintptr_t show0 = FindShow0Seh(img);
    if (show0) {
        g_odShow0Hint.store(show0, std::memory_order_release);
        g_odReadyToInject.store(true, std::memory_order_release);
        if (g_logFn) g_logFn("ondemand: detected live SHOW0=0x%llX (arming VM inject)", (unsigned long long)show0);
    }
}

} // namespace lr
