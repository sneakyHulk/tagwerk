#include "../providers.h"

#import <Foundation/Foundation.h>
#import <Security/Security.h>

namespace tagwerk::provider
{
    namespace
    {
        NSString* text(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

        // Eintrag im Schlüsselbund
        NSMutableDictionary* item(const std::string& key)
        {
            return [@{(id)kSecClass : (id)kSecClassGenericPassword,
                      (id)kSecAttrService : @"Tagwerk Abgleich",
                      (id)kSecAttrAccount : text(key)} mutableCopy];
        }
    }

    bool saveSecret(const std::string& key, const std::string& secret)
    {
        SecItemDelete((__bridge CFDictionaryRef)item(key));
        NSMutableDictionary* add = item(key);
        add[(id)kSecValueData] = [text(secret) dataUsingEncoding:NSUTF8StringEncoding];
        return SecItemAdd((__bridge CFDictionaryRef)add, nullptr) == errSecSuccess;
    }

    std::optional<std::string> loadSecret(const std::string& key)
    {
        NSMutableDictionary* query = item(key);
        query[(id)kSecReturnData] = @YES;
        CFTypeRef found = nullptr;
        if (SecItemCopyMatching((__bridge CFDictionaryRef)query, &found) != errSecSuccess)
            return std::nullopt;
        NSData* data = CFBridgingRelease(found);
        return std::string(static_cast<const char*>(data.bytes), data.length);
    }

    void removeSecret(const std::string& key) { SecItemDelete((__bridge CFDictionaryRef)item(key)); }
}
