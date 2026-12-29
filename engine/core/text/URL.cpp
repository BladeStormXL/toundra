#include "engine/core/text/URL.h"
#include <cstdint>

Toundra::URL::DownloadCallback::~DownloadCallback() = default;

const char* Toundra::URL::DownloadCallback::WantIfModifiedSince() {
    return nullptr;
}

bool Toundra::URL::DownloadCallback::WantData() {
    return true;
}

void Toundra::URL::DownloadCallback::GetLastModified(const char* lastModified) {
}

void Toundra::URL::DownloadCallback::GetContentLength(int64_t length) {
}

void Toundra::URL::DownloadCallback::ConnectedOK() {
}

void Toundra::URL::DownloadCallback::GetHTTPStatusCode(int32_t code) {
}

int32_t Toundra::URL::DownloadCallback::GetTimeout() {
    return 60000;
}

Toundra::URL::DownloadCallback::ByteRange Toundra::URL::DownloadCallback::GetByteRange() {
    ByteRange range;
    range.m_start = -1;
    range.m_end = -1;
    return range;
}

bool Toundra::URL::DownloadCallback::Stop() {
    return false;
}

bool Toundra::URL::DownloadCallback::ShouldBlock() {
    return false;
}

const char* Toundra::URL::DownloadCallback::GetPostData() {
    return nullptr;
}

const char* Toundra::URL::DownloadCallback::GetPostContentType() {
    return nullptr;
}

Toundra::URL::DownloadCallback::Cookie Toundra::URL::DownloadCallback::GetCookie() {
    Cookie cookie;
    cookie.m_name = nullptr;
    cookie.m_value = nullptr;
    return cookie;
}
