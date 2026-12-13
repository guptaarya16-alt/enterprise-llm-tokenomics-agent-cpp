// test_curl_transport.cpp - checks of the libcurl transport that need no internet access.
// Only compiled when the build is configured with -DAGENT_WITH_CURL=ON.
#include <gtest/gtest.h>

#include <chrono>
#include <stdexcept>
#include <string>
#include <vector>

#include "agent/curl_transport.hpp"

namespace {

using namespace std::chrono_literals;

TEST(CurlTransport, ConnectionFailureBecomesRuntimeError) {
    agentcore::CurlTransport transport;
    // Port 1 on the loopback interface is closed on CI machines, so the connect fails fast.
    try {
        static_cast<void>(transport.post("http://127.0.0.1:1/v1/chat/completions",
                                         {"Content-Type: application/json"}, "{}", 5000ms));
        FAIL() << "expected std::runtime_error";
    } catch (const std::runtime_error& error) {
        EXPECT_EQ(std::string(error.what()).rfind("HTTP request failed: ", 0), 0U) << error.what();
    }
}

TEST(CurlTransport, SeveralTransportsShareOneGlobalInit) {
    agentcore::CurlTransport first;
    agentcore::CurlTransport second;
    SUCCEED();  // constructing twice must not throw or re-initialize libcurl
}

}  // namespace
