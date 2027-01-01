#include <cstdio>
#include <algorithm>
#include <cmath>
#include "metadata.h"
#include "audio_decoder.h"

int wmain(int argc, wchar_t** argv) {
    std::wstring radioRoot = (argc >= 2) ? argv[1]
        : L".\\Hormoz Wave";
    std::vector<uint8_t> defRgba;
    lr::GenerateFallbackRgba(256, defRgba);

    auto channels = lr::ScanRadioChannels(radioRoot, defRgba, 256);
    printf("Found %zu radio channels in %s\n", channels.size(), lr::WideToUtf8(radioRoot).c_str());

    for (size_t c = 0; c < channels.size(); c++) {
        auto& ch = channels[c];
        printf("[CH %zu] name='%s' | cover=%s | tracks=%zu\n",
               c + 1, ch.name.c_str(), ch.hasFixedCover ? "FIXED" : "PER-TRACK/DEFAULT", ch.tracks.size());
        for (size_t i = 0; i < ch.tracks.size(); i++) {
            auto& m = ch.tracks[i];
            m.durationMs = lr::ProbeTrackDurationMs(m.filePath);
            if (i < 3 || i + 1 == ch.tracks.size()) {
                printf("  [%zu] %s - %s | dur=%llu s | art=%s\n",
                       i + 1, m.artist.c_str(), m.title.c_str(),
                       (unsigned long long)(m.durationMs / 1000ULL),
                       m.hasEmbeddedArt ? "EMBEDDED" : "DEFAULT");
            }
            if (c == 0 && i == 0) {
                lr::MfAudioDecoder dec;
                if (dec.Open(m.filePath)) {
                    dec.SeekMs(m.durationMs / 2);
                    float pcm[4800 * 2] = {};
                    size_t got = dec.ReadFrames(pcm, 4800);
                    double peak = 0.0;
                    for (size_t k = 0; k < got * 2; k++) {
                        double v = fabs((double)pcm[k]);
                        if (v > peak) peak = v;
                    }
                    printf("  MF DECODER+SEEK TEST: decoded %zu frames @ mid-track, peak=%.4f\n", got, peak);
                    dec.Close();
                } else {
                    printf("  MF DECODER TEST: FAILED!\n");
                }
            }
        }
    }
    return 0;
}
