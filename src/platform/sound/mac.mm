#include "../providers.h"

#import <AppKit/AppKit.h>

namespace tagwerk::provider
{
    bool playSound(Sound sound)
    {
        static NSArray<NSString*>* const names = @[ @"Glass", @"Pop", @"Submarine", @"Tink", @"Hero" ]; // Reihenfolge wie Sound
        NSSound* s = [NSSound soundNamed:names[NSUInteger(sound)]];
        [s stop]; // falls er noch läuft
        return s && [s play];
    }
}
