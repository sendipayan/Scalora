#pragma once
// Minimal HTTP/1.1 client for load generation: keep-alive, Content-Length and
// chunked bodies, per-request timeout. Plain http:// only (no TLS yet).
#include <cstddef>
#include <cstdint>
#include <chrono>
#include <functional>
#include <string>
#include <vector>

struct UrlParts {
    std::string host;        // without brackets
    std::string port;        // "80" by default
    std::string path;        // always starts with '/'
    std::string host_header; // value for the Host: header
};

bool parse_url(const std::string& url, UrlParts& out, std::string& err);

std::string build_request(const std::string& method, const UrlParts& url,
                          const std::vector<std::string>& headers,
                          const std::string& body);

struct HttpResult {
    bool        ok = false;      // false = transport failure (connect, timeout, reset...)
    int         status = 0;
    std::size_t bytes = 0;       // header + body bytes received
    std::string error;
};

class HttpClient {
public:
    HttpClient(std::string host, std::string port, int timeout_ms);
    ~HttpClient();
    HttpClient(const HttpClient&) = delete;
    HttpClient& operator=(const HttpClient&) = delete;

    bool connect(std::string& err);                 // explicit (pre)connect
    HttpResult send(const std::string& request, bool head_request = false);
    HttpResult send_with_timeout(const std::string& request, bool head_request,
                                 int total_timeout_ms);
    HttpResult send_with_timeout(const std::string& request, bool head_request,
                                 int total_timeout_ms,
                                 const std::function<bool()> &stop_requested);
    void close();
    bool connected() const { return sock_ != -1; }

private:
    int  recv_more(std::string& err);               // 1 data, 0 closed, -1 error
    bool write_all(const std::string& data, std::string& err);
    bool read_response(HttpResult& r, bool head, std::string& err);
    bool apply_request_timeout(std::string& err);
    HttpResult send_impl(const std::string& request, bool head_request,
                         int total_timeout_ms,
                         const std::function<bool()> &stop_requested);

    std::string host_, port_;
    int timeout_ms_;
    std::intptr_t sock_ = -1;
    std::string buf_;
    bool saw_bytes_ = false;                        // any response byte this attempt
    bool timed_out_ = false;                        // last socket wait hit the timeout
    bool request_deadline_active_ = false;
    int request_timeout_ms_ = 0;
    std::chrono::steady_clock::time_point request_deadline_{};
    std::function<bool()> stop_requested_;
};
