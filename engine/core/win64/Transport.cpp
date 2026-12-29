#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <windows.h>
#include "engine/core/util/Digest.h"
#include "engine/core/util/MD5.h"
#include "engine/core/streaming/Manifests.h"
#include "engine/core/streaming/Streaming.h"
#include "engine/core/debug/ErrorStack.h"
#include "engine/core/files/File.h"
#include "engine/core/debug/Log.h"
#include "engine/core/text/String.h"
#include "engine/core/system/Time.h"
#include "engine/core/text/URL.h"
#include "engine/core/system/Using.h"

static Toundra::Using::Use s_useFile("Toundra::File");

static bool s_transportShouldBlock = true;

static double s_throttleScale = 0.0085;

static uint32_t s_transportTimeout = 10000;

static std::string s_cookieName;

static std::string s_cookieValue;

static int64_t s_throttleBias;

static int64_t s_throttleDebt;

int32_t Toundra::Streaming::Transport::AdjustRange(int64_t* start, int64_t* end, int32_t md5Size, int64_t fileSize) {
    int64_t alignedStart = *start - *start % md5Size;
    int64_t alignedEnd = md5Size + *end - (md5Size + *end) % md5Size - 1;
    int64_t firstChunk = alignedStart / md5Size;
    int64_t lastChunk = (alignedEnd + 1) / md5Size - 1;

    if (alignedEnd > fileSize) {
        alignedEnd = fileSize - 1;
    }

    int32_t skip = static_cast<int32_t>(32 * firstChunk);
    int64_t original = *start;
    *start = skip + alignedStart;
    *end = alignedEnd + 32 * (lastChunk + 1);

    return static_cast<int32_t>(skip + original - *start);
}

void Toundra::Streaming::TransportHttpCallback::Completed(Toundra::URL::DownloadCallback::Status status) {
    this->m_status = status;

    switch (status) {
        case Toundra::URL::DownloadCallback::DOWNLOAD_SUCCESS:
        case Toundra::URL::DownloadCallback::DOWNLOAD_STOPPED:
            this->m_success = true;
            break;

        case Toundra::URL::DownloadCallback::DOWNLOAD_FAILED:
        case Toundra::URL::DownloadCallback::DOWNLOAD_TIMEOUT:
        case Toundra::URL::DownloadCallback::DOWNLOAD_NOT_FOUND:
        case Toundra::URL::DownloadCallback::DOWNLOAD_NOT_MODIFIED:
        case Toundra::URL::DownloadCallback::DOWNLOAD_ABORTED:
        case Toundra::URL::DownloadCallback::DOWNLOAD_FORBIDDEN:
        case Toundra::URL::DownloadCallback::DOWNLOAD_NAME_NOT_RESOLVED:
        case Toundra::URL::DownloadCallback::DOWNLOAD_CANNOT_CONNECT:
        case Toundra::URL::DownloadCallback::DOWNLOAD_BAD_REQUEST:
        case Toundra::URL::DownloadCallback::DOWNLOAD_UNKNOWN_ERROR:
            this->m_success = false;
            break;
    }

    SetEvent(this->m_event);
}

void Toundra::Streaming::Transport::THROTTLE::Wait() {
    int64_t delta = s_throttleBias + this->m_start + static_cast<int64_t>(this->m_bytes * s_throttleScale) - Toundra::Time::GetTimestamp();
    s_throttleDebt += delta;

    if (s_throttleDebt < 0 || s_throttleDebt <= 1000000) {
        return;
    }

    do {
        Toundra::Time::Timestamp start = Toundra::Time::GetTimestamp();
        int64_t milliseconds = s_throttleDebt / 1000000;
        int32_t sleep = milliseconds <= 100 ? static_cast<int32_t>(milliseconds) : 100;

        if (sleep > 0) {
            Sleep(sleep);
        }

        s_throttleDebt += start - Toundra::Time::GetTimestamp();
    } while (s_throttleDebt > 1000000);
}

Toundra::Streaming::TransportHttpCallback::~TransportHttpCallback() {
    CloseHandle(this->m_event);
}

int32_t Toundra::Streaming::TransportHttpCallback::GetTimeout() {
    return this->m_timeout;
}

Toundra::URL::DownloadCallback::ByteRange Toundra::Streaming::TransportHttpCallback::GetByteRange() {
    ByteRange range;
    range.m_start = this->m_rangeStart;
    range.m_end = this->m_rangeEnd;
    return range;
}

bool Toundra::Streaming::TransportHttpCallback::ShouldBlock() {
    return s_transportShouldBlock;
}

void Toundra::Streaming::TransportHttpCallback::SetByteRange(int64_t start, int64_t end) {
    this->m_rangeStart = start;
    this->m_rangeEnd = end;
}

void Toundra::Streaming::TransportHttpCallback::SetTimeOutValue(uint32_t timeout) {
    this->m_timeout = timeout;
}

bool Toundra::Streaming::TransportHttpCallback::Stop() {
    return this->m_stop;
}

Toundra::URL::DownloadCallback::Cookie Toundra::Streaming::TransportHttpCallback::GetCookie() {
    Cookie cookie;
    cookie.m_name = this->m_cookieName.c_str();
    cookie.m_value = this->m_cookieValue.c_str();
    return cookie;
}

bool Toundra::Streaming::Transport::ReadFile(Manifests::TransportItem* transport, std::string url, int32_t maxRetry, void* data, int64_t fileSize, int64_t offset, int32_t size) {
    Toundra::File::StreamRecord* file;

    if (!Toundra::File::Open(url.c_str() + 7, 4101, file)) {
        return false;
    }

    int32_t count = size;

    if (Toundra::File::Read(file, data, offset, &count) && count == size) {
        Toundra::File::Close(file);
        return true;
    }

    Toundra::File::Close(file);
    return false;
}

Toundra::Streaming::TransportHttpCallback::TransportHttpCallback(uint32_t size) {
    this->m_cookieName.erase(this->m_cookieName.begin(), this->m_cookieName.end());
    this->m_cookieValue.erase(this->m_cookieValue.begin(), this->m_cookieValue.end());
    this->m_data.reserve(size);
    this->m_data.erase(this->m_data.begin(), this->m_data.end());
    this->m_received = 0;
    this->m_rangeStart = 0;
    this->m_rangeEnd = 0;
    this->m_timeout = s_transportTimeout;
    this->m_stop = false;
    this->m_success = false;
    this->m_event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
}

void Toundra::Streaming::TransportHttpCallback::SetCookie(const char* name, const char* value) {
    this->m_cookieName.assign(name, strlen(name));
    this->m_cookieValue.assign(value, strlen(value));
}

bool Toundra::Streaming::TransportHttpCallback::ReceivedData(const void* data, int32_t size) {
    if (this->m_received >= this->m_rangeEnd - this->m_rangeStart + 1) {
        this->m_stop = true;
    }

    if (size <= 0) {
        return true;
    }

    int64_t left = this->m_rangeEnd - this->m_rangeStart - this->m_received + 1;
    int32_t take = size >= left ? static_cast<int32_t>(left) : size;

    this->m_data.append(static_cast<const char*>(data), take);
    this->m_received += take;

    if (take != size) {
        this->m_stop = true;
    }

    return true;
}

Toundra::Streaming::URL_INFO::URL_INFO(std::string url, int64_t start, int64_t end, int32_t size) {
    this->m_start = start;
    this->m_end = end;
    this->m_size = size;
    this->m_url = url;
}

bool Toundra::Streaming::Transport::MD5_Data(std::string* out, std::string* data, int32_t md5Size, int64_t start, int64_t end) {
    bool result = false;

    std::string chunk;
    chunk.reserve(static_cast<uint32_t>(end - start + 1));

    out->reserve(data->size());
    out->erase(out->begin(), out->end());

    std::string hash;
    hash.reserve(32);

    uint32_t position = 0;
    uint32_t consumed = 0;

    if (data->size()) {
        uint32_t hashOffset = 0;
        uint32_t blockEnd = md5Size;

        for (;;) {
            chunk.erase(chunk.begin(), chunk.end());

            uint32_t length = md5Size;
            uint32_t next = position + md5Size + 32;

            if (next > data->size()) {
                length = data->size() - position - 32;
            }

            chunk = data->substr(position, length);
            consumed += length + 32;
            out->append(chunk);

            hash.erase(hash.begin(), hash.end());

            uint32_t hashPosition = blockEnd + hashOffset;

            if (blockEnd + hashOffset + 32 > data->size()) {
                hashPosition = data->size() - 32;
            }

            Toundra::Util::Digest<16> expected;
            expected.FromHexString(data->substr(hashPosition, 32).c_str());

            Toundra::Util::MD5 md5;
            md5.Process(chunk.c_str(), chunk.size());

            Toundra::Util::Digest<16> actual;
            md5.Finish(actual.m_data);

            result = actual == expected;

            if (!result) {
                break;
            }

            blockEnd += md5Size;
            hashOffset += 32;
            position = next;

            if (consumed >= data->size()) {
                break;
            }
        }
    }

    return result;
}

void Toundra::Streaming::Transport::GetSplitFileURL(const std::string& url, int64_t start, int64_t end, int32_t skip, int32_t splitSize, int32_t md5Size, int32_t size, std::vector<URL_INFO>* urls) {
    if (md5Size) {
        splitSize += 32 * (splitSize / md5Size);
    }

    int64_t first = start / splitSize;
    int64_t firstOffset = start % splitSize;
    int64_t last = (end - 1) / splitSize;
    int32_t previous = 0;

    if (first != last) {
        Toundra::Log::Printf(3, "Logs/Profiling_MPQSplit.log", "Got split %s, %d-d\n", url.c_str(), start, end);
    }

    if (first > last) {
        return;
    }

    int64_t lastOffset = end % splitSize;

    for (int64_t chunk = first; chunk <= last; chunk++) {
        int64_t chunkStart = chunk == first ? firstOffset : 0;
        int64_t chunkEnd = lastOffset;

        if (lastOffset < chunkStart) {
            chunkEnd = splitSize - 1;
        }

        int64_t length = chunkEnd - chunkStart + 1;
        int32_t blocks = static_cast<int32_t>(length / (md5Size + 32));

        if (length % (md5Size + 32)) {
            blocks++;
        }

        int32_t chunkSize;

        if (chunk == first) {
            chunkSize = static_cast<int32_t>(chunkEnd - 32 * blocks - chunkStart - skip + 1);
        } else {
            chunkSize = size - previous;
        }

        previous = chunkSize;

        char number[260];
        sprintf(number, "%d", static_cast<int32_t>(chunk));

        std::string chunkUrl = url;
        chunkUrl.append(".", 1);
        chunkUrl.append(number, strlen(number));

        urls->push_back(URL_INFO(std::string(chunkUrl), chunkStart, chunkEnd, chunkSize));
    }
}

bool Toundra::Streaming::Transport::ReadHttp(Manifests::TransportItem* transport, std::string url, int32_t maxRetry, void* data, int64_t fileSize, int64_t offset, int32_t size) {
    int32_t error = 0;

    TransportHttpCallback* callback = new TransportHttpCallback(size);

    std::string baseUrl = url;
    int64_t start = offset;
    int64_t end = offset + size - 1;
    int32_t skip = 0;
    std::vector<URL_INFO> urls;

    if (transport) {
        skip = AdjustRange(&start, &end, transport->m_md5Size, fileSize);

        if (skip) {
            printf("offset is %d\n", skip);
        }

        if (transport->m_splitSize > 0) {
            GetSplitFileURL(baseUrl, start, end, skip, transport->m_splitSize, transport->m_md5Size, size, &urls);
        }
    } else {
        urls.push_back(URL_INFO(std::string(baseUrl), offset, offset + size - 1, size));
    }

    bool result = false;
    int32_t copied = 0;

    for (uint32_t i = 0; i < urls.size(); i++) {
        result = false;

        std::string current = urls[i].m_url;
        int64_t rangeStart = urls[i].m_start;
        int64_t rangeEnd = urls[i].m_end;
        int32_t rangeSize = urls[i].m_size;

        callback->m_data.erase(callback->m_data.begin(), callback->m_data.end());
        callback->m_received = 0;
        callback->m_stop = false;
        callback->m_success = false;
        callback->SetByteRange(rangeStart, rangeEnd);

        if (s_cookieName.size() && s_cookieValue.size()) {
            callback->SetCookie(s_cookieName.c_str(), s_cookieValue.c_str());
        }

        std::string checked;

        for (int32_t attempt = 0; attempt < maxRetry; attempt++) {
            if (attempt) {
                s_statRetries++;
            }

            result = Toundra::URL::DownloadURL(current.c_str(), callback);

            if (!result) {
                error = 1;
                Sleep(10);
            } else {
                WaitForSingleObject(callback->m_event, INFINITE);
                result = callback->m_success;

                if (!result) {
                    error = 3;
                    Sleep(10);
                } else if (rangeEnd - rangeStart + 1 != callback->m_data.size()) {
                    result = false;
                    error = 2;
                } else {
                    result = true;

                    if (transport) {
                        result = MD5_Data(&checked, &callback->m_data, transport->m_md5Size, rangeStart, rangeEnd);

                        if (!result) {
                            error = 4;
                        }
                    }
                }
            }

            if (result) {
                break;
            }

            callback->m_data.erase(callback->m_data.begin(), callback->m_data.end());
            callback->m_received = 0;
            callback->m_stop = false;
            callback->m_success = false;

            if (callback->m_status == Toundra::URL::DownloadCallback::DOWNLOAD_TIMEOUT) {
                callback->SetTimeOutValue(2 * callback->GetTimeout());
            }
        }

        if (!result) {
            continue;
        }

        if (transport) {
            memmove(static_cast<uint8_t*>(data) + copied, checked.c_str() + skip, rangeSize);
        } else {
            memmove(data, callback->m_data.c_str(), size);
        }

        copied += rangeSize;
    }

    if (result && copied != size) {
        error = 5;
        result = false;
    }

    if (!result) {
        const char* message;

        switch (error) {
            case 1:
                message = "DownloadURL failed with no error";
                break;

            case 2:
                message = "Downloaded smaller than expected";
                break;

            case 3:
                if (callback->m_status == Toundra::URL::DownloadCallback::DOWNLOAD_TIMEOUT) {
                    message = "DownloadURL failed - Timed out";
                } else if (callback->m_status == Toundra::URL::DownloadCallback::DOWNLOAD_NOT_FOUND) {
                    message = "DownloadURL failed - File not found";
                } else {
                    message = "DownloadURL failed";
                }

                break;

            case 4:
                message = "MD5 check failed";
                break;

            case 5:
                message = "Copied smaller than expected";
                break;

            default:
                message = "Unknown error";
                break;
        }

        Toundra::Log::Printf(3, "Logs/Streaming_Error.log", "%d - %s - %s\n", callback->m_status, message, url.c_str());

        Toundra::String::QuickFormat<1024> text("%s - %s", message, url.c_str());
        System_File::FileError& fileError = System_File::s_error;
        Toundra::Debug::ErrorStackRecord* stack = Toundra::Debug::AddErrorToStack(fileError.m_errorStack, callback->m_status, text.m_buffer, 21);

        if (stack) {
            System_File::FileError& current = System_File::s_error;

            if (current.m_errorStack != stack) {
                Toundra::Debug::FreeErrorStack(current.m_errorStack);
            }

            current.m_errorStack = stack;
        }
    }

    if (callback) {
        delete callback;
    }

    return result;
}

bool Toundra::Streaming::Transport::Read(Manifests::TransportItem* transport, std::string url, int32_t maxRetry, void* data, int64_t fileSize, int64_t offset, int32_t size) {
    struct Handler {
        const char* m_prefix;
        bool (*m_read)(Manifests::TransportItem*, std::string, int32_t, void*, int64_t, int64_t, int32_t);
    };

    Handler handlers[3] = {
        { "file://", ReadFile },
        { "http://", ReadHttp },
        { nullptr, nullptr }
    };

    bool result = false;

    for (Handler* handler = handlers; handler->m_prefix; handler++) {
        if (url.c_str() && !_strnicmp(url.c_str(), handler->m_prefix, strlen(handler->m_prefix))) {
            THROTTLE throttle;
            throttle.m_bytes = 0;
            throttle.m_start = Toundra::Time::GetTimestamp();

            result = handler->m_read(transport, std::string(url), maxRetry, data, fileSize, offset, size);

            if (result) {
                throttle.m_bytes = size;
            }

            throttle.Wait();
            break;
        }
    }

    return result;
}
