#include "../providers.h"

#import <AppKit/AppKit.h>

namespace fett::provider
{
    namespace
    {
        NSString* text(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }
    }

    std::string device() { return "Fett auf dem Mac"; }

    void openBrowser(const std::string& url)
    {
        if (NSURL* u = [NSURL URLWithString:text(url)])
            [NSWorkspace.sharedWorkspace openURL:u];
    }
}
