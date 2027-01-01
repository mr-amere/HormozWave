#pragma once
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincodec.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
#include <fstream>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

namespace lr {

struct TrackMeta {
    std::wstring filePath;
    std::string title;
    std::string artist;
    std::string album;
    std::string folderAlbum;
    bool hasEmbeddedArt = false;
    uint64_t durationMs = 0;
    std::vector<uint8_t> rawArt;
    std::vector<uint8_t> rgbaPixels; // size = artSize * artSize * 4
    int artSize = 0;
};

inline std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int needed = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return "";
    std::string out(needed, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &out[0], needed, nullptr, nullptr);
    return out;
}

inline std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (needed <= 0) return L"";
    std::wstring out(needed, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], needed);
    return out;
}

inline std::string ToLowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    return s;
}

inline std::wstring ToLowerWide(std::wstring s) {
    for (wchar_t& c : s) {
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
    }
    return s;
}

inline std::string Trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n' || s[a] == '\0')) a++;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n' || s[b - 1] == '\0')) b--;
    return s.substr(a, b - a);
}

inline uint32_t ReadSynchsafe(const uint8_t* p) {
    return ((uint32_t)(p[0] & 0x7F) << 21) | ((uint32_t)(p[1] & 0x7F) << 14) |
           ((uint32_t)(p[2] & 0x7F) << 7) | (uint32_t)(p[3] & 0x7F);
}

inline uint32_t ReadBE32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

inline uint32_t ReadBE24(const uint8_t* p) {
    return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[2];
}

inline uint32_t ReadLE32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

inline std::vector<uint8_t> RemoveUnsync(const uint8_t* data, size_t len) {
    std::vector<uint8_t> out;
    out.reserve(len);
    for (size_t i = 0; i < len; i++) {
        out.push_back(data[i]);
        if (data[i] == 0xFF && i + 1 < len && data[i + 1] == 0x00) i++;
    }
    return out;
}

inline std::string DecodeId3Text(const uint8_t* data, size_t len) {
    if (len <= 1) return "";
    uint8_t enc = data[0];
    const uint8_t* p = data + 1;
    size_t n = len - 1;
    if (enc == 0) {
        // ISO-8859-1 -> UTF-8
        std::wstring w;
        w.reserve(n);
        for (size_t i = 0; i < n && p[i] != 0; i++) w.push_back((wchar_t)p[i]);
        return Trim(WideToUtf8(w));
    }
    if (enc == 1 || enc == 2) {
        bool be = (enc == 2);
        if (enc == 1 && n >= 2) {
            if (p[0] == 0xFF && p[1] == 0xFE) { be = false; p += 2; n -= 2; }
            else if (p[0] == 0xFE && p[1] == 0xFF) { be = true; p += 2; n -= 2; }
        }
        std::wstring w;
        w.reserve(n / 2);
        for (size_t i = 0; i + 1 < n; i += 2) {
            uint16_t ch = be ? (uint16_t)((p[i] << 8) | p[i + 1]) : (uint16_t)(p[i] | (p[i + 1] << 8));
            if (ch == 0) break;
            w.push_back((wchar_t)ch);
        }
        return Trim(WideToUtf8(w));
    }
    std::string s(reinterpret_cast<const char*>(p), n);
    return Trim(s);
}

inline size_t FindNull(const uint8_t* data, size_t start, size_t end, bool wide) {
    if (wide) {
        for (size_t i = start; i + 1 < end; i += 2) {
            if (data[i] == 0 && data[i + 1] == 0) return i;
        }
    } else {
        for (size_t i = start; i < end; i++) {
            if (data[i] == 0) return i;
        }
    }
    return end;
}

inline void ParseApic(const uint8_t* data, size_t len, bool isV22, std::vector<uint8_t>& bestArt, int& bestType) {
    if (len < 6) return;
    uint8_t enc = data[0];
    size_t pos = 1;
    if (isV22) {
        pos += 3;
    } else {
        size_t me = FindNull(data, pos, len, false);
        if (me >= len) return;
        pos = me + 1;
    }
    if (pos >= len) return;
    int picType = data[pos++];
    bool wide = (enc == 1 || enc == 2);
    size_t de = FindNull(data, pos, len, wide);
    if (de >= len) return;
    pos = de + (wide ? 2 : 1);
    if (pos + 128 >= len) return;
    size_t imgLen = len - pos;
    if (bestArt.empty() || picType == 3 || (bestType != 3 && imgLen > bestArt.size())) {
        bestArt.assign(data + pos, data + len);
        bestType = picType;
    }
}

inline void ReadId3v2(const std::wstring& path, TrackMeta& meta) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;

    uint8_t hdr[10] = {};
    DWORD rd = 0;
    if (!ReadFile(h, hdr, 10, &rd, nullptr) || rd != 10 || hdr[0] != 'I' || hdr[1] != 'D' || hdr[2] != '3') {
        CloseHandle(h);
        return;
    }
    int verMajor = hdr[3];
    uint8_t flags = hdr[5];
    uint32_t tagSize = ReadSynchsafe(hdr + 6);
    if (tagSize == 0 || tagSize > 32 * 1024 * 1024) {
        CloseHandle(h);
        return;
    }
    std::vector<uint8_t> tag(tagSize);
    DWORD total = 0;
    while (total < tagSize) {
        DWORD chunk = 0;
        if (!ReadFile(h, tag.data() + total, tagSize - total, &chunk, nullptr) || chunk == 0) break;
        total += chunk;
    }
    CloseHandle(h);
    tag.resize(total);

    bool globalUnsync = (flags & 0x80) != 0;
    if (globalUnsync && verMajor <= 3) {
        tag = RemoveUnsync(tag.data(), tag.size());
    }

    size_t pos = 0;
    if ((flags & 0x40) != 0 && tag.size() >= 4) {
        uint32_t ext = (verMajor == 4) ? ReadSynchsafe(tag.data()) : (ReadBE32(tag.data()) + 4);
        if (ext > 0 && ext < tag.size()) pos = ext;
    }

    int bestType = -1;
    if (verMajor == 2) {
        while (pos + 6 <= tag.size()) {
            if (tag[pos] == 0) break;
            std::string id(reinterpret_cast<const char*>(&tag[pos]), 3);
            uint32_t fsize = ReadBE24(&tag[pos + 3]);
            pos += 6;
            if (fsize == 0 || pos + fsize > tag.size()) break;
            if (id == "TT2") { auto v = DecodeId3Text(&tag[pos], fsize); if (!v.empty()) meta.title = v; }
            else if (id == "TP1") { auto v = DecodeId3Text(&tag[pos], fsize); if (!v.empty()) meta.artist = v; }
            else if (id == "TAL") { auto v = DecodeId3Text(&tag[pos], fsize); if (!v.empty()) meta.album = v; }
            else if (id == "PIC") ParseApic(&tag[pos], fsize, true, meta.rawArt, bestType);
            pos += fsize;
        }
    } else {
        while (pos + 10 <= tag.size()) {
            if (tag[pos] == 0) break;
            std::string id(reinterpret_cast<const char*>(&tag[pos]), 4);
            uint32_t fsize = (verMajor == 4) ? ReadSynchsafe(&tag[pos + 4]) : ReadBE32(&tag[pos + 4]);
            uint8_t fflags2 = tag[pos + 9];
            pos += 10;
            if (fsize == 0 || pos + fsize > tag.size()) break;

            std::vector<uint8_t> tmp;
            const uint8_t* fptr = &tag[pos];
            size_t flen = fsize;
            if (verMajor == 4 && ((fflags2 & 0x02) != 0 || globalUnsync)) {
                size_t skip = ((fflags2 & 0x01) != 0 && flen >= 4) ? 4 : 0;
                tmp = RemoveUnsync(fptr + skip, flen - skip);
                fptr = tmp.data();
                flen = tmp.size();
            } else if (verMajor == 4 && (fflags2 & 0x01) != 0 && flen >= 4) {
                fptr += 4;
                flen -= 4;
            }

            if (id == "TIT2") { auto v = DecodeId3Text(fptr, flen); if (!v.empty()) meta.title = v; }
            else if (id == "TPE1") { auto v = DecodeId3Text(fptr, flen); if (!v.empty()) meta.artist = v; }
            else if (id == "TALB") { auto v = DecodeId3Text(fptr, flen); if (!v.empty()) meta.album = v; }
            else if (id == "APIC") ParseApic(fptr, flen, false, meta.rawArt, bestType);
            pos += fsize;
        }
    }
}

inline void ReadFlac(const std::wstring& path, TrackMeta& meta) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    uint8_t magic[4] = {};
    DWORD rd = 0;
    if (!ReadFile(h, magic, 4, &rd, nullptr) || rd != 4 || memcmp(magic, "fLaC", 4) != 0) {
        CloseHandle(h);
        return;
    }
    int bestType = -1;
    bool last = false;
    while (!last) {
        uint8_t bh[4] = {};
        if (!ReadFile(h, bh, 4, &rd, nullptr) || rd != 4) break;
        last = (bh[0] & 0x80) != 0;
        int type = bh[0] & 0x7F;
        uint32_t len = ReadBE24(bh + 1);
        if (len > 24 * 1024 * 1024) break;
        if (type == 4) {
            std::vector<uint8_t> buf(len);
            if (!ReadFile(h, buf.data(), len, &rd, nullptr) || rd != len) break;
            size_t p = 0;
            if (p + 4 > len) continue;
            uint32_t vlen = ReadLE32(&buf[p]); p += 4 + vlen;
            if (p + 4 > len) continue;
            uint32_t cnt = ReadLE32(&buf[p]); p += 4;
            for (uint32_t i = 0; i < cnt && p + 4 <= len; i++) {
                uint32_t cl = ReadLE32(&buf[p]); p += 4;
                if (p + cl > len) break;
                std::string s(reinterpret_cast<const char*>(&buf[p]), cl);
                p += cl;
                size_t eq = s.find('=');
                if (eq != std::string::npos) {
                    std::string k = ToLowerAscii(s.substr(0, eq));
                    std::string v = Trim(s.substr(eq + 1));
                    if (k == "title" && !v.empty()) meta.title = v;
                    else if (k == "artist" && !v.empty()) meta.artist = v;
                    else if (k == "album" && !v.empty()) meta.album = v;
                }
            }
        } else if (type == 6) {
            std::vector<uint8_t> buf(len);
            if (!ReadFile(h, buf.data(), len, &rd, nullptr) || rd != len) break;
            size_t p = 0;
            if (p + 8 > len) continue;
            int pt = (int)ReadBE32(&buf[p]); p += 4;
            uint32_t mlen = ReadBE32(&buf[p]); p += 4 + mlen;
            if (p + 4 > len) continue;
            uint32_t dlen = ReadBE32(&buf[p]); p += 4 + dlen;
            if (p + 20 > len) continue;
            p += 16;
            uint32_t ilen = ReadBE32(&buf[p]); p += 4;
            if (ilen > 128 && p + ilen <= len) {
                if (meta.rawArt.empty() || pt == 3 || (bestType != 3 && ilen > meta.rawArt.size())) {
                    meta.rawArt.assign(buf.begin() + p, buf.begin() + p + ilen);
                    bestType = pt;
                }
            }
        } else {
            LARGE_INTEGER li;
            li.QuadPart = len;
            SetFilePointerEx(h, li, nullptr, FILE_CURRENT);
        }
    }
    CloseHandle(h);
}

inline void ScanMp4Atoms(HANDLE h, int64_t start, int64_t end, TrackMeta& meta, int depth) {
    if (depth > 8) return;
    int64_t pos = start;
    while (pos + 8 <= end) {
        LARGE_INTEGER li; li.QuadPart = pos;
        SetFilePointerEx(h, li, nullptr, FILE_BEGIN);
        uint8_t hdr[8] = {};
        DWORD rd = 0;
        if (!ReadFile(h, hdr, 8, &rd, nullptr) || rd != 8) break;
        int64_t size = (int64_t)ReadBE32(hdr);
        uint8_t t[4] = { hdr[4], hdr[5], hdr[6], hdr[7] };
        int64_t hs = 8;
        if (size == 1 && pos + 16 <= end) {
            uint8_t ext[8] = {};
            if (!ReadFile(h, ext, 8, &rd, nullptr) || rd != 8) break;
            size = ((int64_t)ReadBE32(ext) << 32) | ReadBE32(ext + 4);
            hs = 16;
        } else if (size == 0) {
            size = end - pos;
        }
        if (size < hs || pos + size > end) break;
        int64_t ps = pos + hs;
        int64_t ae = pos + size;

        if (memcmp(t, "moov", 4) == 0 || memcmp(t, "udta", 4) == 0 || memcmp(t, "ilst", 4) == 0) {
            ScanMp4Atoms(h, ps, ae, meta, depth + 1);
        } else if (memcmp(t, "meta", 4) == 0) {
            ScanMp4Atoms(h, ps + 4, ae, meta, depth + 1);
        } else if ((t[0] == 0xA9 && (memcmp(t + 1, "nam", 3) == 0 || memcmp(t + 1, "ART", 3) == 0 || memcmp(t + 1, "alb", 3) == 0)) ||
                   memcmp(t, "covr", 4) == 0) {
            int64_t plen = ae - ps;
            if (plen > 16 && plen < 20 * 1024 * 1024) {
                std::vector<uint8_t> buf((size_t)plen);
                LARGE_INTEGER li2; li2.QuadPart = ps;
                SetFilePointerEx(h, li2, nullptr, FILE_BEGIN);
                if (ReadFile(h, buf.data(), (DWORD)plen, &rd, nullptr) && rd == (DWORD)plen) {
                    if (plen > 16 && memcmp(&buf[4], "data", 4) == 0) {
                        uint32_t dlen = ReadBE32(buf.data());
                        size_t off = 16;
                        size_t avail = std::min((size_t)dlen, buf.size());
                        if (avail > off) {
                            if (memcmp(t, "covr", 4) == 0 && meta.rawArt.empty()) {
                                meta.rawArt.assign(buf.begin() + off, buf.begin() + avail);
                            } else if (t[0] == 0xA9 && memcmp(t + 1, "nam", 3) == 0) {
                                meta.title = Trim(std::string(reinterpret_cast<const char*>(&buf[off]), avail - off));
                            } else if (t[0] == 0xA9 && memcmp(t + 1, "ART", 3) == 0) {
                                meta.artist = Trim(std::string(reinterpret_cast<const char*>(&buf[off]), avail - off));
                            } else if (t[0] == 0xA9 && memcmp(t + 1, "alb", 3) == 0) {
                                meta.album = Trim(std::string(reinterpret_cast<const char*>(&buf[off]), avail - off));
                            }
                        }
                    }
                }
            }
        }
        pos = ae;
    }
}

inline void ReadMp4(const std::wstring& path, TrackMeta& meta) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER fsz = {};
    if (GetFileSizeEx(h, &fsz) && fsz.QuadPart > 16) {
        ScanMp4Atoms(h, 0, fsz.QuadPart, meta, 0);
    }
    CloseHandle(h);
}

inline bool ReadWholeFile(const std::wstring& path, std::vector<uint8_t>& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER fsz = {};
    if (!GetFileSizeEx(h, &fsz) || fsz.QuadPart <= 0 || fsz.QuadPart > 24 * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }
    out.resize((size_t)fsz.QuadPart);
    DWORD rd = 0;
    BOOL ok = ReadFile(h, out.data(), (DWORD)out.size(), &rd, nullptr);
    CloseHandle(h);
    return ok && rd == out.size();
}

// Decode any PNG/JPG/BMP memory buffer into square RGBA8 pixels using Windows Imaging Component (WIC)
inline bool DecodeImageToSquareRgba(const std::vector<uint8_t>& imgBytes, int targetSize, std::vector<uint8_t>& outRgba) {
    if (imgBytes.size() < 16 || targetSize <= 0) return false;
    HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool didInit = (coHr == S_OK || coHr == S_FALSE);

    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapClipper* clipper = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = false;

    do {
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) break;
        if (FAILED(factory->CreateStream(&stream))) break;
        if (FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(imgBytes.data()), (DWORD)imgBytes.size()))) break;
        if (FAILED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder))) break;
        if (FAILED(decoder->GetFrame(0, &frame))) break;

        UINT w = 0, h = 0;
        if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0) break;
        UINT side = std::min(w, h);
        WICRect crop = { (INT)((w - side) / 2), (INT)((h - side) / 2), (INT)side, (INT)side };

        if (FAILED(factory->CreateBitmapClipper(&clipper))) break;
        if (FAILED(clipper->Initialize(frame, &crop))) break;

        if (FAILED(factory->CreateBitmapScaler(&scaler))) break;
        if (FAILED(scaler->Initialize(clipper, (UINT)targetSize, (UINT)targetSize, WICBitmapInterpolationModeFant))) break;

        if (FAILED(factory->CreateFormatConverter(&conv))) break;
        if (FAILED(conv->Initialize(scaler, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) break;

        UINT stride = (UINT)(targetSize * 4);
        outRgba.resize((size_t)stride * (size_t)targetSize);
        if (SUCCEEDED(conv->CopyPixels(nullptr, stride, (UINT)outRgba.size(), outRgba.data()))) {
            ok = true;
        }
    } while (false);

    if (conv) conv->Release();
    if (scaler) scaler->Release();
    if (clipper) clipper->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (stream) stream->Release();
    if (factory) factory->Release();
    if (didInit) CoUninitialize();
    return ok;
}

inline void GenerateFallbackRgba(int size, std::vector<uint8_t>& outRgba) {
    outRgba.resize((size_t)size * (size_t)size * 4);
    float cx = size * 0.5f;
    float cy = size * 0.5f;
    float rMax = size * 0.36f;
    for (int y = 0; y < size; y++) {
        float fy = (float)y / (float)size;
        for (int x = 0; x < size; x++) {
            float dx = (float)x - cx;
            float dy = (float)y - cy;
            float dist = sqrtf(dx * dx + dy * dy);

            // Vice City gradient
            float r = 24.0f + fy * 195.0f;
            float g = 12.0f + (1.0f - fabsf(fy - 0.55f) * 2.0f) * 60.0f;
            float b = 60.0f + (1.0f - fy) * 100.0f;

            if (dist < rMax && dist > rMax * 0.14f) {
                r = 18.0f; g = 18.0f; b = 28.0f;
                if (dist > rMax - 3.0f) { r = 46.0f; g = 232.0f; b = 255.0f; }
                else if (dist < rMax * 0.38f) { r = 245.0f; g = 62.0f; b = 165.0f; }
            }
            size_t idx = ((size_t)y * (size_t)size + (size_t)x) * 4;
            outRgba[idx + 0] = (uint8_t)std::max(0.0f, std::min(255.0f, r));
            outRgba[idx + 1] = (uint8_t)std::max(0.0f, std::min(255.0f, g));
            outRgba[idx + 2] = (uint8_t)std::max(0.0f, std::min(255.0f, b));
            outRgba[idx + 3] = 255;
        }
    }
}

inline TrackMeta ExtractTrackMeta(const std::wstring& filePath, const std::wstring& rootFolder,
                                  const std::vector<uint8_t>& defaultRgba, int artSize, bool useFolderArt) {
    TrackMeta m;
    m.filePath = filePath;
    m.artSize = artSize;

    size_t slash = filePath.find_last_of(L"\\/");
    std::wstring fname = (slash != std::wstring::npos) ? filePath.substr(slash + 1) : filePath;
    std::wstring dir = (slash != std::wstring::npos) ? filePath.substr(0, slash) : L"";
    size_t dot = fname.find_last_of(L'.');
    std::wstring stem = (dot != std::wstring::npos) ? fname.substr(0, dot) : fname;
    std::wstring ext = (dot != std::wstring::npos) ? ToLowerWide(fname.substr(dot)) : L"";

    m.title = WideToUtf8(stem);
    size_t dash = m.title.find(" - ");
    if (dash != std::string::npos && dash > 0 && dash + 3 < m.title.size()) {
        m.artist = Trim(m.title.substr(0, dash));
        m.title = Trim(m.title.substr(dash + 3));
    }

    m.folderAlbum = "Singles";
    if (!rootFolder.empty() && dir.size() > rootFolder.size()) {
        std::wstring nr = rootFolder;
        while (!nr.empty() && (nr.back() == L'\\' || nr.back() == L'/')) nr.pop_back();
        if (dir.size() > nr.size() + 1 && _wcsnicmp(dir.c_str(), nr.c_str(), nr.size()) == 0) {
            m.folderAlbum = WideToUtf8(dir.substr(nr.size() + 1));
        }
    }

    if (ext == L".mp3") ReadId3v2(filePath, m);
    else if (ext == L".flac") ReadFlac(filePath, m);
    else if (ext == L".m4a" || ext == L".mp4" || ext == L".aac") ReadMp4(filePath, m);

    if (m.album.empty()) m.album = m.folderAlbum;

    if (m.rawArt.size() < 128 && useFolderArt && !dir.empty()) {
        static const wchar_t* kNames[] = {
            L"\\cover.jpg", L"\\cover.jpeg", L"\\cover.png",
            L"\\folder.jpg", L"\\folder.jpeg", L"\\folder.png",
            L"\\album.jpg", L"\\album.jpeg", L"\\album.png"
        };
        for (const wchar_t* nm : kNames) {
            std::wstring cand = dir + nm;
            if (ReadWholeFile(cand, m.rawArt) && m.rawArt.size() >= 128) break;
        }
    }

    if (m.rawArt.size() >= 128 && DecodeImageToSquareRgba(m.rawArt, artSize, m.rgbaPixels)) {
        m.hasEmbeddedArt = true;
    } else {
        m.hasEmbeddedArt = false;
        m.rgbaPixels = defaultRgba;
    }
    return m;
}

inline void ScanFolderRecursive(const std::wstring& dir, std::vector<std::wstring>& outFiles) {
    WIN32_FIND_DATAW fd = {};
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        std::wstring full = dir + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            ScanFolderRecursive(full, outFiles);
        } else {
            size_t dot = full.find_last_of(L'.');
            if (dot != std::wstring::npos) {
                std::wstring ext = ToLowerWide(full.substr(dot));
                if (ext == L".mp3" || ext == L".flac" || ext == L".m4a" ||
                    ext == L".aac" || ext == L".wav" || ext == L".wma") {
                    outFiles.push_back(full);
                }
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

inline bool SaveRgbaAsPng(const std::wstring& path, int size, const std::vector<uint8_t>& rgba) {
    if (static_cast<int>(rgba.size()) != size * size * 4) return false;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWICImagingFactory* factory = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr) || !factory) { if (SUCCEEDED(hrInit)) CoUninitialize(); return false; }

    bool ok = false;
    IWICStream* stream = nullptr;
    if (SUCCEEDED(factory->CreateStream(&stream)) && stream &&
        SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) {
        IWICBitmapEncoder* enc = nullptr;
        if (SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) && enc &&
            SUCCEEDED(enc->Initialize(stream, WICBitmapEncoderNoCache))) {
            IWICBitmapFrameEncode* frame = nullptr;
            if (SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && frame &&
                SUCCEEDED(frame->Initialize(nullptr))) {
                frame->SetSize(static_cast<UINT>(size), static_cast<UINT>(size));
                WICPixelFormatGUID pf = GUID_WICPixelFormat32bppRGBA;
                frame->SetPixelFormat(&pf);
                // Convert RGBA -> BGRA if encoder picked BGRA
                std::vector<uint8_t> tmp(rgba);
                if (IsEqualGUID(pf, GUID_WICPixelFormat32bppBGRA)) {
                    for (size_t i = 0; i + 3 < tmp.size(); i += 4) std::swap(tmp[i], tmp[i + 2]);
                }
                if (SUCCEEDED(frame->WritePixels(static_cast<UINT>(size), static_cast<UINT>(size * 4),
                                                 static_cast<UINT>(tmp.size()), tmp.data())) &&
                    SUCCEEDED(frame->Commit()) &&
                    SUCCEEDED(enc->Commit())) {
                    ok = true;
                }
            }
            if (frame) frame->Release();
        }
        if (enc) enc->Release();
    }
    if (stream) stream->Release();
    factory->Release();
    if (SUCCEEDED(hrInit)) CoUninitialize();
    return ok;
}

inline bool TryLoadFolderCover(const std::wstring& dir, int artSize, std::vector<uint8_t>& outRgba) {
    static const wchar_t* kCoverNames[] = {
        L"\\cover.png", L"\\cover.jpg", L"\\cover.jpeg", L"\\cover.webp",
        L"\\folder.png", L"\\folder.jpg", L"\\folder.jpeg",
        L"\\album.png", L"\\album.jpg", L"\\album.jpeg"
    };
    std::vector<uint8_t> covBytes;
    for (const wchar_t* nm : kCoverNames) {
        if (ReadWholeFile(dir + nm, covBytes) && covBytes.size() >= 128 &&
            DecodeImageToSquareRgba(covBytes, artSize, outRgba)) {
            return true;
        }
    }
    return false;
}

inline std::vector<std::wstring> ListSubdirectoriesSorted(const std::wstring& root) {
    std::vector<std::wstring> subdirs;
    WIN32_FIND_DATAW fd = {};
    HANDLE h = FindFirstFileW((root + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return subdirs;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            subdirs.push_back(root + L"\\" + fd.cFileName);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(subdirs.begin(), subdirs.end());
    return subdirs;
}

struct AlbumInfo {
    std::string  name;          // UTF-8 folder name
    std::wstring folderPath;
    std::vector<uint8_t> rgbaPixels; // 256x256 RGBA8
    bool         hasCustomCover = false;
    std::vector<TrackMeta> tracks;
};

inline std::vector<AlbumInfo> ScanAlbums(const std::wstring& albumRoot, const std::vector<uint8_t>& defaultRgba, int artSize) {
    std::vector<AlbumInfo> albums;
    for (const auto& dir : ListSubdirectoriesSorted(albumRoot)) {
        std::vector<std::wstring> files;
        ScanFolderRecursive(dir, files);
        if (files.empty()) continue;
        std::sort(files.begin(), files.end());

        AlbumInfo alb;
        alb.folderPath = dir;
        size_t sl = dir.find_last_of(L"\\/");
        alb.name = WideToUtf8(sl != std::wstring::npos ? dir.substr(sl + 1) : dir);
        alb.hasCustomCover = TryLoadFolderCover(dir, artSize, alb.rgbaPixels);

        for (const auto& fp : files) {
            TrackMeta tm = ExtractTrackMeta(fp, dir, defaultRgba, artSize, true);
            if (!alb.hasCustomCover && tm.hasEmbeddedArt) {
                alb.rgbaPixels = tm.rgbaPixels;
                alb.hasCustomCover = true;
            }
            alb.tracks.push_back(std::move(tm));
        }
        if (!alb.hasCustomCover) alb.rgbaPixels = defaultRgba;
        albums.push_back(std::move(alb));
    }
    return albums;
}

struct RadioChannelInfo {
    std::string  name;          // UTF-8 subfolder name
    std::wstring folderPath;
    std::vector<uint8_t> fixedCoverRgba; // non-empty if cover.* exists in channel folder
    bool         hasFixedCover = false;
    std::vector<TrackMeta> tracks;
    uint64_t     totalDurationMs = 0;
    uint64_t     phaseOffsetMs = 0;
    int64_t      manualOffsetMs = 0;
};

// Scans RADIO subdirectories ONLY (loose files directly under radioRoot are ignored).
// If cover.* exists inside a channel subfolder -> fixed channel cover; otherwise per-track embedded art -> defaultRgba.
inline std::vector<RadioChannelInfo> ScanRadioChannels(const std::wstring& radioRoot, const std::vector<uint8_t>& defaultRgba, int artSize) {
    std::vector<RadioChannelInfo> channels;
    for (const auto& dir : ListSubdirectoriesSorted(radioRoot)) {
        std::vector<std::wstring> files;
        ScanFolderRecursive(dir, files);
        if (files.empty()) continue;
        std::sort(files.begin(), files.end());

        RadioChannelInfo ch;
        ch.folderPath = dir;
        size_t sl = dir.find_last_of(L"\\/");
        ch.name = WideToUtf8(sl != std::wstring::npos ? dir.substr(sl + 1) : dir);
        ch.hasFixedCover = TryLoadFolderCover(dir, artSize, ch.fixedCoverRgba);

        for (const auto& fp : files) {
            TrackMeta tm = ExtractTrackMeta(fp, dir, defaultRgba, artSize, false);
            ch.tracks.push_back(std::move(tm));
        }
        channels.push_back(std::move(ch));
    }
    return channels;
}

} // namespace lr
