// curl_transport.cpp - libcurl implementation of HttpTransport.
//
// RAII everywhere: every curl resource is owned by a std::unique_ptr with the matching cleanup
// function as deleter, so it is released on every path - normal return or exception.
#include "agent/curl_transport.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>

namespace agentcore {
namespace {

/// Calls curl_global_init exactly once per process.
///
/// A function-local static is initialized the first time control passes through it, and C++11
/// guarantees that initialization is thread-safe. Its destructor runs curl_global_cleanup at
/// program exit.
class CurlGlobal {
public:
    CurlGlobal() {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
            throw std::runtime_error("curl_global_init failed");
        }
    }
    ~CurlGlobal() { curl_global_cleanup(); }
    CurlGlobal(const CurlGlobal&) = delete;
    CurlGlobal& operator=(const CurlGlobal&) = delete;
};

void ensure_curl_initialized() {
    static const CurlGlobal instance;
}

/// Owns a curl easy handle; curl_easy_cleanup frees it.
using EasyHandle = std::unique_ptr<CURL, decltype(&curl_easy_cleanup)>;

/// Deleter for a curl header list (curl_slist_free_all frees every node).
struct SlistDeleter {
    void operator()(curl_slist* list) const noexcept { curl_slist_free_all(list); }
};
using HeaderList = std::unique_ptr<curl_slist, SlistDeleter>;

/// libcurl write callback: append each received chunk to the std::string in `user_data`.
/// It is called from C code, so it must not let an exception escape; returning a number other
/// than size * count tells curl to abort the transfer with CURLE_WRITE_ERROR instead.
std::size_t append_to_string(char* data, std::size_t size, std::size_t count, void* user_data) {
    const std::size_t bytes = size * count;
    try {
        static_cast<std::string*>(user_data)->append(data, bytes);
    } catch (const std::bad_alloc&) {
        return 0;
    }
    return bytes;
}

/// Throw with curl's own description if a curl call failed.
void check(CURLcode code, const char* what) {
    if (code != CURLE_OK) {
        throw std::runtime_error(std::string(what) + ": " + curl_easy_strerror(code));
    }
}

HeaderList build_header_list(const std::vector<std::string>& headers) {
    HeaderList list;
    for (const std::string& header : headers) {
        // curl_slist_append returns the (possibly new) head of the list, or NULL on failure -
        // in which case the old list is untouched and still owned by `list`.
        curl_slist* head = curl_slist_append(list.get(), header.c_str());
        if (head == nullptr) {
            throw std::runtime_error("curl_slist_append failed");
        }
        static_cast<void>(list.release());  // same list, new head: transfer ownership to it
        list.reset(head);
    }
    return list;
}

}  // namespace

CurlTransport::CurlTransport() {
    ensure_curl_initialized();
}

HttpResponse CurlTransport::post(const std::string& url, const std::vector<std::string>& headers,
                                 const std::string& body, std::chrono::milliseconds timeout) {
    EasyHandle handle(curl_easy_init(), &curl_easy_cleanup);
    if (!handle) {
        throw std::runtime_error("curl_easy_init failed");
    }
    const HeaderList header_list = build_header_list(headers);
    HttpResponse response;
    CURL* curl = handle.get();

    const long timeout_ms = static_cast<long>(timeout.count());
    const long connect_ms = std::min(timeout_ms, 10000L);
    check(curl_easy_setopt(curl, CURLOPT_URL, url.c_str()), "CURLOPT_URL");
    check(curl_easy_setopt(curl, CURLOPT_POST, 1L), "CURLOPT_POST");
    check(curl_easy_setopt(curl, CURLOPT_HTTPHEADER, header_list.get()), "CURLOPT_HTTPHEADER");
    // POSTFIELDS does not copy the data: `body` must stay alive until curl_easy_perform returns,
    // which it does because it is a parameter of this function.
    check(curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str()), "CURLOPT_POSTFIELDS");
    check(curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body.size())),
          "CURLOPT_POSTFIELDSIZE_LARGE");
    check(curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, timeout_ms), "CURLOPT_TIMEOUT_MS");
    check(curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, connect_ms), "CURLOPT_CONNECTTIMEOUT_MS");
    // No signals: curl's default DNS timeout uses SIGALRM, which is unsafe in threaded programs.
    check(curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L), "CURLOPT_NOSIGNAL");
    check(curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &append_to_string), "CURLOPT_WRITEFUNCTION");
    check(curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response.body), "CURLOPT_WRITEDATA");

    // Deliberately no verbose mode: CURLOPT_VERBOSE would print the Authorization header.
    check(curl_easy_perform(curl), "HTTP request failed");
    check(curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response.status),
          "CURLINFO_RESPONSE_CODE");
    return response;
}

}  // namespace agentcore
