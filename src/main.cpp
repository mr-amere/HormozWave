#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <intrin.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <atomic>
#include <algorithm>
#include <random>
#include <unordered_set>
#include "metadata.h"
#include "audio_decoder.h"
#include "radio_engine.h"
#include "settings_ui.h"

// HormozWave.asi — Native GTA VI 1.0.2.1 Multi-Channel Radio & Albums Mod
// - Root data folder beside HormozWave.asi: mods\Hormoz Wave\
//   * mods\Hormoz Wave\RADIO\<ChannelName>\  -> each subfolder = 1 live FM radio channel
//   * mods\Hormoz Wave\ALBUM\<AlbumName>\    -> each subfolder = 1 On-Demand album/podcast
//   * mods\Hormoz Wave\default_cover.png     -> fallback cover image
// - Press Ctrl+M anytime in-game to open Settings Card & change RADIO/ALBUM folders live!
// - Plays .mp3/.flac/.m4a/.aac/.wav/.wma through GTA VI's native 3D radio engine.
// - Controls: PageDown = Next, PageUp = Prev, Home = Pause/Resume, Ctrl+M = Settings.
//
// GTA VI 1.0.2.1 radio offsets & hook design credited to
// c4k3ss/GTA-VI-Spotify-Radio (MIT License, Copyright (c) 2026 c4k3ss).

static std::wstring g_asiDir;
static std::wstring g_modDir; // mods\Hormoz Wave
static std::string  g_logPath;
static std::string  g_tracePath;
static std::atomic<bool> g_stop{ false };
static std::thread g_mainThread;
static std::thread g_decThread;

struct Config {
    std::wstring radioFolder = L"RADIO";
    std::wstring albumFolder = L"ALBUM";
    std::wstring defaultCover = L"default_cover.png";
    bool worldRadios = true;
    bool shuffle = false;
    float volume = 1.0f;
};
static Config g_cfg;
static std::vector<uint8_t> g_defRgba;
static std::mutex g_libMtx;
static std::vector<lr::RadioChannelInfo> g_channels;
static std::vector<lr::AlbumInfo>        g_albums;
static uint64_t g_startTickMs = 0;

static std::atomic<int>  g_curChannel{ -1 };
static std::atomic<int>  g_curTrack{ 0 };
static std::atomic<int>  g_cmdSkip{ 0 }; // +1 next, -1 prev
static std::atomic<bool> g_reloadLib{ false };
static std::atomic<bool> g_settingsOpen{ false };
static std::atomic<bool> g_odSynced{ false };
static std::atomic<int>  g_odSwitchAlbum{ -1 };
static std::atomic<int>  g_odSwitchTrack{ -1 };
static std::atomic<bool> g_switchToRadio{ false };
static std::atomic<int>  g_wantRadioCh{ -1 };
static std::atomic<bool> g_wasTunedOurs{ false };
static uintptr_t g_odTextPool = 0;
static size_t    g_odTextPoolUsed = 0;

static void Log(const char* fmt, ...) {
    if (g_logPath.empty()) return;
    FILE* f = nullptr;
    if (fopen_s(&f, g_logPath.c_str(), "a") != 0 || !f) return;
    fprintf(f, "[%8lu] ", (unsigned long)GetTickCount());
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fprintf(f, "\n");
    fclose(f);
}

static std::wstring ResolveModPath(const std::wstring& p) {
    if (p.empty()) return g_modDir;
    if (p.find(L':') != std::wstring::npos || (p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\')) return p;
    return g_modDir + L"\\" + p;
}

static void EnsureDirExists(const std::wstring& dir) {
    CreateDirectoryW(dir.c_str(), nullptr);
}

static uint32_t Fnv1a32Str(const std::string& s) {
    uint32_t h = 0x811C9DC5u;
    for (unsigned char c : s) {
        h ^= c;
        h *= 0x01000193u;
    }
    return h;
}

static void LoadIni() {
    std::wstring ini = g_modDir + L"\\HormozWave.ini";
    wchar_t buf[1024] = {};
    if (GetPrivateProfileStringW(L"radio", L"radio_folder", L"", buf, 1024, ini.c_str()) > 0) {
        g_cfg.radioFolder = buf;
    } else if (GetPrivateProfileStringW(L"radio", L"music_folder", L"", buf, 1024, ini.c_str()) > 0) {
        g_cfg.radioFolder = buf;
    } else {
        g_cfg.radioFolder = L"RADIO";
        WritePrivateProfileStringW(L"radio", L"radio_folder", L"RADIO", ini.c_str());
    }
    if (GetPrivateProfileStringW(L"radio", L"album_folder", L"", buf, 1024, ini.c_str()) > 0) {
        g_cfg.albumFolder = buf;
    } else {
        g_cfg.albumFolder = L"ALBUM";
        WritePrivateProfileStringW(L"radio", L"album_folder", L"ALBUM", ini.c_str());
    }
    if (GetPrivateProfileStringW(L"radio", L"default_cover", L"", buf, 1024, ini.c_str()) > 0) {
        g_cfg.defaultCover = buf;
    } else {
        g_cfg.defaultCover = L"default_cover.png";
        WritePrivateProfileStringW(L"radio", L"default_cover", L"default_cover.png", ini.c_str());
    }
    g_cfg.worldRadios = GetPrivateProfileIntW(L"radio", L"world_radios", 1, ini.c_str()) != 0;
    g_cfg.shuffle = GetPrivateProfileIntW(L"radio", L"shuffle", 0, ini.c_str()) != 0;
    if (GetPrivateProfileStringW(L"radio", L"volume", L"1.0", buf, 64, ini.c_str()) > 0) {
        float v = static_cast<float>(_wtof(buf));
        if (v >= 0.0f && v <= 4.0f) g_cfg.volume = v;
    }
    lr::g_userGain.store(g_cfg.volume, std::memory_order_relaxed);
    lr::g_worldRadios.store(g_cfg.worldRadios, std::memory_order_relaxed);
}

static void SaveIniFolders(const std::wstring& radioPath, const std::wstring& albumPath) {
    std::wstring ini = g_modDir + L"\\HormozWave.ini";
    WritePrivateProfileStringW(L"radio", L"radio_folder", radioPath.c_str(), ini.c_str());
    WritePrivateProfileStringW(L"radio", L"album_folder", albumPath.c_str(), ini.c_str());
}

static void GetChannelLivePos(const lr::RadioChannelInfo& ch, uint64_t nowMs, int& outIdx, uint64_t& outSeekMs) {
    outIdx = 0;
    outSeekMs = 0;
    if (ch.tracks.empty() || ch.totalDurationMs == 0) return;
    int64_t mod = static_cast<int64_t>(ch.totalDurationMs);
    int64_t rel = static_cast<int64_t>(nowMs - g_startTickMs) + static_cast<int64_t>(ch.phaseOffsetMs) + ch.manualOffsetMs;
    int64_t pos = ((rel % mod) + mod) % mod;
    uint64_t rem = static_cast<uint64_t>(pos);
    for (size_t i = 0; i < ch.tracks.size(); i++) {
        uint64_t d = ch.tracks[i].durationMs ? ch.tracks[i].durationMs : 180000ULL;
        if (rem < d) {
            outIdx = static_cast<int>(i);
            outSeekMs = rem;
            return;
        }
        rem -= d;
    }
}

static int64_t TrackStartOffsetInPlaylist(const lr::RadioChannelInfo& ch, int trackIdx) {
    int64_t acc = 0;
    for (int i = 0; i < trackIdx && i < static_cast<int>(ch.tracks.size()); i++) {
        acc += static_cast<int64_t>(ch.tracks[i].durationMs ? ch.tracks[i].durationMs : 180000ULL);
    }
    return acc;
}

static void PublishStationTrackVisuals(size_t si, const lr::RadioChannelInfo& ch, int trackIdx, bool forceCover) {
    if (trackIdx < 0 || trackIdx >= static_cast<int>(ch.tracks.size())) return;
    const auto& t = ch.tracks[trackIdx];
    lr::SetStationNowPlayingText(si, t.title.c_str(), t.artist.c_str());
    if (ch.hasFixedCover) {
        if (forceCover) lr::QueueStationCoverArt(si, ch.fixedCoverRgba);
    } else {
        lr::QueueStationCoverArt(si, t.rgbaPixels);
    }
}

static void ScanLibrary() {
    std::wstring rDir = ResolveModPath(g_cfg.radioFolder);
    std::wstring aDir = ResolveModPath(g_cfg.albumFolder);
    EnsureDirExists(g_modDir);
    EnsureDirExists(rDir);
    EnsureDirExists(aDir);

    std::vector<lr::RadioChannelInfo> newChannels = lr::ScanRadioChannels(rDir, g_defRgba, (int)lr::kArtW);
    size_t radioTrackTotal = 0;
    for (auto& ch : newChannels) {
        if (g_cfg.shuffle && ch.tracks.size() > 1) {
            std::mt19937 rng(GetTickCount() ^ Fnv1a32Str(ch.name));
            std::shuffle(ch.tracks.begin(), ch.tracks.end(), rng);
        }
        uint64_t sumMs = 0;
        for (auto& tr : ch.tracks) {
            tr.durationMs = lr::ProbeTrackDurationMs(tr.filePath);
            sumMs += tr.durationMs;
        }
        ch.totalDurationMs = sumMs ? sumMs : 180000ULL;
        ch.phaseOffsetMs = (static_cast<uint64_t>(Fnv1a32Str(ch.name)) * 7919ULL) % ch.totalDurationMs;
        ch.manualOffsetMs = 0;
        radioTrackTotal += ch.tracks.size();
    }

    std::vector<lr::AlbumInfo> newAlbums = lr::ScanAlbums(aDir, g_defRgba, (int)lr::kArtW);
    size_t albumTrackTotal = 0;
    for (auto& al : newAlbums) {
        for (auto& tr : al.tracks) {
            if (tr.durationMs == 0) tr.durationMs = lr::ProbeTrackDurationMs(tr.filePath);
        }
        albumTrackTotal += al.tracks.size();
    }

    {
        std::lock_guard<std::mutex> lk(g_libMtx);
        g_channels = std::move(newChannels);
        g_albums = std::move(newAlbums);
        g_curTrack.store(0);
    }
    g_odSynced.store(false);
    g_reloadLib.store(true);

    Log("library loaded: RADIO=%zu channels (%zu songs) | ALBUM=%zu albums (%zu songs)",
        g_channels.size(), radioTrackTotal, g_albums.size(), albumTrackTotal);
    for (size_t i = 0; i < g_channels.size(); i++) {
        Log("  channel[%zu]: '%s' (%zu tracks, cover=%s, total=%llu s)",
            i, g_channels[i].name.c_str(), g_channels[i].tracks.size(),
            g_channels[i].hasFixedCover ? "FIXED(cover.*)" : "PER-TRACK/DEFAULT",
            (unsigned long long)(g_channels[i].totalDurationMs / 1000ULL));
    }
}

static uintptr_t MakeOdTextObj(uintptr_t img, const std::string& utf8) {
    if (!g_odTextPool) {
        g_odTextPool = reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr, 0x40000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        g_odTextPoolUsed = 0;
    }
    if (!g_odTextPool || g_odTextPoolUsed + 0x100 > 0x40000) return 0;
    uintptr_t obj = g_odTextPool + g_odTextPoolUsed;
    uintptr_t buf = obj + 0x10;
    g_odTextPoolUsed += 0x100;
    size_t n = utf8.size();
    if (n > 220) n = 220;
    lr::Wq(obj, img + lr::off::VT_TEXT);
    lr::Wq(obj + 8, buf);
    memcpy(reinterpret_cast<void*>(buf), utf8.data(), n);
    *reinterpret_cast<char*>(buf + n) = 0;
    return obj;
}

static void SyncOnDemandAlbums(uintptr_t base) {
    if (g_odSynced.load()) return;
    if (!lr::AnyStationIconPublished() && lr::g_numStations.load(std::memory_order_acquire) > 0) return;

    std::vector<lr::AlbumInfo> albs;
    {
        std::lock_guard<std::mutex> lk(g_libMtx);
        albs = g_albums;
    }

    lr::g_odTextOverrideCount.store(0, std::memory_order_release);
    lr::g_odEpActionCount.store(0, std::memory_order_release);
    g_odTextPoolUsed = 0;

    auto SanitizeRageText = [](std::string s) -> std::string {
        for (char& ch : s) {
            if (ch == '~') ch = '-';
        }
        return s;
    };

    std::vector<lr::OdCustomShowDesc> customShows;
    size_t nOv = 0, nAct = 0;
    size_t nAlb = albs.size() < lr::kOdMaxIcons ? albs.size() : lr::kOdMaxIcons;
    for (size_t a = 0; a < nAlb; a++) {
        if (albs[a].tracks.empty()) continue;
        uint32_t showHash = 0xD4000000u | (Fnv1a32Str(albs[a].name) & 0x00FFFFFFu);
        for (const auto& prev : customShows) {
            if (prev.showHash == showHash) showHash++;
        }
        uint64_t iconKey = 0xE3B0000000000000ULL | static_cast<uint64_t>(showHash);

        const bool hasPoormaz = (lr::g_origPoormazTrans != 0);
        std::string showClean = SanitizeRageText(albs[a].name);
        uintptr_t showRaw = MakeOdTextObj(base, showClean);
        uintptr_t showUi = showRaw;
        if (hasPoormaz) {
            std::string vis = lr::Utf8ToPoormazVisual(showClean);
            if (vis != showClean) {
                if (uintptr_t vo = MakeOdTextObj(base, vis)) showUi = vo;
            }
        }
        if (showRaw) {
            if (nOv < lr::kMaxOdTextOverrides) {
                lr::g_odTextOverrides[nOv++] = { showHash, showRaw, showUi, static_cast<int>(a), -1 };
            }
        }
        lr::PublishOdOverrideIcon(base, static_cast<uint32_t>(a), iconKey, albs[a].rgbaPixels);

        lr::OdCustomShowDesc sd;
        sd.showHash = showHash;
        sd.iconKey = iconKey;
        sd.albumIdx = static_cast<int>(a);

        for (size_t t = 0; t < albs[a].tracks.size() && nAct < lr::kMaxOdEpActions && nOv < lr::kMaxOdTextOverrides; t++) {
            const auto& tr = albs[a].tracks[t];
            uint32_t epHash = 0xD5000000u | (static_cast<uint32_t>(a & 0xFFu) << 16) | static_cast<uint32_t>(t & 0xFFFFu);
            std::string label = tr.artist.empty() ? tr.title : (tr.artist + " - " + tr.title);
            if (label.empty()) label = "Track " + std::to_string(t + 1);
            label = SanitizeRageText(label);
            uintptr_t epRaw = MakeOdTextObj(base, label);
            uintptr_t epUi = epRaw;
            if (hasPoormaz) {
                std::string vis = lr::Utf8ToPoormazVisual(label);
                if (vis != label) {
                    if (uintptr_t vo = MakeOdTextObj(base, vis)) epUi = vo;
                }
            }
            if (epRaw) {
                lr::g_odTextOverrides[nOv++] = { epHash, epRaw, epUi, static_cast<int>(a), static_cast<int>(t) };
            }
            lr::g_odEpActions[nAct++] = { epHash, static_cast<int>(a), static_cast<int>(t) };
            sd.epHashes.push_back(epHash);
            float durSec = tr.durationMs ? (static_cast<float>(tr.durationMs) / 1000.0f) : 180.0f;
            sd.epDursSec.push_back(durSec);
        }
        if (!sd.epHashes.empty()) {
            Log("ondemand: registered additive show '%s' (hash=0x%08X, %zu tracks, icon=0x%llX)",
                albs[a].name.c_str(), showHash, sd.epHashes.size(), (unsigned long long)iconKey);
            customShows.push_back(std::move(sd));
        }
    }

    lr::g_odTextOverrideCount.store(nOv, std::memory_order_release);
    lr::g_odEpActionCount.store(nAct, std::memory_order_release);
    lr::SetCustomOdShows(std::move(customShows));
    g_odSynced.store(true);
}

static HMODULE FindGameImage(uint32_t* outTs, uint32_t* outSize) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return nullptr;
    MODULEENTRY32W me = {};
    me.dwSize = sizeof(me);
    HMODULE found = nullptr;
    if (Module32FirstW(snap, &me)) {
        do {
            if (_wcsnicmp(me.szModule, L"larp-image-", 11) == 0 || _wcsicmp(me.szModule, L"game_scarlett_master.exe") == 0) {
                auto base = reinterpret_cast<const uint8_t*>(me.modBaseAddr);
                auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
                if (dos->e_magic == IMAGE_DOS_SIGNATURE) {
                    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
                    if (nt->Signature == IMAGE_NT_SIGNATURE) {
                        *outTs = nt->FileHeader.TimeDateStamp;
                        *outSize = nt->OptionalHeader.SizeOfImage;
                        found = reinterpret_cast<HMODULE>(me.modBaseAddr);
                        break;
                    }
                }
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return found;
}

static void SyncStationsAfterLibraryLoad(uintptr_t base) {
    uintptr_t r = lr::RadioObject(base);
    std::vector<std::string> names;
    std::vector<lr::RadioChannelInfo> snapCh;
    {
        std::lock_guard<std::mutex> lk(g_libMtx);
        snapCh = g_channels;
    }
    names.reserve(snapCh.size());
    for (const auto& c : snapCh) names.push_back(c.name);
    if (r && !names.empty()) {
        lr::InstallStations(r, names);
    }
    uint64_t nowMs = GetTickCount64();
    for (size_t i = 0; i < snapCh.size() && i < lr::kMaxRadioChannels; i++) {
        int liveIdx = 0;
        uint64_t seekMs = 0;
        GetChannelLivePos(snapCh[i], nowMs, liveIdx, seekMs);
        const auto& tr = snapCh[i].tracks[liveIdx];
        lr::WriteStationName(i, snapCh[i].name);
        lr::SetStationInitialCover(i, snapCh[i].hasFixedCover ? snapCh[i].fixedCoverRgba : tr.rgbaPixels);
        lr::SetStationNowPlayingText(i, tr.title.c_str(), tr.artist.c_str());
    }
}

// Continuous Windows Media Foundation decoder thread -> fills lock-free 48kHz stereo float32 ring buffer
static void DecoderThread() {
    lr::MfAudioDecoder dec;
    int radioCh = -1;
    int idx = 0;
    int odAlb = -1, odTrk = -1;
    bool playingOd = false;
    bool opened = false;
    std::vector<float> buf(1024 * 2);

    while (!g_stop.load()) {
        if (g_switchToRadio.exchange(false) && playingOd) {
            playingOd = false;
            lr::g_odActive.store(false, std::memory_order_release);
            lr::FlushRingAndWait();
            opened = false;
        }

        int swA = g_odSwitchAlbum.exchange(-1);
        int swT = g_odSwitchTrack.exchange(-1);
        if (swA >= 0 && swT >= 0) {
            lr::TrackMeta chosen;
            bool okChosen = false;
            int tot = 0;
            uint32_t showH = 0, epH = 0;
            {
                std::lock_guard<std::mutex> lk(g_libMtx);
                if (swA < static_cast<int>(g_albums.size()) && swT < static_cast<int>(g_albums[swA].tracks.size())) {
                    chosen = g_albums[swA].tracks[swT];
                    tot = static_cast<int>(g_albums[swA].tracks.size());
                    showH = 0xD4000000u | (Fnv1a32Str(g_albums[swA].name) & 0x00FFFFFFu);
                    epH = 0xD5000000u | (static_cast<uint32_t>(swA & 0xFFu) << 16) | static_cast<uint32_t>(swT & 0xFFFFu);
                    okChosen = true;
                }
            }
            if (okChosen) {
                playingOd = true;
                odAlb = swA;
                odTrk = swT;
                lr::g_paused.store(false, std::memory_order_relaxed);
                lr::g_odActiveShowHash.store(showH, std::memory_order_release);
                lr::g_odActiveEpHash.store(epH, std::memory_order_release);
                lr::g_odPosMs.store(0, std::memory_order_release);
                lr::g_odActive.store(true, std::memory_order_release);
                lr::FlushRingAndWait();
                opened = dec.Open(chosen.filePath);
                if (opened) {
                    uint64_t dms = chosen.durationMs ? chosen.durationMs : dec.GetDurationMs();
                    lr::g_odDurMs.store(static_cast<uint32_t>(dms ? dms : 180000ULL), std::memory_order_release);
                    lr::SetOdNowPlayingText(chosen.title.c_str(), chosen.artist.c_str());
                    Log("ondemand playing [album=%d track=%d/%d dur=%llus]: %s - %s", odAlb + 1, odTrk + 1, tot,
                        (unsigned long long)(dms / 1000ULL), chosen.artist.c_str(), chosen.title.c_str());
                }
                continue;
            }
        }

        int wantCh = g_wantRadioCh.load(std::memory_order_acquire);
        if (playingOd && wantCh >= 0) {
            playingOd = false;
            lr::g_odActive.store(false, std::memory_order_release);
            lr::FlushRingAndWait();
            opened = false;
            radioCh = -1;
        }
        bool reloaded = g_reloadLib.exchange(false);
        if (reloaded) {
            uintptr_t b = lr::g_image.load(std::memory_order_relaxed);
            if (b) SyncStationsAfterLibraryLoad(b);
            opened = false;
        }

        if (!playingOd && wantCh < 0) {
            if (opened) {
                dec.Close();
                lr::FlushRingAndWait();
                opened = false;
                radioCh = -1;
                g_curChannel.store(-1, std::memory_order_relaxed);
            }
            Sleep(40);
            continue;
        }

        if (!playingOd && (wantCh != radioCh || !opened)) {
            lr::RadioChannelInfo chSnap;
            bool validCh = false;
            {
                std::lock_guard<std::mutex> lk(g_libMtx);
                if (wantCh >= 0 && wantCh < static_cast<int>(g_channels.size()) && !g_channels[wantCh].tracks.empty()) {
                    chSnap = g_channels[wantCh];
                    validCh = true;
                }
            }
            if (!validCh) {
                Sleep(60);
                continue;
            }
            radioCh = wantCh;
            g_curChannel.store(radioCh, std::memory_order_relaxed);
            uint64_t seekMs = 0;
            GetChannelLivePos(chSnap, GetTickCount64(), idx, seekMs);
            g_curTrack.store(idx, std::memory_order_relaxed);
            lr::FlushRingAndWait();
            opened = dec.Open(chSnap.tracks[idx].filePath);
            if (opened) {
                if (seekMs > 200) dec.SeekMs(seekMs);
                PublishStationTrackVisuals(static_cast<size_t>(radioCh), chSnap, idx, false);
                Log("now playing [ch=%d '%s' %d/%zu @ %llu s]: %s - %s (cover=%s)",
                    radioCh, chSnap.name.c_str(), idx + 1, chSnap.tracks.size(),
                    (unsigned long long)(seekMs / 1000ULL),
                    chSnap.tracks[idx].artist.c_str(), chSnap.tracks[idx].title.c_str(),
                    chSnap.hasFixedCover ? "FIXED" : (chSnap.tracks[idx].hasEmbeddedArt ? "EMBEDDED" : "DEFAULT"));
            } else {
                Sleep(100);
            }
            continue;
        }

        std::vector<lr::TrackMeta> localTracks;
        lr::RadioChannelInfo curChSnap;
        {
            std::lock_guard<std::mutex> lk(g_libMtx);
            if (playingOd && odAlb >= 0 && odAlb < static_cast<int>(g_albums.size())) {
                localTracks = g_albums[odAlb].tracks;
                idx = odTrk;
            } else if (!playingOd && radioCh >= 0 && radioCh < static_cast<int>(g_channels.size())) {
                curChSnap = g_channels[radioCh];
                localTracks = curChSnap.tracks;
            }
        }
        if (localTracks.empty()) {
            Sleep(100);
            continue;
        }

        int skip = g_cmdSkip.exchange(0);
        if (skip != 0) {
            int n = static_cast<int>(localTracks.size());
            idx = ((idx + skip) % n + n) % n;
            if (playingOd) {
                odTrk = idx;
            } else {
                g_curTrack.store(idx, std::memory_order_relaxed);
                // Adjust live timeline offset for this channel so skipping stays live from this track onward
                uint64_t nowMs = GetTickCount64();
                std::lock_guard<std::mutex> lk(g_libMtx);
                if (radioCh >= 0 && radioCh < static_cast<int>(g_channels.size())) {
                    auto& ch = g_channels[radioCh];
                    int64_t targetPos = TrackStartOffsetInPlaylist(ch, idx);
                    ch.manualOffsetMs = targetPos - (static_cast<int64_t>(nowMs - g_startTickMs) + static_cast<int64_t>(ch.phaseOffsetMs));
                    curChSnap = ch;
                }
            }
            lr::FlushRingAndWait();
            opened = dec.Open(localTracks[idx].filePath);
            if (opened && !playingOd) {
                PublishStationTrackVisuals(static_cast<size_t>(radioCh), curChSnap, idx, false);
                Log("skipped [ch=%d '%s' %d/%d]: %s - %s",
                    radioCh, curChSnap.name.c_str(), idx + 1, n,
                    localTracks[idx].artist.c_str(), localTracks[idx].title.c_str());
            }
            continue;
        }
        if (lr::g_paused.load(std::memory_order_relaxed)) {
            Sleep(30);
            continue;
        }
        if (playingOd && opened) {
            int64_t absMs = lr::g_odSeekAbsMs.exchange(-1, std::memory_order_acq_rel);
            int64_t dMs = lr::g_odSeekDeltaMs.exchange(0, std::memory_order_acq_rel);
            if (absMs >= 0 || dMs != 0) {
                uint64_t dur = lr::g_odDurMs.load(std::memory_order_relaxed);
                uint64_t bufMs = (static_cast<uint64_t>(lr::RingBufferedFrames()) * 1000ULL) / lr::MfAudioDecoder::kSampleRate;
                uint64_t curPos = dec.GetPosMs();
                curPos = (curPos > bufMs) ? (curPos - bufMs) : 0;
                int64_t tgt = (absMs >= 0) ? absMs : (static_cast<int64_t>(curPos) + dMs);
                if (tgt < 0) tgt = 0;
                if (dur > 1000 && tgt >= static_cast<int64_t>(dur)) tgt = static_cast<int64_t>(dur) - 500;
                lr::FlushRingAndWait();
                if (dec.SeekMs(static_cast<uint64_t>(tgt))) {
                    lr::g_odPosMs.store(static_cast<uint32_t>(tgt), std::memory_order_release);
                    Log("ondemand seeked -> %lld ms", (long long)tgt);
                }
            }
        }
        if (lr::RingAvailForWrite() < 4096) {
            if (playingOd && opened) {
                uint64_t bufMs = (static_cast<uint64_t>(lr::RingBufferedFrames()) * 1000ULL) / lr::MfAudioDecoder::kSampleRate;
                uint64_t rawMs = dec.GetPosMs();
                lr::g_odPosMs.store(static_cast<uint32_t>((rawMs > bufMs) ? (rawMs - bufMs) : 0), std::memory_order_relaxed);
            }
            Sleep(12);
            continue;
        }
        if (!opened || dec.IsEof()) {
            int n = static_cast<int>(localTracks.size());
            idx = (idx + 1) % n;
            if (playingOd) odTrk = idx; else g_curTrack.store(idx, std::memory_order_relaxed);
            opened = dec.Open(localTracks[idx].filePath);
            if (opened && playingOd) {
                uint64_t dms = localTracks[idx].durationMs ? localTracks[idx].durationMs : dec.GetDurationMs();
                uint32_t epH = 0xD5000000u | (static_cast<uint32_t>(odAlb & 0xFFu) << 16) | static_cast<uint32_t>(odTrk & 0xFFFFu);
                lr::g_odActiveEpHash.store(epH, std::memory_order_release);
                lr::g_odPosMs.store(0, std::memory_order_release);
                lr::g_odDurMs.store(static_cast<uint32_t>(dms ? dms : 180000ULL), std::memory_order_release);
                lr::SetOdNowPlayingText(localTracks[idx].title.c_str(), localTracks[idx].artist.c_str());
                Log("ondemand next [album=%d track=%d/%d dur=%llus]: %s - %s", odAlb + 1, odTrk + 1, n,
                    (unsigned long long)(dms / 1000ULL), localTracks[idx].artist.c_str(), localTracks[idx].title.c_str());
            } else if (opened && !playingOd) {
                PublishStationTrackVisuals(static_cast<size_t>(radioCh), curChSnap, idx, false);
                Log("next track [ch=%d '%s' %d/%d]: %s - %s",
                    radioCh, curChSnap.name.c_str(), idx + 1, n,
                    localTracks[idx].artist.c_str(), localTracks[idx].title.c_str());
            } else if (!opened) {
                Sleep(100);
            }
            continue;
        }
        size_t got = dec.ReadFrames(buf.data(), 1024);
        if (got > 0) {
            lr::RingPushFrames(buf.data(), got);
            if (playingOd) {
                uint64_t bufMs = (static_cast<uint64_t>(lr::RingBufferedFrames()) * 1000ULL) / lr::MfAudioDecoder::kSampleRate;
                uint64_t rawMs = dec.GetPosMs();
                lr::g_odPosMs.store(static_cast<uint32_t>((rawMs > bufMs) ? (rawMs - bufMs) : 0), std::memory_order_relaxed);
            }
        } else {
            Sleep(5);
        }
    }
    dec.Close();
}

static bool TryWaitRadioReady(uintptr_t base, uintptr_t* outR) {
    __try {
        uintptr_t r = lr::RadioObject(base);
        if (!r) return false;
        if (!lr::TemplateReady(r) || !lr::UiTableReady(r)) return false;
        *outR = r;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void OpenSettingsThread() {
    lr::SettingsDialogData dlg;
    dlg.radioFolder = ResolveModPath(g_cfg.radioFolder);
    dlg.albumFolder = ResolveModPath(g_cfg.albumFolder);
    dlg.defaultCover = g_cfg.defaultCover;
    if (lr::ShowSettingsCard(dlg)) {
        g_cfg.radioFolder = dlg.radioFolder;
        g_cfg.albumFolder = dlg.albumFolder;
        SaveIniFolders(g_cfg.radioFolder, g_cfg.albumFolder);
        Log("settings saved: radio='%s' album='%s'",
            lr::WideToUtf8(g_cfg.radioFolder).c_str(),
            lr::WideToUtf8(g_cfg.albumFolder).c_str());
        ScanLibrary();
    }
    g_settingsOpen.store(false);
}

static void MainWorker() {
    g_startTickMs = GetTickCount64();
    lr::g_logFn = &Log;
    EnsureDirExists(g_modDir);
    LoadIni();
    Log("Hormoz Wave native engine starting (dir='%s', radio='%s', album='%s')",
        lr::WideToUtf8(g_modDir).c_str(),
        lr::WideToUtf8(g_cfg.radioFolder).c_str(),
        lr::WideToUtf8(g_cfg.albumFolder).c_str());

    // Load or generate Hormoz Wave\default_cover.png (256x256 RGBA)
    std::wstring defPath = ResolveModPath(g_cfg.defaultCover);
    std::vector<uint8_t> defBytes;
    if (lr::ReadWholeFile(defPath, defBytes) && lr::DecodeImageToSquareRgba(defBytes, (int)lr::kArtW, g_defRgba)) {
        Log("loaded default cover (%s, 256x256 RGBA)", lr::WideToUtf8(defPath).c_str());
    } else {
        lr::GenerateFallbackRgba((int)lr::kArtW, g_defRgba);
        if (lr::SaveRgbaAsPng(defPath, (int)lr::kArtW, g_defRgba)) {
            Log("generated default_cover.png in Hormoz Wave\\ (256x256 RGBA)");
        } else {
            Log("using built-in Vice City neon default cover (256x256 RGBA)");
        }
    }

    ScanLibrary();

    HMODULE imgMod = nullptr;
    uint32_t ts = 0, sz = 0;
    while (!g_stop.load()) {
        imgMod = FindGameImage(&ts, &sz);
        if (imgMod) break;
        Sleep(500);
    }
    if (g_stop.load()) return;
    if (!imgMod || ts != 0x6AF783D4 || sz != 0xB06D000) {
        Log("ERROR: unsupported game build (ts=0x%08X sz=0x%X)", ts, sz);
        return;
    }
    uintptr_t base = reinterpret_cast<uintptr_t>(imgMod);
    lr::g_image.store(base, std::memory_order_seq_cst);
    Log("game image verified: base=0x%llX (build 1.0.2.1)", (unsigned long long)base);

    uintptr_t r = 0;
    bool prevCtrlMWait = false;
    for (int w = 0; !g_stop.load(); w++) {
        if (TryWaitRadioReady(base, &r)) {
            Log("radio + UI table ready after %d s (R=0x%llX)", w / 4, (unsigned long long)r);
            break;
        }
        bool kCtrlM = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) && ((GetAsyncKeyState('M') & 0x8000) != 0);
        if (kCtrlM && !prevCtrlMWait && !g_settingsOpen.exchange(true)) {
            std::thread(OpenSettingsThread).detach();
        }
        prevCtrlMWait = kCtrlM;
        if (w > 0 && (w % 240) == 0) Log("waiting for game world / radio init (%d s)...", w / 4);
        Sleep(250);
    }
    if (!r || g_stop.load()) return;
    Sleep(2000);

    uintptr_t hookPage = lr::AllocNearPage(base);
    if (!hookPage) { Log("ERROR: failed to allocate near RWX hook page"); return; }
    uintptr_t cursor = hookPage;

    {
        std::vector<std::string> chNames;
        std::vector<lr::RadioChannelInfo> chSnap;
        {
            std::lock_guard<std::mutex> lk(g_libMtx);
            chSnap = g_channels;
        }
        for (const auto& c : chSnap) chNames.push_back(c.name);
        if (!chNames.empty()) {
            size_t cnt = lr::InstallStations(r, chNames);
            if (cnt == 0) {
                Log("ERROR: InstallStations failed");
                return;
            }
        }
    }

    lr::InstallSilenceGuard(base);
    lr::InstallRow(base, r, cursor);
    lr::InstallSongsHooks(base, cursor);
    lr::InstallUtf8TextHooks(base, cursor);
    lr::InstallWavePlayerHook(base);
    lr::InstallIconHooks(base, g_defRgba, cursor);
    lr::InitOnDemandStation(base, r);
    lr::InstallOnDemandHooks(base, cursor);

    // Refresh station names & initial live covers now that Poormaz translator hook is known!
    SyncStationsAfterLibraryLoad(base);

    lr::g_onOdEpisodeCmd = [](int albumIdx, int trackIdx, bool isPlay) {
        if (isPlay) {
            if (albumIdx >= 0 && trackIdx >= 0) {
                uint32_t showH = 0, epH = 0;
                uint64_t durMs = 180000ULL;
                std::string tTitle, tArtist;
                {
                    std::lock_guard<std::mutex> lk(g_libMtx);
                    if (albumIdx < static_cast<int>(g_albums.size()) &&
                        trackIdx < static_cast<int>(g_albums[albumIdx].tracks.size())) {
                        showH = 0xD4000000u | (Fnv1a32Str(g_albums[albumIdx].name) & 0x00FFFFFFu);
                        epH = 0xD5000000u | (static_cast<uint32_t>(albumIdx & 0xFFu) << 16) | static_cast<uint32_t>(trackIdx & 0xFFFFu);
                        if (g_albums[albumIdx].tracks[trackIdx].durationMs > 0) {
                            durMs = g_albums[albumIdx].tracks[trackIdx].durationMs;
                        }
                        tTitle = g_albums[albumIdx].tracks[trackIdx].title;
                        tArtist = g_albums[albumIdx].tracks[trackIdx].artist;
                    }
                }
                if (showH && epH) {
                    lr::g_odActiveShowHash.store(showH, std::memory_order_release);
                    lr::g_odActiveEpHash.store(epH, std::memory_order_release);
                    lr::g_odDurMs.store(static_cast<uint32_t>(durMs), std::memory_order_release);
                    lr::g_odPosMs.store(0, std::memory_order_release);
                    lr::SetOdNowPlayingText(tTitle.c_str(), tArtist.c_str());
                }
                lr::g_candBuiltinShow.store(false, std::memory_order_release);
                lr::g_candOdAlbum.store(albumIdx, std::memory_order_relaxed);
                lr::g_candOdTrack.store(trackIdx, std::memory_order_relaxed);
            } else {
                lr::g_odActive.store(false, std::memory_order_release);
            }
        }
    };

    g_decThread = std::thread(DecoderThread);
    Log("READY! Hormoz Wave active (%zu channels). Keys: PgDn=Next, PgUp=Prev, Home=Pause, Ctrl+M=Settings",
        lr::g_numStations.load(std::memory_order_acquire));

    bool prevNext = false, prevPrev = false, prevPause = false, prevTrace = false, prevCtrlM = false;
    std::unordered_set<uint64_t> seenTrace;
    FILE* traceFile = nullptr;
    uint64_t lastStat = GetTickCount64();
    uint64_t lastLiveSync = 0;
    uint32_t prevOdPlayEp = 0, prevOdStopEp = 0, prevOdMarkEp = 0, prevOdStrCnt = 0;
    uint64_t prevOdWaveHits = 0;
    int prevActiveAlb = -1, prevActiveTrk = -1;
    std::vector<int> lastLiveWheelIdx(lr::kMaxRadioChannels, -1);

    while (!g_stop.load()) {
        lr::KeepWheelIcon(base);
        SyncOnDemandAlbums(base);
        lr::PollReadyForOnDemandInject(base);

        // Update active radio channel & live metadata for all channels on the wheel
        int tunedCh = lr::GetTunedCustomStationIdx();
        g_wantRadioCh.store(tunedCh, std::memory_order_release);

        uint64_t nowMs = GetTickCount64();
        if (nowMs - lastLiveSync >= 700) {
            lastLiveSync = nowMs;
            std::vector<lr::RadioChannelInfo> chSnap;
            {
                std::lock_guard<std::mutex> lk(g_libMtx);
                chSnap = g_channels;
            }
            for (size_t i = 0; i < chSnap.size() && i < lr::kMaxRadioChannels; i++) {
                if (static_cast<int>(i) == tunedCh) continue; // DecoderThread updates the tuned channel directly
                int liveIdx = 0;
                uint64_t seekMs = 0;
                GetChannelLivePos(chSnap[i], nowMs, liveIdx, seekMs);
                if (lastLiveWheelIdx[i] != liveIdx) {
                    lastLiveWheelIdx[i] = liveIdx;
                    PublishStationTrackVisuals(i, chSnap[i], liveIdx, false);
                }
            }
        }

        // Auto-activate On-Demand PCM injection when ST141_OD is actively playing while user selected our album/episode!
        uint64_t odWh = lr::g_odWaveHits.load(std::memory_order_relaxed);
        bool odLiveNow = (odWh > prevOdWaveHits) || ((nowMs - lr::g_lastOdWaveMs.load(std::memory_order_relaxed)) < 600);
        prevOdWaveHits = odWh;
        if (odLiveNow && tunedCh < 0) {
            if (lr::g_candBuiltinShow.load(std::memory_order_relaxed)) {
                if (lr::g_odActive.load()) {
                    lr::g_odActive.store(false, std::memory_order_release);
                    prevActiveAlb = -1;
                    prevActiveTrk = -1;
                    Log("ondemand: yielded to built-in podcast");
                }
            } else {
                int ca = lr::g_candOdAlbum.load(std::memory_order_relaxed);
                int ct = lr::g_candOdTrack.load(std::memory_order_relaxed);
                if (ca >= 0 && (!lr::g_odActive.load() || ca != prevActiveAlb || ct != prevActiveTrk)) {
                    prevActiveAlb = ca;
                    prevActiveTrk = ct;
                    g_odSwitchAlbum.store(ca);
                    g_odSwitchTrack.store(ct);
                    lr::g_odActive.store(true, std::memory_order_release);
                    Log("ondemand: ST141_OD wave active -> playing album[%d] track[%d] (key=0x%08X ret=0x%08X)",
                        ca, ct, lr::g_lastCandKey.load(), lr::g_lastCandRet.load());
                }
            }
        } else if (!odLiveNow && lr::g_odActive.load()) {
            lr::g_odActive.store(false, std::memory_order_release);
            g_switchToRadio.store(true);
            prevActiveAlb = -1;
            prevActiveTrk = -1;
        }
        uint32_t pEp = lr::g_lastOdPlayEp.load(std::memory_order_relaxed);
        if (pEp && pEp != prevOdPlayEp) {
            prevOdPlayEp = pEp;
            Log("ondemand: OdPlayHook ep=0x%08X (odActive=%d)", pEp, lr::g_odActive.load() ? 1 : 0);
        }
        uint32_t sEp = lr::g_lastOdStopEp.load(std::memory_order_relaxed);
        if (sEp && sEp != prevOdStopEp) {
            prevOdStopEp = sEp;
            Log("ondemand: OdStopHook ep=0x%08X", sEp);
        }
        uint32_t mEp = lr::g_lastOdMarkEp.load(std::memory_order_relaxed);
        if (mEp && mEp != prevOdMarkEp) {
            prevOdMarkEp = mEp;
            Log("ondemand: OdMarkHook ep=0x%08X (odActive=%d)", mEp, lr::g_odActive.load() ? 1 : 0);
        }
        uint32_t stCnt = lr::g_odStreamCount.load(std::memory_order_relaxed);
        if (stCnt != prevOdStrCnt) {
            prevOdStrCnt = stCnt;
            Log("ondemand: OdStreamHook ST141_OD fired (%u)", stCnt);
        }
        bool tunedOurs = (tunedCh >= 0);
        if (tunedOurs && !g_wasTunedOurs.load()) {
            g_switchToRadio.store(true);
            lr::g_odActive.store(false, std::memory_order_relaxed);
            prevActiveAlb = -1;
            prevActiveTrk = -1;
        }
        g_wasTunedOurs.store(tunedOurs);

        bool kNext  = (GetAsyncKeyState(VK_NEXT) & 0x8000) != 0;
        bool kPrev  = (GetAsyncKeyState(VK_PRIOR) & 0x8000) != 0;
        bool kPause = (GetAsyncKeyState(VK_HOME) & 0x8000) != 0;
        bool kTrace = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
        bool kCtrlM = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) && ((GetAsyncKeyState('M') & 0x8000) != 0);

        if (kNext && !prevNext) g_cmdSkip.store(1);
        if (kPrev && !prevPrev) g_cmdSkip.store(-1);
        if (kPause && !prevPause) {
            bool p = !lr::g_paused.load();
            lr::g_paused.store(p);
            Log("playback %s", p ? "PAUSED" : "RESUMED");
        }
        if (kCtrlM && !prevCtrlM) {
            if (!g_settingsOpen.exchange(true)) {
                std::thread(OpenSettingsThread).detach();
            }
        }
        if (kTrace && !prevTrace) {
            bool on = !lr::g_traceOn.load();
            if (on) {
                seenTrace.clear();
                lr::g_traceR.store(lr::g_traceW.load());
                if (fopen_s(&traceFile, g_tracePath.c_str(), "w") == 0 && traceFile) {
                    fprintf(traceFile, "# OnDemandTrace started at %lu\n", (unsigned long)GetTickCount());
                    fflush(traceFile);
                }
                lr::g_traceOn.store(true);
                Log("trace: On-Demand capture STARTED -> OnDemandTrace.log");
            } else {
                lr::g_traceOn.store(false);
                if (traceFile) {
                    fprintf(traceFile, "# OnDemandTrace stopped at %lu (unique=%zu)\n", (unsigned long)GetTickCount(), seenTrace.size());
                    fclose(traceFile);
                    traceFile = nullptr;
                }
                Log("trace: On-Demand capture STOPPED (unique=%zu)", seenTrace.size());
            }
        }
        prevNext = kNext; prevPrev = kPrev; prevPause = kPause; prevTrace = kTrace; prevCtrlM = kCtrlM;

        if (traceFile) {
            uint32_t w = lr::g_traceW.load(std::memory_order_acquire);
            uint32_t rIdx = lr::g_traceR.load(std::memory_order_relaxed);
            if (w - rIdx > 1024) rIdx = w - 1024;
            bool wrote = false;
            while (rIdx != w) {
                const auto& e = lr::g_traceBuf[rIdx & 1023];
                rIdx++;
                uint64_t dedup = e.key ^ (static_cast<uint64_t>(e.kind) << 56) ^ (static_cast<uint64_t>(e.retRva) << 12);
                if (seenTrace.size() < 2000 && seenTrace.insert(dedup).second) {
                    const char* kname = (e.kind == 1) ? "TEX_LOOKUP" : (e.kind == 2) ? "TEX_LOADED" : (e.kind == 3) ? "TEXT" : "WAVE";
                    if (e.kind == 3) {
                        fprintf(traceFile, "%-10s key=0x%08llX ret=0x%08X flag=0x%X text=\"%s\"\n",
                                kname, (unsigned long long)e.key, e.retRva, e.val, e.text);
                    } else if (e.kind == 4) {
                        fprintf(traceFile, "%-10s sound_id=0x%llX ch=%u headroom=0x%08X wp_low=0x%08X\n",
                                kname, (unsigned long long)e.key, e.extra16, e.val, e.retRva);
                    } else {
                        fprintf(traceFile, "%-10s key=0x%016llX ret=0x%08X a2=0x%X\n",
                                kname, (unsigned long long)e.key, e.retRva, e.val);
                    }
                    wrote = true;
                }
            }
            lr::g_traceR.store(rIdx, std::memory_order_relaxed);
            if (wrote) fflush(traceFile);
        }

        if (nowMs - lastStat >= 15000) {
            lastStat = nowMs;
            int activeC = g_curChannel.load();
            uint16_t sid = (tunedCh >= 0) ? lr::GetStationSoundId(static_cast<size_t>(tunedCh)) : 0xFFFF;
            Log("status: wave_hits=%llu od_wh=%llu ch=%d sid=0x%X track=%d paused=%d od_txt=%u pm=%u(0x%X) od_snd=0x%X",
                (unsigned long long)lr::g_waveHits.load(),
                (unsigned long long)lr::g_odWaveHits.load(),
                activeC, sid,
                g_curTrack.load() + 1,
                lr::g_paused.load() ? 1 : 0,
                lr::g_odTextHits.load(), lr::g_poormazHits.load(), lr::g_lastOdTextKey.load(),
                lr::g_odStation.load() ? lr::Rw(lr::g_odStation.load() + lr::off::ST_SOUND_ID) : 0xFFFF);
        }
        Sleep(120);
    }
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(hModule, path, MAX_PATH);
        std::wstring wp(path);
        size_t s = wp.find_last_of(L"\\/");
        g_asiDir = (s != std::wstring::npos) ? wp.substr(0, s) : L".";
        g_modDir = g_asiDir + L"\\Hormoz Wave";
        CreateDirectoryW(g_modDir.c_str(), nullptr);
        g_logPath = lr::WideToUtf8(g_modDir + L"\\HormozWave.log");
        g_tracePath = lr::WideToUtf8(g_modDir + L"\\OnDemandTrace.log");
        FILE* f = nullptr;
        if (fopen_s(&f, g_logPath.c_str(), "w") == 0 && f) fclose(f);
        g_mainThread = std::thread(MainWorker);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_stop.store(true);
        if (g_mainThread.joinable()) g_mainThread.detach();
        if (g_decThread.joinable()) g_decThread.detach();
    }
    return TRUE;
}
