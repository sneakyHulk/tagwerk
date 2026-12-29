#pragma once

namespace fett
{
    enum class Sound
    {
        Go,     // Satz fängt an
        Switch, // Seite wechseln
        Pause,  // Satz fertig, Pause
        Count,  // letzte drei Sekunden vor dem Satz
        Done    // Session geschafft
    };
}
