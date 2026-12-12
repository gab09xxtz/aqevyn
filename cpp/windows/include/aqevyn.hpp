#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace aqevyn {

class Client {
public:
    bool initialize_from_launcher_environment(std::string* error = nullptr) {
        const std::string url = environment("AQEVYN_API_URL");
        const std::string slug = environment("AQEVYN_GAME_SLUG");
        const std::string token = environment("AQEVYN_ACHIEVEMENT_TOKEN");
        if (url.empty() || slug.empty() || token.empty()) {
            set_error(error, "AQEVYN Launcher environment is missing. Start the game from AQEVYN Launcher.");
            return false;
        }
        api_url_ = trim_slashes(url);
        game_slug_ = slug;
        access_token_ = token;
        token_expires_at_ = jwt_expiry(token);
        if (token_expires_at_ == 0) {
            set_error(error, "AQEVYN supplied an invalid game token.");
            return false;
        }
        return true;
    }

    bool get_game_achievements(std::string& response, std::string* error = nullptr) {
        return request("GET", "/api/games/" + url_encode(game_slug_) + "/achievements", "", response, error);
    }

    bool get_player_achievements(std::string& response, std::string* error = nullptr) {
        return request("GET", "/api/players/me/achievements?game_slug=" + url_encode(game_slug_), "", response, error);
    }

    bool unlock(const std::string& achievement_id, std::string& response, std::string* error = nullptr) {
        if (achievement_id.empty()) {
            set_error(error, "achievement_id must be a non-empty string.");
            return false;
        }
        const std::string body = "{\"game_slug\":\"" + json_escape(game_slug_) +
            "\",\"achievement_id\":\"" + json_escape(achievement_id) + "\"}";
        return request("POST", "/api/achievements/unlock", body, response, error);
    }

    bool set_progress(const std::string& achievement_id, double progress, std::string& response, std::string* error = nullptr) {
        if (achievement_id.empty() || progress < 0.0 || progress != progress || progress > 1.7976931348623157e308) {
            set_error(error, "achievement_id and a finite non-negative progress value are required.");
            return false;
        }
        const std::string body = "{\"game_slug\":\"" + json_escape(game_slug_) +
            "\",\"achievement_id\":\"" + json_escape(achievement_id) +
            "\",\"progress\":" + std::to_string(progress) + "}";
        return request("POST", "/api/achievements/progress", body, response, error);
    }

private:
    std::string api_url_;
    std::string game_slug_;
    std::string access_token_;
    std::int64_t token_expires_at_ = 0;
    std::mutex token_mutex_;

    static void set_error(std::string* target, const std::string& value) {
        if (target) *target = value;
    }

    static std::string environment(const char* name) {
        const DWORD needed = GetEnvironmentVariableA(name, nullptr, 0);
        if (!needed) return {};
        std::vector<char> buffer(needed);
        const DWORD written = GetEnvironmentVariableA(name, buffer.data(), needed);
        if (!written || written >= needed) return {};
        return std::string(buffer.data(), written);
    }

    static std::string trim_slashes(std::string value) {
        while (!value.empty() && value.back() == '/') value.pop_back();
        return value;
    }

    static std::wstring widen(const std::string& value) {
        if (value.empty()) return {};
        const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
            static_cast<int>(value.size()), nullptr, 0);
        if (size <= 0) return {};
        std::wstring result(static_cast<size_t>(size), L'\0');
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
            static_cast<int>(value.size()), result.data(), size);
        return result;
    }

    static std::string url_encode(const std::string& value) {
        static const char hex[] = "0123456789ABCDEF";
        std::string result;
        for (unsigned char c : value) {
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
                result.push_back(static_cast<char>(c));
            } else {
                result.push_back('%');
                result.push_back(hex[c >> 4]);
                result.push_back(hex[c & 15]);
            }
        }
        return result;
    }

    static std::string json_escape(const std::string& value) {
        std::string result;
        for (unsigned char c : value) {
            switch (c) {
                case '"': result += "\\\""; break;
                case '\\': result += "\\\\"; break;
                case '\b': result += "\\b"; break;
                case '\f': result += "\\f"; break;
                case '\n': result += "\\n"; break;
                case '\r': result += "\\r"; break;
                case '\t': result += "\\t"; break;
                default:
                    if (c < 0x20) {
                        static const char hex[] = "0123456789abcdef";
                        result += "\\u00";
                        result.push_back(hex[c >> 4]);
                        result.push_back(hex[c & 15]);
                    } else result.push_back(static_cast<char>(c));
            }
        }
        return result;
    }

    static int base64_value(char c) {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+' || c == '-') return 62;
        if (c == '/' || c == '_') return 63;
        return -1;
    }

    static std::string base64url_decode(const std::string& input) {
        std::string output;
        unsigned int accumulator = 0;
        int bits = 0;
        for (char c : input) {
            if (c == '=') break;
            const int value = base64_value(c);
            if (value < 0) return {};
            accumulator = (accumulator << 6) | static_cast<unsigned int>(value);
            bits += 6;
            if (bits >= 8) {
                bits -= 8;
                output.push_back(static_cast<char>((accumulator >> bits) & 0xFF));
            }
        }
        return output;
    }

    static std::int64_t jwt_expiry(const std::string& token) {
        const size_t first = token.find('.');
        if (first == std::string::npos) return 0;
        const size_t second = token.find('.', first + 1);
        if (second == std::string::npos) return 0;
        const std::string payload = base64url_decode(token.substr(first + 1, second - first - 1));
        const size_t key = payload.find("\"exp\"");
        if (key == std::string::npos) return 0;
        const size_t colon = payload.find(':', key + 5);
        if (colon == std::string::npos) return 0;
        size_t start = colon + 1;
        while (start < payload.size() && (payload[start] == ' ' || payload[start] == '\t')) ++start;
        std::int64_t expiry = 0;
        bool found = false;
        while (start < payload.size() && payload[start] >= '0' && payload[start] <= '9') {
            found = true;
            expiry = expiry * 10 + (payload[start++] - '0');
        }
        return found ? expiry : 0;
    }

    static bool json_string_field(const std::string& json, const std::string& name, std::string& value) {
        const std::string key = "\"" + name + "\"";
        size_t pos = json.find(key);
        if (pos == std::string::npos) return false;
        pos = json.find(':', pos + key.size());
        if (pos == std::string::npos) return false;
        pos = json.find('"', pos + 1);
        if (pos == std::string::npos) return false;
        ++pos;
        value.clear();
        bool escaped = false;
        for (; pos < json.size(); ++pos) {
            const char c = json[pos];
            if (escaped) {
                switch (c) {
                    case '"': value.push_back('"'); break;
                    case '\\': value.push_back('\\'); break;
                    case 'n': value.push_back('\n'); break;
                    case 'r': value.push_back('\r'); break;
                    case 't': value.push_back('\t'); break;
                    default: value.push_back(c); break;
                }
                escaped = false;
            } else if (c == '\\') escaped = true;
            else if (c == '"') return true;
            else value.push_back(c);
        }
        return false;
    }

    bool refresh_token(std::string* error) {
        std::lock_guard<std::mutex> guard(token_mutex_);
        FILETIME ft{};
        GetSystemTimeAsFileTime(&ft);
        ULARGE_INTEGER ticks{};
        ticks.LowPart = ft.dwLowDateTime;
        ticks.HighPart = ft.dwHighDateTime;
        const std::int64_t unix_now = static_cast<std::int64_t>(ticks.QuadPart / 10000000ULL - 11644473600ULL);
        if (token_expires_at_ > unix_now + 120) return true;

        std::string response;
        if (!http_request("POST", "/api/games/" + url_encode(game_slug_) + "/achievement-token/refresh",
            "{}", access_token_, response, error)) return false;

        std::string renewed;
        if (!json_string_field(response, "accessToken", renewed)) {
            set_error(error, "AQEVYN returned an invalid refreshed game token.");
            return false;
        }
        const std::int64_t expiry = jwt_expiry(renewed);
        if (expiry == 0) {
            set_error(error, "AQEVYN returned a refreshed token with an invalid expiry.");
            return false;
        }
        access_token_ = renewed;
        token_expires_at_ = expiry;
        return true;
    }

    bool request(const char* method, const std::string& path, const std::string& body,
        std::string& response, std::string* error) {
        if (api_url_.empty() || game_slug_.empty() || access_token_.empty()) {
            set_error(error, "AQEVYN client is not initialized.");
            return false;
        }
        if (!refresh_token(error)) return false;
        return http_request(method, path, body, access_token_, response, error);
    }

    bool http_request(const char* method, const std::string& path, const std::string& body,
        const std::string& token, std::string& response, std::string* error) const {
        const std::wstring url = widen(api_url_);
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        parts.dwSchemeLength = static_cast<DWORD>(-1);
        parts.dwHostNameLength = static_cast<DWORD>(-1);
        parts.dwUrlPathLength = static_cast<DWORD>(-1);
        parts.dwExtraInfoLength = static_cast<DWORD>(-1);
        if (url.empty() || !WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) {
            set_error(error, "Invalid AQEVYN API URL.");
            return false;
        }

        const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
        std::wstring object(parts.lpszUrlPath, parts.dwUrlPathLength);
        if (object == L"/") object.clear();
        if (parts.dwExtraInfoLength) object.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
        object += widen(path);
        const std::wstring verb = widen(method);
        const std::wstring headers = widen("Accept: application/json\r\nContent-Type: application/json\r\nAuthorization: Bearer " + token + "\r\n");

        HINTERNET session = WinHttpOpen(L"AQEVYN-SDK/0.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session) { set_error(error, "Could not initialize WinHTTP."); return false; }
        WinHttpSetTimeouts(session, 10000, 10000, 15000, 15000);
        HINTERNET connection = WinHttpConnect(session, host.c_str(), parts.nPort, 0);
        if (!connection) {
            WinHttpCloseHandle(session);
            set_error(error, "Could not connect to the AQEVYN API.");
            return false;
        }
        const DWORD flags = parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET request_handle = WinHttpOpenRequest(connection, verb.c_str(), object.c_str(),
            nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (!request_handle) {
            WinHttpCloseHandle(connection); WinHttpCloseHandle(session);
            set_error(error, "Could not create the AQEVYN HTTP request.");
            return false;
        }

        const BOOL sent = WinHttpSendRequest(request_handle, headers.c_str(),
            static_cast<DWORD>(headers.size()), body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
            static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0);
        bool ok = sent && WinHttpReceiveResponse(request_handle, nullptr);
        DWORD status = 0, status_size = sizeof(status);
        if (ok) ok = WinHttpQueryHeaders(request_handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size, WINHTTP_NO_HEADER_INDEX);

        response.clear();
        if (ok) {
            DWORD available = 0;
            do {
                available = 0;
                if (!WinHttpQueryDataAvailable(request_handle, &available)) { ok = false; break; }
                if (available == 0) break;
                std::vector<char> buffer(available);
                DWORD read = 0;
                if (!WinHttpReadData(request_handle, buffer.data(), available, &read)) { ok = false; break; }
                response.append(buffer.data(), read);
            } while (available > 0);
        }

        WinHttpCloseHandle(request_handle);
        WinHttpCloseHandle(connection);
        WinHttpCloseHandle(session);

        if (!ok) {
            set_error(error, "AQEVYN HTTP request failed.");
            return false;
        }
        if (status < 200 || status >= 300) {
            set_error(error, "AQEVYN API error (" + std::to_string(status) + "): " + response);
            return false;
        }
        return true;
    }
};

} // namespace aqevyn
