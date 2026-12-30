#include "../providers.h"
#include "download.h"
#include "log.h"

#include <aaudio/AAudio.h>

#include <atomic>
#include <cmath>
#include <numbers>

namespace tagwerk::provider
{
    namespace
    {
        struct Note
        {
            float hertz, seconds;
        };

        std::vector<Note> notes(Sound sound)
        {
            switch (sound)
            {
            case Sound::Go: return {{880, .35f}};
            case Sound::Switch: return {{660, .12f}, {880, .16f}};
            case Sound::Pause: return {{523, .18f}, {392, .3f}};
            case Sound::Count: return {{660, .09f}};
            case Sound::Done: return {{523, .14f}, {659, .14f}, {784, .14f}, {1047, .4f}};
            }
            return {};
        }

        void play(const std::vector<Note>& list)
        {
            constexpr int kRate = 48000;
            std::vector<float> wave;
            for (const Note& n : list)
            {
                const int count = int(n.seconds * kRate);
                for (int i = 0; i < count; ++i)
                {
                    const float t = float(i) / kRate;
                    const float volume = std::min({1.f, t / .005f, float(count - i) / (.03f * kRate)}) * std::exp(-t * 4);
                    wave.push_back(.6f * volume * std::sin(2 * std::numbers::pi_v<float> * n.hertz * t));
                }
            }
            wave.resize(wave.size() + kRate / 10); // Stille, damit das Ende nicht abgeschnitten wird

            AAudioStreamBuilder* builder = nullptr;
            AAudioStream* stream = nullptr;
            if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK)
                return;
            AAudioStreamBuilder_setSampleRate(builder, kRate);
            AAudioStreamBuilder_setChannelCount(builder, 1);
            AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
            AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_MEDIA); // auch bei stummgeschaltetem Klingelton hörbar
            const aaudio_result_t opened = AAudioStreamBuilder_openStream(builder, &stream);
            AAudioStreamBuilder_delete(builder);
            if (opened != AAUDIO_OK)
                return logLine(std::string("Ton geht nicht: ") + AAudio_convertResultToText(opened));
            if (AAudioStream_requestStart(stream) == AAUDIO_OK)
            {
                int done = 0;
                while (done < int(wave.size()))
                {
                    const int n = AAudioStream_write(stream, &wave[size_t(done)], int(wave.size()) - done, 1'000'000'000);
                    if (n <= 0)
                        break;
                    done += n;
                }
                AAudioStream_requestStop(stream);
                aaudio_stream_state_t state = AAUDIO_STREAM_STATE_UNINITIALIZED;
                AAudioStream_waitForStateChange(stream, AAUDIO_STREAM_STATE_STOPPING, &state, 500'000'000);
            }
            AAudioStream_close(stream);
        }
    }

    bool playSound(Sound sound)
    {
        runBeside([list = notes(sound)] { play(list); });
        return true;
    }
}
