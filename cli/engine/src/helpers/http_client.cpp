#include "../../headers/http_client.hpp"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <limits>

#ifdef _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <winsock2.h>
  #include <ws2tcpip.h>
  namespace {
  using sock_t = SOCKET;
  const sock_t kInvalid = INVALID_SOCKET;
  void close_sock(sock_t s) { closesocket(s); }
  int  last_err() { return WSAGetLastError(); }
  bool is_timeout(int e) { return e == WSAETIMEDOUT; }
  const int kSendFlags = 0;
  struct WsaInit { WsaInit() { WSADATA d; WSAStartup(MAKEWORD(2, 2), &d); } } g_wsa;
  }
#else
  #include <arpa/inet.h>
  #include <netdb.h>
  #include <netinet/in.h>
  #include <netinet/tcp.h>
  #include <sys/socket.h>
  #include <sys/time.h>
  #include <unistd.h>
  namespace {
  using sock_t = int;
  const sock_t kInvalid = -1;
  void close_sock(sock_t s) { ::close(s); }
  int  last_err() { return errno; }
  bool is_timeout(int e) { return e == EAGAIN || e == EWOULDBLOCK || e == ETIMEDOUT; }
  const int kSendFlags = MSG_NOSIGNAL;
  }
#endif

namespace {

bool set_socket_timeouts(sock_t socket, int timeout_ms) {
#ifdef _WIN32
    DWORD tv = static_cast<DWORD>(timeout_ms);
    const char* value = reinterpret_cast<const char*>(&tv);
    const int size = static_cast<int>(sizeof tv);
    const bool receive_ok = setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, value, size) == 0;
    const bool send_ok = setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, value, size) == 0;
#else
    timeval tv{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
    const bool receive_ok = setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) == 0;
    const bool send_ok = setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv) == 0;
#endif
    return receive_ok && send_ok;
}

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}
std::string err_text(int code) {
#ifdef _WIN32
    return "error " + std::to_string(code);
#else
    return std::strerror(code);
#endif
}

}  // namespace

bool parse_url(const std::string& url, UrlParts& out, std::string& err) {
    auto starts_ci = [&](const char* prefix) {          // case-insensitive prefix test
        size_t n = std::strlen(prefix);
        if (url.size() < n) return false;
        for (size_t i = 0; i < n; ++i)
            if (std::tolower(static_cast<unsigned char>(url[i])) != prefix[i]) return false;
        return true;
    };
    std::string rest;
    if (starts_ci("https://")) {
        err = "https:// is not supported yet (HTTP only). Test the plain-HTTP port of your server.";
        return false;
    } else if (starts_ci("http://")) {
        rest = url.substr(7);
    } else {
        rest = url;                                      // "localhost:3000/x" without a scheme
    }
    size_t slash = rest.find_first_of("/?#");
    std::string authority = rest.substr(0, slash);
    std::string path = slash == std::string::npos ? "/" : rest.substr(slash);
    if (path[0] != '/') path = "/" + path;                 // "?x=1" -> "/?x=1"
    if (auto h = path.find('#'); h != std::string::npos) path.erase(h);
    if (authority.empty()) { err = "URL has no host"; return false; }

    std::string host, port = "80";
    if (authority[0] == '[') {                              // [::1]:3000
        size_t close = authority.find(']');
        if (close == std::string::npos) { err = "bad IPv6 address in URL"; return false; }
        host = authority.substr(1, close - 1);
        if (close + 1 < authority.size() && authority[close + 1] == ':')
            port = authority.substr(close + 2);
    } else {
        size_t colon = authority.rfind(':');
        if (colon != std::string::npos) { host = authority.substr(0, colon); port = authority.substr(colon + 1); }
        else host = authority;
    }
    if (host.empty() || port.empty() ||
        !std::all_of(port.begin(), port.end(), [](unsigned char c) { return std::isdigit(c); })) {
        err = "bad host or port in URL";
        return false;
    }
    out.host = host;
    out.port = port;
    out.path = path;
    out.host_header = (authority[0] == '[' ? "[" + host + "]" : host) + (port == "80" ? "" : ":" + port);
    return true;
}

std::string build_request(const std::string& method, const UrlParts& url,
                          const std::vector<std::string>& headers, const std::string& body) {
    auto has_header = [&](const char* name) {
        for (const auto& h : headers) {
            const size_t colon = h.find(':');
            if (colon != std::string::npos && lower(trim(h.substr(0, colon))) == name)
                return true;
        }
        return false;
    };

    std::string r = method + " " + url.path + " HTTP/1.1\r\n";
    if (!has_header("host"))        r += "Host: " + url.host_header + "\r\n";
    if (!has_header("user-agent"))  r += "User-Agent: scalora-hit/0.1\r\n";
    if (!has_header("accept"))      r += "Accept: */*\r\n";
    for (const auto& h : headers) r += h + "\r\n";
    // POST/PUT/PATCH must always carry Content-Length, even for an empty body.
    if (!body.empty() || method == "POST" || method == "PUT" || method == "PATCH")
        r += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    r += "\r\n";
    r += body;
    return r;
}

HttpClient::HttpClient(std::string host, std::string port, int timeout_ms)
    : host_(std::move(host)), port_(std::move(port)), timeout_ms_(timeout_ms) {}

HttpClient::~HttpClient() { close(); }

void HttpClient::close() {
    if (sock_ != -1) close_sock(static_cast<sock_t>(sock_));
    sock_ = -1;
    buf_.clear();
}

bool HttpClient::connect(std::string& err) {
    close();
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;                            // "localhost" may be ::1 or 127.0.0.1
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    int rc = getaddrinfo(host_.c_str(), port_.c_str(), &hints, &res);
    if (rc != 0 || !res) { err = "cannot resolve host '" + host_ + "'"; return false; }

    std::string last = "connection failed";
    for (addrinfo* a = res; a; a = a->ai_next) {
        sock_t s = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (s == kInvalid) continue;
#ifdef _WIN32
        DWORD tv = static_cast<DWORD>(timeout_ms_);
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof tv);
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof tv);
#else
        timeval tv{timeout_ms_ / 1000, (timeout_ms_ % 1000) * 1000};
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#endif
        int one = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof one);
        if (::connect(s, a->ai_addr, static_cast<int>(a->ai_addrlen)) == 0) {
            sock_ = static_cast<std::intptr_t>(s);
            freeaddrinfo(res);
            return true;
        }
        int e = last_err();
        last = is_timeout(e) ? "connect timeout" : err_text(e);
        close_sock(s);
    }
    freeaddrinfo(res);
    err = last;
    return false;
}

bool HttpClient::write_all(const std::string& data, std::string& err) {
    size_t off = 0;
    while (off < data.size()) {
        if (!apply_request_timeout(err))
            return false;
        auto n = ::send(static_cast<sock_t>(sock_), data.data() + off,
                        static_cast<int>(data.size() - off), kSendFlags);
        if (n <= 0) {
            int e = last_err();
            if (is_timeout(e) && stop_requested_ && !stop_requested_() &&
                (!request_deadline_active_ ||
                 std::chrono::steady_clock::now() < request_deadline_))
                continue;
            timed_out_ = is_timeout(e);
            err = timed_out_ ? "send timeout" : "send failed: " + err_text(e);
            return false;
        }
        off += static_cast<size_t>(n);
    }
    return true;
}

int HttpClient::recv_more(std::string& err) {
    char tmp[16384];
    for (;;) {
        if (!apply_request_timeout(err))
            return -1;
        auto n = ::recv(static_cast<sock_t>(sock_), tmp, sizeof tmp, 0);
        if (n > 0) { buf_.append(tmp, static_cast<size_t>(n)); saw_bytes_ = true; return 1; }
        if (n == 0) return 0;
        int e = last_err();
        if (is_timeout(e) && stop_requested_ && !stop_requested_() &&
            (!request_deadline_active_ ||
             std::chrono::steady_clock::now() < request_deadline_))
            continue;
        timed_out_ = is_timeout(e);
        err = timed_out_ ? "timeout" : "recv failed: " + err_text(e);
        return -1;
    }
}

bool HttpClient::read_response(HttpResult& r, bool head, std::string& err) {
    saw_bytes_ = false;
    size_t hdr_end;
    while ((hdr_end = buf_.find("\r\n\r\n")) == std::string::npos) {
        int s = recv_more(err);
        if (s == 0) { err = "connection closed before a response"; return false; }
        if (s < 0) return false;
        if (buf_.size() > (1u << 20)) { err = "response headers too large"; return false; }
    }
    const std::string head_str = buf_.substr(0, hdr_end);
    size_t total = hdr_end + 4;
    buf_.erase(0, total);

    size_t sp = head_str.find(' ');
    if (head_str.compare(0, 5, "HTTP/") != 0 || sp == std::string::npos) { err = "bad status line"; return false; }
    const bool http10 = head_str.compare(5, 3, "1.0") == 0;
    r.status = std::atoi(head_str.c_str() + sp + 1);

    long long content_length = -1;
    bool chunked = false, conn_close = false, conn_keep = false;
    size_t pos = head_str.find("\r\n");
    while (pos != std::string::npos) {
        size_t next = head_str.find("\r\n", pos + 2);
        std::string line = head_str.substr(pos + 2, next == std::string::npos ? std::string::npos : next - pos - 2);
        size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string name = lower(trim(line.substr(0, colon))), val = lower(trim(line.substr(colon + 1)));
            if (name == "content-length") content_length = std::atoll(val.c_str());
            else if (name == "transfer-encoding" && val.find("chunked") != std::string::npos) chunked = true;
            else if (name == "connection") { conn_close = val.find("close") != std::string::npos;
                                             conn_keep = val.find("keep-alive") != std::string::npos; }
        }
        pos = next;
    }
    bool keep = http10 ? conn_keep : !conn_close;

    auto read_line = [&](std::string& line) {
        size_t le;
        while ((le = buf_.find("\r\n")) == std::string::npos) {
            int s = recv_more(err);
            if (s <= 0) { if (s == 0) err = "connection closed mid-body"; return false; }
        }
        line = buf_.substr(0, le);
        buf_.erase(0, le + 2);
        total += le + 2;
        return true;
    };
    auto skip = [&](unsigned long long n) {              // discard body bytes as they arrive
        while (n > 0) {
            if (buf_.empty()) {
                int s = recv_more(err);
                if (s <= 0) { if (s == 0) err = "connection closed mid-body"; return false; }
            }
            size_t take = static_cast<size_t>(std::min<unsigned long long>(buf_.size(), n));
            buf_.erase(0, take);
            n -= take;
            total += take;
        }
        return true;
    };

    const bool no_body = head || (r.status >= 100 && r.status < 200) || r.status == 204 || r.status == 304;
    if (no_body) {
    } else if (chunked) {
        for (;;) {
            std::string line;
            if (!read_line(line)) return false;
            unsigned long long csize = std::strtoull(line.c_str(), nullptr, 16);
            if (csize == 0) {
                for (;;) { std::string t; if (!read_line(t)) return false; if (t.empty()) break; }
                break;
            }
            if (!skip(csize)) return false;
            std::string crlf;
            if (!read_line(crlf)) return false;
        }
    } else if (content_length >= 0) {
        if (!skip(static_cast<unsigned long long>(content_length))) return false;
    } else {                                              // body ends when the server closes
        for (;;) {
            int s = recv_more(err);
            if (s < 0) return false;
            if (s == 0) break;
            total += buf_.size();
            buf_.clear();
        }
        keep = false;
    }

    buf_.clear();
    r.bytes = total;
    if (!keep) close();
    return true;
}

bool HttpClient::apply_request_timeout(std::string& err) {
    if (stop_requested_ && stop_requested_()) {
        err = "request interrupted";
        return false;
    }
    if (!request_deadline_active_)
        return true;

    const auto now = std::chrono::steady_clock::now();
    if (now >= request_deadline_) {
        timed_out_ = true;
        err = "request timed out after " + std::to_string(request_timeout_ms_) + " ms";
        return false;
    }

    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(request_deadline_ - now).count();
    const int timeout_ms = static_cast<int>(std::min<std::int64_t>(
        remaining, std::numeric_limits<int>::max()));
    const int socket_wait_ms = stop_requested_
        ? std::min(timeout_ms, 50)
        : timeout_ms;
    if (!set_socket_timeouts(static_cast<sock_t>(sock_), std::max(socket_wait_ms, 1))) {
        const int error_code = last_err();
        err = "cannot set request timeout: " + err_text(error_code);
        return false;
    }
    return true;
}

HttpResult HttpClient::send(const std::string& request, bool head_request) {
    return send_impl(request, head_request, 0, {});
}

HttpResult HttpClient::send_with_timeout(const std::string& request, bool head_request,
                                         int total_timeout_ms) {
    if (total_timeout_ms <= 0) {
        HttpResult result;
        result.error = "request timeout must be positive";
        return result;
    }
    return send_impl(request, head_request, total_timeout_ms, {});
}

HttpResult HttpClient::send_with_timeout(const std::string& request, bool head_request,
                                         int total_timeout_ms,
                                         const std::function<bool()> &stop_requested) {
    if (total_timeout_ms <= 0) {
        HttpResult result;
        result.error = "request timeout must be positive";
        return result;
    }
    return send_impl(request, head_request, total_timeout_ms, stop_requested);
}

HttpResult HttpClient::send_impl(const std::string& request, bool head_request,
                                 int total_timeout_ms,
                                 const std::function<bool()> &stop_requested) {
    HttpResult r;
    stop_requested_ = stop_requested;
    request_deadline_active_ = total_timeout_ms > 0;
    request_timeout_ms_ = total_timeout_ms;
    if (request_deadline_active_)
        request_deadline_ = std::chrono::steady_clock::now() +
                            std::chrono::milliseconds(total_timeout_ms);
    struct ResetDeadline {
        bool& active;
        std::function<bool()> &stop_requested;
        ~ResetDeadline() { active = false; stop_requested = {}; }
    } reset_deadline{request_deadline_active_, stop_requested_};

    for (int attempt = 0; attempt < 2; ++attempt) {
        if (stop_requested_ && stop_requested_()) {
            r.error = "request interrupted";
            return r;
        }
        if (request_deadline_active_ && std::chrono::steady_clock::now() >= request_deadline_) {
            timed_out_ = true;
            r.error = "request timed out after " + std::to_string(request_timeout_ms_) + " ms";
            return r;
        }
        const bool reused = connected();
        std::string err;
        if (!reused && !connect(err)) {
            if (request_deadline_active_ && std::chrono::steady_clock::now() >= request_deadline_) {
                timed_out_ = true;
                err = "request timed out after " + std::to_string(request_timeout_ms_) + " ms";
            }
            r.error = err;
            return r;
        }
        saw_bytes_ = false;
        timed_out_ = false;
        if (write_all(request, err) && read_response(r, head_request, err)) {
            if (!request_deadline_active_ || std::chrono::steady_clock::now() < request_deadline_) {
                r.ok = true;
                return r;
            }
            timed_out_ = true;
            err = "request timed out after " + std::to_string(request_timeout_ms_) + " ms";
        } else if (request_deadline_active_ && std::chrono::steady_clock::now() >= request_deadline_) {
            timed_out_ = true;
            err = "request timed out after " + std::to_string(request_timeout_ms_) + " ms";
        }
        const bool stale = reused && !saw_bytes_ && !timed_out_;  // idle keep-alive closed by the server
        close();
        if (!stale) { r.ok = false; r.error = err; return r; }
        // stale keep-alive connection: retry once on a fresh connection
    }
    r.error = "request failed after reconnect";
    return r;
}
