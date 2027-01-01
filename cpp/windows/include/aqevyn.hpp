#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cwctype>
#include <limits>
#include <locale>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace aqevyn {

class Client {
public:
    // Configure retry behavior before issuing requests. Defaults: 2 retries, 300 ms base delay.
    void set_retry_policy(unsigned int retries, DWORD base_delay_ms = 300) {
        max_retries_ = (std::min)(retries, 5u);
        retry_delay_ms_ = (std::min)(base_delay_ms, static_cast<DWORD>(5000));
    }

    void set_request_timeouts(int resolve_ms, int connect_ms, int send_ms, int receive_ms) {
        resolve_timeout_ms_ = (std::max)(resolve_ms, 0);
        connect_timeout_ms_ = (std::max)(connect_ms, 0);
        send_timeout_ms_ = (std::max)(send_ms, 0);
        receive_timeout_ms_ = (std::max)(receive_ms, 0);
    }

    bool initialize_from_launcher_environment(std::string* error = nullptr) {
        const std::string url = environment("AQEVYN_API_URL");
        const std::string slug = environment("AQEVYN_GAME_SLUG");
        const std::string token = environment("AQEVYN_ACHIEVEMENT_TOKEN");
        if (url.empty() || slug.empty() || token.empty()) {
            set_error(error, "AQEVYN Launcher environment is missing. Start the game from AQEVYN Launcher.");
            return false;
        }
        if (!valid_api_url(url)) {
            set_error(error, "AQEVYN_API_URL must use HTTPS. HTTP is allowed only for localhost development.");
            return false;
        }
        const std::int64_t expiry = jwt_expiry(token);
        if (expiry == 0) {
            set_error(error, "AQEVYN supplied an invalid or expired game token.");
            return false;
        }
        api_url_ = trim_slashes(url);
        game_slug_ = slug;
        {
            std::lock_guard<std::mutex> guard(token_mutex_);
            access_token_ = token;
            token_expires_at_ = expiry;
        }
        set_error(error, "");
        return true;
    }

    // Queue unlock and progress writes when the API is unreachable or returns a 5xx response.
    // The in-memory queue is bounded to avoid unbounded growth during long offline sessions.
    void set_queue_on_network_failure(bool enabled) {
        std::lock_guard<std::mutex> guard(queue_mutex_);
        queue_on_network_failure_ = enabled;
    }

    void set_max_pending_writes(std::size_t maximum) {
        std::lock_guard<std::mutex> guard(queue_mutex_);
        max_pending_writes_ = (std::max)(static_cast<std::size_t>(1), maximum);
        while (pending_.size() > max_pending_writes_) pending_.pop_back();
    }

    std::size_t pending_count() const {
        std::lock_guard<std::mutex> guard(queue_mutex_);
        return pending_.size();
    }

    // Only one flush can run at a time. A failed operation stays at the front of the queue.
    bool flush_pending(std::string* error = nullptr) {
        std::lock_guard<std::mutex> flush_guard(flush_mutex_);
        for (;;) {
            PendingRequest next;
            {
                std::lock_guard<std::mutex> guard(queue_mutex_);
                if (pending_.empty()) {
                    set_error(error, "");
                    return true;
                }
                next = pending_.front();
            }
            std::string response;
            if (!request("POST", next.path, next.body, response, error)) return false;
            {
                std::lock_guard<std::mutex> guard(queue_mutex_);
                if (!pending_.empty()) pending_.erase(pending_.begin());
            }
        }
    }

    bool get_game_achievements(std::string& response, std::string* error = nullptr) {
        return request("GET", "/api/games/" + url_encode(game_slug_) + "/achievements", "", response, error);
    }

    bool get_player_achievements(std::string& response, std::string* error = nullptr) {
        return request("GET", "/api/players/me/achievements?game_slug=" + url_encode(game_slug_), "", response, error);
    }

    bool unlock(const std::string& achievement_id, std::string& response, std::string* error = nullptr) {
        return unlock(achievement_id, std::string(), response, error);
    }

    // metadata_json must be a valid JSON object, for example "{\"source\":\"level_1\"}".
    bool unlock(const std::string& achievement_id, const std::string& metadata_json,
        std::string& response, std::string* error = nullptr) {
        if (is_blank(achievement_id)) {
            set_error(error, "achievement_id must be a non-empty string.");
            return false;
        }
        if (!metadata_json.empty() && !valid_metadata(metadata_json)) {
            set_error(error, "metadata_json must be a valid JSON object string.");
            return false;
        }
        const std::string body = "{\"game_slug\":\"" + json_escape(game_slug_) +
            "\",\"achievement_id\":\"" + json_escape(achievement_id) + "\"" +
            metadata_field(metadata_json) + "}";
        return write_request("/api/achievements/unlock", body, response, error);
    }

    bool set_progress(const std::string& achievement_id, double progress,
        std::string& response, std::string* error = nullptr) {
        return set_progress(achievement_id, progress, std::string(), response, error);
    }

    bool set_progress(const std::string& achievement_id, double progress, const std::string& metadata_json,
        std::string& response, std::string* error = nullptr) {
        if (is_blank(achievement_id) || !std::isfinite(progress) || progress < 0.0) {
            set_error(error, "achievement_id and a finite non-negative progress value are required.");
            return false;
        }
        if (!metadata_json.empty() && !valid_metadata(metadata_json)) {
            set_error(error, "metadata_json must be a valid JSON object string.");
            return false;
        }
        const std::string body = "{\"game_slug\":\"" + json_escape(game_slug_) +
            "\",\"achievement_id\":\"" + json_escape(achievement_id) +
            "\",\"progress\":" + format_number(progress) +
            metadata_field(metadata_json) + "}";
        return write_request("/api/achievements/progress", body, response, error);
    }

private:
    struct PendingRequest {
        std::string path;
        std::string body;
    };

    static constexpr std::size_t max_response_bytes_ = 2u * 1024u * 1024u;

    std::string api_url_;
    std::string game_slug_;
    std::string access_token_;
    std::int64_t token_expires_at_ = 0;
    mutable std::mutex token_mutex_;
    mutable std::mutex queue_mutex_;
    std::mutex flush_mutex_;
    bool queue_on_network_failure_ = false;
    std::size_t max_pending_writes_ = 1000;
    std::vector<PendingRequest> pending_;
    unsigned int max_retries_ = 2;
    DWORD retry_delay_ms_ = 300;
    int resolve_timeout_ms_ = 10000;
    int connect_timeout_ms_ = 10000;
    int send_timeout_ms_ = 15000;
    int receive_timeout_ms_ = 15000;

    static void set_error(std::string* target, const std::string& value) {
        if (target) *target = value;
    }

    static std::string format_number(double value) {
        std::ostringstream stream;
        stream.imbue(std::locale::classic());
        stream.precision(17);
        stream << value;
        return stream.str();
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

    static bool is_blank(const std::string& value) {
        for (unsigned char c : value) {
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return false;
        }
        return true;
    }

    static std::string trim(const std::string& value) {
        size_t start = 0;
        size_t end = value.size();
        while (start < end && (value[start] == ' ' || value[start] == '\t' || value[start] == '\r' || value[start] == '\n')) ++start;
        while (end > start && (value[end - 1] == ' ' || value[end - 1] == '\t' || value[end - 1] == '\r' || value[end - 1] == '\n')) --end;
        return value.substr(start, end - start);
    }

    static std::wstring widen(const std::string& value) {
        if (value.empty() || value.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)())) return {};
        const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
            static_cast<int>(value.size()), nullptr, 0);
        if (size <= 0) return {};
        std::wstring result(static_cast<size_t>(size), L'\0');
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
            static_cast<int>(value.size()), result.data(), size)) return {};
        return result;
    }

    static bool valid_api_url(const std::string& value) {
        const std::wstring url = widen(value);
        if (url.empty()) return false;
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        parts.dwSchemeLength = static_cast<DWORD>(-1);
        parts.dwHostNameLength = static_cast<DWORD>(-1);
        parts.dwUserNameLength = static_cast<DWORD>(-1);
        parts.dwPasswordLength = static_cast<DWORD>(-1);
        parts.dwUrlPathLength = static_cast<DWORD>(-1);
        parts.dwExtraInfoLength = static_cast<DWORD>(-1);
        if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) ||
            parts.dwHostNameLength == 0 || parts.dwUserNameLength != 0 ||
            parts.dwPasswordLength != 0 || parts.dwExtraInfoLength != 0) return false;

        if (parts.nScheme == INTERNET_SCHEME_HTTPS) return true;
        if (parts.nScheme != INTERNET_SCHEME_HTTP) return false;
        std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
        std::transform(host.begin(), host.end(), host.begin(), [](wchar_t c) {
            return static_cast<wchar_t>(std::towlower(c));
        });
        return host == L"localhost" || host == L"127.0.0.1" || host == L"::1";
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

    class JsonReader {
    public:
        explicit JsonReader(const std::string& input) : input_(input) {}

        bool is_object() {
            skip_ws();
            if (!parse_object(nullptr, nullptr)) return false;
            skip_ws();
            return position_ == input_.size();
        }

        bool root_string(const std::string& wanted, std::string& output) {
            JsonReader validation(input_);
            if (!validation.is_object()) return false;
            skip_ws();
            if (position_ >= input_.size() || input_[position_++] != '{') return false;
            skip_ws();
            if (take('}')) return false;
            for (;;) {
                std::string key;
                if (!parse_string(&key)) return false;
                skip_ws();
                if (!take(':')) return false;
                skip_ws();
                if (key == wanted && position_ < input_.size() && input_[position_] == '"') {
                    if (!parse_string(&output)) return false;
                    skip_ws();
                    return position_ < input_.size() &&
                        (input_[position_] == ',' || input_[position_] == '}');
                }
                if (!parse_value()) return false;
                skip_ws();
                if (take('}')) return false;
                if (!take(',')) return false;
                skip_ws();
            }
        }

        bool root_integer(const std::string& wanted, std::int64_t& output) {
            JsonReader validation(input_);
            if (!validation.is_object()) return false;
            skip_ws();
            if (position_ >= input_.size() || input_[position_++] != '{') return false;
            skip_ws();
            if (take('}')) return false;
            for (;;) {
                std::string key;
                if (!parse_string(&key)) return false;
                skip_ws();
                if (!take(':')) return false;
                skip_ws();
                if (key == wanted) {
                    const size_t start = position_;
                    if (position_ < input_.size() && input_[position_] == '-') ++position_;
                    const size_t digits = position_;
                    while (position_ < input_.size() && input_[position_] >= '0' && input_[position_] <= '9') ++position_;
                    if (digits == position_) return false;
                    const std::string number = input_.substr(start, position_ - start);
                    char* end = nullptr;
                    errno = 0;
                    const long long parsed = std::strtoll(number.c_str(), &end, 10);
                    if (errno == ERANGE || !end || *end != '\0') return false;
                    output = static_cast<std::int64_t>(parsed);
                    return true;
                }
                if (!parse_value()) return false;
                skip_ws();
                if (take('}')) return false;
                if (!take(',')) return false;
                skip_ws();
            }
        }

    private:
        const std::string& input_;
        size_t position_ = 0;

        void skip_ws() {
            while (position_ < input_.size() &&
                (input_[position_] == ' ' || input_[position_] == '\t' ||
                 input_[position_] == '\r' || input_[position_] == '\n')) ++position_;
        }

        bool take(char c) {
            if (position_ < input_.size() && input_[position_] == c) {
                ++position_;
                return true;
            }
            return false;
        }

        bool parse_string(std::string* output) {
            if (!take('"')) return false;
            if (output) output->clear();
            while (position_ < input_.size()) {
                const unsigned char c = static_cast<unsigned char>(input_[position_++]);
                if (c == '"') return true;
                if (c < 0x20) return false;
                if (c != '\\') {
                    if (output) output->push_back(static_cast<char>(c));
                    continue;
                }
                if (position_ >= input_.size()) return false;
                const char escaped = input_[position_++];
                char decoded = 0;
                switch (escaped) {
                    case '"': decoded = '"'; break;
                    case '\\': decoded = '\\'; break;
                    case '/': decoded = '/'; break;
                    case 'b': decoded = '\b'; break;
                    case 'f': decoded = '\f'; break;
                    case 'n': decoded = '\n'; break;
                    case 'r': decoded = '\r'; break;
                    case 't': decoded = '\t'; break;
                    case 'u':
                        for (int i = 0; i < 4; ++i) {
                            if (position_ >= input_.size()) return false;
                            const char h = input_[position_++];
                            if (!((h >= '0' && h <= '9') || (h >= 'a' && h <= 'f') || (h >= 'A' && h <= 'F'))) return false;
                        }
                        decoded = '?';
                        break;
                    default: return false;
                }
                if (output) output->push_back(decoded);
            }
            return false;
        }

        bool parse_number() {
            const size_t start = position_;
            take('-');
            if (take('0')) {
                // A leading zero cannot be followed by another integer digit.
                if (position_ < input_.size() && input_[position_] >= '0' && input_[position_] <= '9') return false;
            } else {
                const size_t digits = position_;
                while (position_ < input_.size() && input_[position_] >= '0' && input_[position_] <= '9') ++position_;
                if (digits == position_) return false;
            }
            if (take('.')) {
                const size_t digits = position_;
                while (position_ < input_.size() && input_[position_] >= '0' && input_[position_] <= '9') ++position_;
                if (digits == position_) return false;
            }
            if (position_ < input_.size() && (input_[position_] == 'e' || input_[position_] == 'E')) {
                ++position_;
                if (position_ < input_.size() && (input_[position_] == '+' || input_[position_] == '-')) ++position_;
                const size_t digits = position_;
                while (position_ < input_.size() && input_[position_] >= '0' && input_[position_] <= '9') ++position_;
                if (digits == position_) return false;
            }
            return position_ > start;
        }

        bool parse_value() {
            skip_ws();
            if (position_ >= input_.size()) return false;
            if (input_[position_] == '"') return parse_string(nullptr);
            if (input_[position_] == '{') return parse_object(nullptr, nullptr);
            if (input_[position_] == '[') {
                ++position_;
                skip_ws();
                if (take(']')) return true;
                for (;;) {
                    if (!parse_value()) return false;
                    skip_ws();
                    if (take(']')) return true;
                    if (!take(',')) return false;
                }
            }
            if (input_.compare(position_, 4, "true") == 0) { position_ += 4; return true; }
            if (input_.compare(position_, 5, "false") == 0) { position_ += 5; return true; }
            if (input_.compare(position_, 4, "null") == 0) { position_ += 4; return true; }
            return parse_number();
        }

        bool parse_object(std::string*, std::string*) {
            if (!take('{')) return false;
            skip_ws();
            if (take('}')) return true;
            for (;;) {
                if (!parse_string(nullptr)) return false;
                skip_ws();
                if (!take(':') || !parse_value()) return false;
                skip_ws();
                if (take('}')) return true;
                if (!take(',')) return false;
                skip_ws();
            }
        }
    };

    static bool valid_metadata(const std::string& value) {
        JsonReader reader(value);
        return reader.is_object();
    }

    static std::string metadata_field(const std::string& value) {
        const std::string trimmed = trim(value);
        if (trimmed.empty()) return {};
        return ",\"metadata\":" + trimmed;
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
        bool padding = false;
        for (char c : input) {
            if (c == '=') { padding = true; continue; }
            if (padding) return {};
            const int value = base64_value(c);
            if (value < 0) return {};
            accumulator = (accumulator << 6) | static_cast<unsigned int>(value);
            bits += 6;
            if (bits >= 8) {
                bits -= 8;
                output.push_back(static_cast<char>((accumulator >> bits) & 0xFF));
            }
        }
        if (bits == 6) return {};
        return output;
    }

    static std::int64_t jwt_expiry(const std::string& token) {
        const size_t first = token.find('.');
        if (first == std::string::npos || first == 0) return 0;
        const size_t second = token.find('.', first + 1);
        if (second == std::string::npos || second == first + 1 || second + 1 >= token.size() ||
            token.find('.', second + 1) != std::string::npos) return 0;
        const std::string payload = base64url_decode(token.substr(first + 1, second - first - 1));
        if (payload.empty()) return 0;
        std::int64_t expiry = 0;
        JsonReader reader(payload);
        if (!reader.root_integer("exp", expiry) || expiry <= 0) return 0;
        return expiry;
    }

    static bool json_string_field(const std::string& json, const std::string& name, std::string& value) {
        JsonReader reader(json);
        return reader.root_string(name, value);
    }

    bool refresh_token(std::string& token, std::string* error, bool* transient_failure, bool force = false) {
        std::lock_guard<std::mutex> guard(token_mutex_);
        if (access_token_.empty()) {
            set_error(error, "AQEVYN client is not initialized.");
            return false;
        }
        FILETIME ft{};
        GetSystemTimeAsFileTime(&ft);
        ULARGE_INTEGER ticks{};
        ticks.LowPart = ft.dwLowDateTime;
        ticks.HighPart = ft.dwHighDateTime;
        const std::int64_t unix_now = static_cast<std::int64_t>(ticks.QuadPart / 10000000ULL - 11644473600ULL);
        if (!force && token_expires_at_ > unix_now + 120) {
            token = access_token_;
            return true;
        }

        std::string response;
        bool transient = false;
        if (!http_request("POST", "/api/games/" + url_encode(game_slug_) + "/achievement-token/refresh",
            "{}", access_token_, response, error, nullptr, &transient)) {
            if (transient_failure) *transient_failure = transient;
            return false;
        }

        std::string renewed;
        if (!json_string_field(response, "accessToken", renewed)) {
            set_error(error, "AQEVYN returned an invalid refreshed game token.");
            return false;
        }
        const std::int64_t expiry = jwt_expiry(renewed);
        if (expiry == 0 || expiry <= unix_now) {
            set_error(error, "AQEVYN returned a refreshed token with an invalid or expired expiry.");
            return false;
        }
        access_token_ = renewed;
        token_expires_at_ = expiry;
        token = access_token_;
        set_error(error, "");
        return true;
    }

    bool request(const char* method, const std::string& path, const std::string& body,
        std::string& response, std::string* error, bool* transient_failure = nullptr) {
        if (transient_failure) *transient_failure = false;
        response.clear();
        set_error(error, "");
        if (api_url_.empty() || game_slug_.empty()) {
            set_error(error, "AQEVYN client is not initialized.");
            return false;
        }
        std::string token;
        bool refresh_transient = false;
        if (!refresh_token(token, error, &refresh_transient)) {
            if (transient_failure) *transient_failure = refresh_transient;
            return false;
        }

        bool refreshed_after_401 = false;
        unsigned int retries = 0;
        for (;;) {
            DWORD status = 0;
            bool transport_failure = false;
            if (http_request(method, path, body, token, response, error, &status, &transport_failure)) {
                if (transient_failure) *transient_failure = false;
                return true;
            }

            if (status == 401 && !refreshed_after_401) {
                bool refresh_failed_transient = false;
                if (!refresh_token(token, error, &refresh_failed_transient, true)) {
                    if (transient_failure) *transient_failure = refresh_failed_transient;
                    return false;
                }
                refreshed_after_401 = true;
                continue;
            }

            const bool server_error = status >= 500 && status <= 599;
            const bool retryable = transport_failure || status == 429 || server_error;
            if (retryable && retries < max_retries_) {
                const unsigned int shift = (std::min)(retries, 4u);
                const DWORD delay = (std::min)(retry_delay_ms_ * (1u << shift), static_cast<DWORD>(10000));
                ++retries;
                if (delay) Sleep(delay);
                continue;
            }
            if (transient_failure) *transient_failure = transport_failure || server_error;
            return false;
        }
    }

    bool write_request(const std::string& path, const std::string& body,
        std::string& response, std::string* error) {
        bool transient_failure = false;
        if (request("POST", path, body, response, error, &transient_failure)) return true;

        bool queued = false;
        bool queue_enabled = false;
        {
            std::lock_guard<std::mutex> guard(queue_mutex_);
            queue_enabled = queue_on_network_failure_;
            if (queue_enabled && transient_failure && pending_.size() < max_pending_writes_) {
                pending_.push_back(PendingRequest{ path, body });
                queued = true;
            }
        }
        if (queued) {
            response = "{\"queued\":true}";
            set_error(error, "");
            return true;
        }
        if (queue_enabled && transient_failure) {
            set_error(error, "AQEVYN offline queue is full; the write was not stored.");
        }
        return false;
    }

    bool http_request(const char* method, const std::string& path, const std::string& body,
        const std::string& token, std::string& response, std::string* error,
        DWORD* status_code = nullptr, bool* transient_failure = nullptr) const {
        if (status_code) *status_code = 0;
        if (transient_failure) *transient_failure = false;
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
        if (host.empty() || object.empty() || verb.empty() || headers.empty() ||
            body.size() > (std::numeric_limits<DWORD>::max)() || headers.size() > (std::numeric_limits<DWORD>::max)()) {
            set_error(error, "AQEVYN request contains invalid or oversized data.");
            return false;
        }

        HINTERNET session = WinHttpOpen(L"AQEVYN-SDK/0.2", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session) {
            set_error(error, "Could not initialize WinHTTP (error " + std::to_string(GetLastError()) + ").");
            if (transient_failure) *transient_failure = true;
            return false;
        }
        if (!WinHttpSetTimeouts(session, resolve_timeout_ms_, connect_timeout_ms_, send_timeout_ms_, receive_timeout_ms_)) {
            const DWORD code = GetLastError();
            WinHttpCloseHandle(session);
            set_error(error, "Could not configure WinHTTP timeouts (error " + std::to_string(code) + ").");
            return false;
        }
        HINTERNET connection = WinHttpConnect(session, host.c_str(), parts.nPort, 0);
        if (!connection) {
            const DWORD code = GetLastError();
            WinHttpCloseHandle(session);
            set_error(error, "Could not connect to the AQEVYN API (error " + std::to_string(code) + ").");
            if (transient_failure) *transient_failure = true;
            return false;
        }
        const DWORD flags = parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET request_handle = WinHttpOpenRequest(connection, verb.c_str(), object.c_str(),
            nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (!request_handle) {
            const DWORD code = GetLastError();
            WinHttpCloseHandle(connection);
            WinHttpCloseHandle(session);
            set_error(error, "Could not create the AQEVYN HTTP request (error " + std::to_string(code) + ").");
            if (transient_failure) *transient_failure = true;
            return false;
        }

        const BOOL sent = WinHttpSendRequest(request_handle, headers.c_str(),
            static_cast<DWORD>(headers.size()), body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
            static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0);
        bool ok = sent && WinHttpReceiveResponse(request_handle, nullptr);
        DWORD status = 0, status_size = sizeof(status);
        if (ok) ok = WinHttpQueryHeaders(request_handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size, WINHTTP_NO_HEADER_INDEX);
        if (status_code) *status_code = status;

        response.clear();
        if (ok) {
            DWORD available = 0;
            do {
                available = 0;
                if (!WinHttpQueryDataAvailable(request_handle, &available)) { ok = false; break; }
                if (available == 0) break;
                if (response.size() + static_cast<std::size_t>(available) > max_response_bytes_) {
                    ok = false;
                    set_error(error, "AQEVYN API response exceeded the 2 MiB safety limit.");
                    break;
                }
                std::vector<char> buffer(available);
                DWORD read = 0;
                if (!WinHttpReadData(request_handle, buffer.data(), available, &read)) { ok = false; break; }
                if (read == 0) break;
                response.append(buffer.data(), read);
            } while (available > 0);
        }

        const DWORD last_error = ok ? ERROR_SUCCESS : GetLastError();
        WinHttpCloseHandle(request_handle);
        WinHttpCloseHandle(connection);
        WinHttpCloseHandle(session);

        if (!ok) {
            if (!error || error->empty()) {
                set_error(error, "AQEVYN HTTP request failed (WinHTTP error " + std::to_string(last_error) + ").");
            }
            if (transient_failure) *transient_failure = true;
            return false;
        }
        if (status < 200 || status >= 300) {
            set_error(error, "AQEVYN API error (" + std::to_string(status) + "): " + response);
            if (transient_failure && status >= 500 && status <= 599) *transient_failure = true;
            return false;
        }
        set_error(error, "");
        return true;
    }
};

} // namespace aqevyn
