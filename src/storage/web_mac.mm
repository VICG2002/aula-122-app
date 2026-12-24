#include "web.h"

#include <QMutex>

#import <Foundation/Foundation.h>

namespace {
QMutex s_lock;
std::function<QByteArray(const QString&)> s_answer;
std::function<QByteArray(const QString&, const QByteArray&)> s_receiver;

/** La petición. Con _body, lo manda; sin él, solo lee. */
QByteArray ask(const QString& _url, const QByteArray* _body, qint64 _most)
{
    if (!_url.startsWith(QLatin1String("https://"))) {
        return {};
    }
    QByteArray result;
    @autoreleasepool {
        NSURL* url = [NSURL URLWithString:_url.toNSString()];
        if (!url) {
            return {};
        }
        NSURLSessionConfiguration* setup = NSURLSessionConfiguration.ephemeralSessionConfiguration;
        setup.timeoutIntervalForRequest = 8;
        setup.timeoutIntervalForResource = 20;
        setup.HTTPShouldSetCookies = NO;
        setup.HTTPAdditionalHeaders = @{ @"User-Agent" : @"Mozilla/5.0 (Macintosh)", @"Accept-Language" : @"es-MX,es;q=0.9" };
        NSURLSession* session = [NSURLSession sessionWithConfiguration:setup];
        NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:url];
        if (_body) {
            request.HTTPMethod = @"POST";
            request.HTTPBody = _body->toNSData();
            [request setValue:@"application/json; charset=utf-8" forHTTPHeaderField:@"Content-Type"];
        }
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        __block NSData* got = nil;
        NSURLSessionDataTask* task = [session dataTaskWithRequest:request
                                                completionHandler:^(NSData* _data, NSURLResponse* _response, NSError* _error) {
                                                const auto http = [_response isKindOfClass:NSHTTPURLResponse.class]
                                                    ? static_cast<NSHTTPURLResponse*>(_response).statusCode : 0;
                                                if (!_error && http == 200) {
                                                    got = [_data retain];
                                                }
                                                dispatch_semaphore_signal(done);
                                            }];
        [task resume];
        dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER); // el tiempo lo limita la sesión
        [session finishTasksAndInvalidate];
        if (got && qint64(got.length) <= _most) {
            result = QByteArray::fromNSData(got);
        }
        [got release];
        dispatch_release(done);
    }
    return result;
}

} // namespace

namespace Web {

QByteArray get(const QString& _url, qint64 _most)
{
    {
        QMutexLocker lock(&s_lock);
        if (const auto answer = s_answer) {
            lock.unlock();
            return answer(_url);
        }
    }
    return ask(_url, nullptr, _most);
}

QByteArray post(const QString& _url, const QByteArray& _json)
{
    {
        QMutexLocker lock(&s_lock);
        if (const auto receiver = s_receiver) {
            lock.unlock();
            return receiver(_url, _json);
        }
    }
    return ask(_url, &_json, 64 * 1024);
}

void pretendToReceive(const std::function<QByteArray(const QString&, const QByteArray&)>& _receiver)
{
    QMutexLocker lock(&s_lock);
    s_receiver = _receiver;
}

void pretend(const std::function<QByteArray(const QString&)>& _answer)
{
    QMutexLocker lock(&s_lock);
    s_answer = _answer;
}

} // namespace Web
