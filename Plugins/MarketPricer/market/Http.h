// HTTPS to the trade site. Asynchronous WinHTTP underneath, so that a request under way can be stopped at once
// when the plugin is turned off.
#pragma once

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <map>
#include <string>
#include <string_view>

#pragma comment(lib, "winhttp.lib")

namespace Market {

struct Answer {
    bool ok = false;        // a whole answer came, whatever its status
    int  status = 0;
    std::string body;
    std::map<std::string, std::string> headers;   // names in lower case
    std::string Header(const std::string& name) const {
        const auto it = headers.find(name);
        return it == headers.end() ? std::string() : it->second;
    }
};

class Http {
public:
    Http(const wchar_t* host, HANDLE stop) : m_stop(stop) {
        m_session = WinHttpOpen(L"PoEFixerMarketPricer/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
        if (!m_session) return;
        WinHttpSetTimeouts(m_session, 8000, 8000, 10000, 20000);
        DWORD all = WINHTTP_DECOMPRESSION_FLAG_ALL;
        WinHttpSetOption(m_session, WINHTTP_OPTION_DECOMPRESSION, &all, sizeof(all));
        m_connect = WinHttpConnect(m_session, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    }
    ~Http() {
        if (m_connect) WinHttpCloseHandle(m_connect);
        if (m_session) WinHttpCloseHandle(m_session);
    }
    Http(const Http&) = delete;
    Http& operator=(const Http&) = delete;

    // POST with a body, GET without.
    Answer Ask(const std::string& path, const std::string& body = {}) {
        Answer a;
#ifdef MARKET_TEST_SITE   // tests/host.cpp: a made-up site, from the files in %MARKET_TEST_SITE%
        const std::string at = std::string(std::getenv("MARKET_TEST_SITE")) + (path.find("/search/") != std::string::npos ? "\\s.json" : path.find("/fetch/") != std::string::npos ? "\\f.json" : "\\" + path.substr(path.rfind('/') + 1) + ".json");
        if (!body.empty()) std::ofstream(std::string(std::getenv("MARKET_TEST_SITE")) + "\\asked.txt", std::ios::app) << body << "\n";
        std::ifstream f(at, std::ios::binary);
        a.body.assign(std::istreambuf_iterator<char>(f), {});
        a.ok = true;
        a.status = 200;
        if (body.find("empty_") != std::string::npos && std::getenv("MARKET_TEST_NOFREE")) a.body = R"({"id":"q","result":[],"total":0})";   // nobody sells one with free prefixes or suffixes
        Sleep(150);
        return a;
#endif
        if (!m_connect) return a;
        const std::wstring wide(path.begin(), path.end());   // paths are percent-encoded ASCII
        HINTERNET req = WinHttpOpenRequest(m_connect, body.empty() ? L"GET" : L"POST", wide.c_str(), nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (!req) return a;
        Step step;
        DWORD_PTR self = reinterpret_cast<DWORD_PTR>(&step);
        if (!step.done || !step.closed || !WinHttpSetOption(req, WINHTTP_OPTION_CONTEXT_VALUE, &self, sizeof(self)) ||
            WinHttpSetStatusCallback(req, &OnStatus, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0) ==
                WINHTTP_INVALID_STATUS_CALLBACK) {
            WinHttpCloseHandle(req);
            return a;
        }
        std::string chunk;   // like `step`, must outlive the last callback
        a.ok = Run(req, step, body, chunk, self, a);
        WinHttpCloseHandle(req);
        WaitForSingleObject(step.closed, INFINITE);
        return a;
    }

private:
    struct Step {
        HANDLE done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        HANDLE closed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        DWORD  bytes = 0;
        bool   failed = false;
        ~Step() { if (done) CloseHandle(done); if (closed) CloseHandle(closed); }
    };

    static void CALLBACK OnStatus(HINTERNET, DWORD_PTR context, DWORD what, LPVOID info, DWORD length) {
        auto* step = reinterpret_cast<Step*>(context);
        if (!step) return;
        switch (what) {
        case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING: SetEvent(step->closed); return;
        case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR: step->failed = true; break;
        case WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE: step->bytes = *static_cast<DWORD*>(info); break;
        case WINHTTP_CALLBACK_STATUS_READ_COMPLETE: step->bytes = length; break;
        case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
        case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE: break;
        default: return;
        }
        SetEvent(step->done);
    }

    bool Run(HINTERNET req, Step& step, const std::string& body, std::string& chunk, DWORD_PTR self, Answer& a) {
        const auto wait = [&](BOOL started, DWORD most = 40000) {   // a connection can stand still without an error
            if (!started) return false;
            const HANDLE both[] = { m_stop, step.done };
            return WaitForMultipleObjects(2, both, FALSE, most) == WAIT_OBJECT_0 + 1 && !step.failed;
        };
        const wchar_t* head = body.empty() ? L"Accept: application/json" : L"Accept: application/json\r\nContent-Type: application/json";
        const DWORD size = static_cast<DWORD>(body.size());
        if (!wait(WinHttpSendRequest(req, head, static_cast<DWORD>(-1), size ? const_cast<char*>(body.data()) : nullptr, size, size, self)))
            return false;
        if (!wait(WinHttpReceiveResponse(req, nullptr))) return false;
        DWORD status = 0, len = sizeof(status);
        if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len,
                                 WINHTTP_NO_HEADER_INDEX))
            return false;
        a.status = static_cast<int>(status);
        ReadHeaders(req, a);
        for (;;) {
            if (!wait(WinHttpQueryDataAvailable(req, nullptr), 10000)) return false;
            if (!step.bytes) return true;
            if (a.body.size() + step.bytes > 16u * 1024 * 1024) return false;
            chunk.resize(step.bytes);
            if (!wait(WinHttpReadData(req, chunk.data(), step.bytes, nullptr), 10000)) return false;
            a.body.append(chunk, 0, step.bytes);
        }
    }

    static void ReadHeaders(HINTERNET req, Answer& a) {
        DWORD size = 0;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &size, WINHTTP_NO_HEADER_INDEX);
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) return;
        std::wstring raw(size / sizeof(wchar_t) + 1, L'\0');
        if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, raw.data(), &size, WINHTTP_NO_HEADER_INDEX))
            return;
        std::string text;
        for (const wchar_t c : raw) if (c) text += c < 0x80 ? static_cast<char>(c) : '?';
        for (size_t at = 0; at < text.size();) {
            const size_t end = (std::min)(text.find("\r\n", at), text.size());
            const std::string line = text.substr(at, end - at);
            if (const size_t colon = line.find(':'); colon != std::string::npos) {
                std::string name = line.substr(0, colon), value = line.substr(colon + 1);
                for (char& c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
                value.erase(0, value.find_first_not_of(' '));
                a.headers[name] = value;
            }
            at = end + 2;
        }
    }

    HANDLE m_stop;
    HINTERNET m_session = nullptr, m_connect = nullptr;
};

}  // namespace Market
