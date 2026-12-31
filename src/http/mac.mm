#include "http.h"

#import <Foundation/Foundation.h>

// Folgt keiner Umleitung, sonst könnte die Anmeldung bei einem anderen Server landen.
@interface TagwerkOhneUmleitung : NSObject <NSURLSessionTaskDelegate>
@end
@implementation TagwerkOhneUmleitung
- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task willPerformHTTPRedirection:(NSHTTPURLResponse*)response newRequest:(NSURLRequest*)request completionHandler:(void (^)(NSURLRequest*))handler {
	handler(nil);
}
@end

namespace tagwerk {
	namespace {
		NSString* text(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

		NSURLSession* session() {
			static NSURLSession* const s = [] {
				NSURLSessionConfiguration* c = NSURLSessionConfiguration.ephemeralSessionConfiguration;  // nichts auf der Platte
				c.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
				c.HTTPShouldSetCookies = NO;
				c.timeoutIntervalForRequest = 20;
				c.timeoutIntervalForResource = 120;
				return [NSURLSession sessionWithConfiguration:c delegate:[TagwerkOhneUmleitung new] delegateQueue:nil];
			}();
			return s;
		}

		HttpAnswer send(const HttpRequest& r, const std::atomic<bool>& cancel) {
			@autoreleasepool {
				NSURL* url = [NSURL URLWithString:text(r.url)];
				if (!url) return {0, "", "", "Adresse ungültig"};
				NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:url];
				request.HTTPMethod = text(r.method);
				const bool follow = r.follow && r.user.empty();  // mit Passwort nie zu einem anderen Server
				if (follow) request.timeoutInterval = 10;
				[request setValue:@"Tagwerk" forHTTPHeaderField:@"User-Agent"];
				for (const auto& [name, value] : r.headers) [request setValue:text(value) forHTTPHeaderField:text(name)];
				if (!r.user.empty()) {
					NSData* login = [text(r.user + ":" + r.password) dataUsingEncoding:NSUTF8StringEncoding];
					[request setValue:[@"Basic " stringByAppendingString:[login base64EncodedStringWithOptions:0]] forHTTPHeaderField:@"Authorization"];
				}
				if (!r.body.empty() || r.method == "PUT") request.HTTPBody = [NSData dataWithBytes:r.body.data() length:r.body.size()];

				auto answer = std::make_shared<HttpAnswer>();
				dispatch_semaphore_t done = dispatch_semaphore_create(0);
				NSURLSessionDataTask* task = [(follow ? NSURLSession.sharedSession : session()) dataTaskWithRequest:request
				                                                                                  completionHandler:^(NSData* data, NSURLResponse* response, NSError* error) {
					                                                                                if (error)
						                                                                                answer->error = error.localizedDescription.UTF8String ?: "";
					                                                                                else if ([response isKindOfClass:NSHTTPURLResponse.class]) {
						                                                                                NSHTTPURLResponse* http = static_cast<NSHTTPURLResponse*>(response);
						                                                                                answer->status = int(http.statusCode);
						                                                                                NSString* etag = [http valueForHTTPHeaderField:@"OC-ETag"] ?: [http valueForHTTPHeaderField:@"ETag"];
						                                                                                answer->etag = etag.UTF8String ?: "";
						                                                                                if (data && data.length <= 50'000'000)
							                                                                                answer->body.assign(static_cast<const char*>(data.bytes), data.length);
						                                                                                else if (data)
							                                                                                *answer = {0, "", "", "Datei zu groß"};
					                                                                                }
					                                                                                dispatch_semaphore_signal(done);
				                                                                                  }];
				[task resume];
				while (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC)) != 0)
					if (cancel) [task cancel];  // meldet sich danach mit einem Fehler
				return *answer;
			}
		}
	}  // namespace

	Http createHttp() { return send; }
}  // namespace tagwerk
