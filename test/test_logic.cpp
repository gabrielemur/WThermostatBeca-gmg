// Host-side C++ unit tests for WUpdateChecker and WMdns pure helpers.
// Compiles directly against the extracted production functions via test/extract_helpers.py.

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <iostream>
#include <sstream>

// --- Minimal Arduino / ESP8266 shims for host testing ---
using byte = unsigned char;
#define F(x) (x)

static unsigned long g_fake_millis = 0;
static inline unsigned long millis() { return g_fake_millis; }
static inline void delay(unsigned long) { g_fake_millis += 1; }
static inline void yield() {}

class String {
public:
    std::string s;
    String() = default;
    String(const char* c) : s(c ? c : "") {}
    String(const std::string& str) : s(str) {}
    String(char c) : s(1, c) {}

    const char* c_str() const { return s.c_str(); }
    unsigned int length() const { return static_cast<unsigned int>(s.size()); }
    char charAt(unsigned int i) const { return s.at(i); }
    bool endsWith(const char* suf) const {
        size_t sl = strlen(suf);
        return s.size() >= sl && s.compare(s.size() - sl, sl, suf) == 0;
    }
    String substring(unsigned int from) const {
        return from >= s.size() ? String("") : String(s.substr(from));
    }
    String substring(unsigned int from, unsigned int to) const {
        if (from >= s.size()) return String("");
        if (to > s.size()) to = static_cast<unsigned int>(s.size());
        return to <= from ? String("") : String(s.substr(from, to - from));
    }
    void toLowerCase() {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    int indexOf(const char* needle) const {
        size_t pos = s.find(needle);
        return pos == std::string::npos ? -1 : static_cast<int>(pos);
    }
    int toInt() const { return static_cast<int>(std::strtol(s.c_str(), nullptr, 10)); }
    String& operator+=(char c) { s.push_back(c); return *this; }
    String& operator+=(const char* c) { if (c) s.append(c); return *this; }
    String& operator+=(const String& o) { s.append(o.s); return *this; }
    bool operator==(const char* c) const { return s == (c ? c : ""); }
};

class WiFiClient {
public:
    std::string data;
    size_t pos = 0;
    bool open = true;
    explicit WiFiClient(const std::string& payload) : data(payload) {}
    int available() const { return static_cast<int>(data.size() - pos); }
    int read() {
        if (pos >= data.size()) return -1;
        return static_cast<unsigned char>(data[pos++]);
    }
    bool connected() const { return open && pos < data.size(); }
};

#include "wt_test_extracted.h"

// --- Tiny test harness ---
static int g_tests_run = 0;
static int g_tests_failed = 0;

#define ASSERT_TRUE(expr) do { \
    g_tests_run++; \
    if (!(expr)) { \
        g_tests_failed++; \
        std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " << #expr << "\n"; \
    } \
} while (0)

#define ASSERT_FALSE(expr) ASSERT_TRUE(!(expr))

#define ASSERT_STREQ(a, b) do { \
    g_tests_run++; \
    std::string _a = (a) ? (a) : ""; \
    std::string _b = (b) ? (b) : ""; \
    if (_a != _b) { \
        g_tests_failed++; \
        std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": got \"" << _a << "\" expected \"" << _b << "\"\n"; \
    } \
} while (0)

static void test_version_comparison() {
    // Stable upgrades
    ASSERT_TRUE(upd::isNewerVersion("2026.12.6-gmg", "2026.12.7-gmg"));
    ASSERT_TRUE(upd::isNewerVersion("2026.12.6-gmg", "v2026.12.7-gmg"));
    ASSERT_TRUE(upd::isNewerVersion("2026.12.6-gmg", "2027.1.0-gmg"));
    ASSERT_FALSE(upd::isNewerVersion("2026.12.6-gmg", "2026.12.6-gmg"));
    ASSERT_FALSE(upd::isNewerVersion("2026.12.6-gmg", "v2026.12.6-gmg"));
    ASSERT_FALSE(upd::isNewerVersion("2026.12.6-gmg", "2026.12.5-gmg"));

    // Prerelease ordering: alpha < beta1 < beta2 < rc1 < stable
    ASSERT_TRUE(upd::isNewerVersion("2026.12.6-gmg", "2026.12.7-beta1-gmg"));
    ASSERT_TRUE(upd::isNewerVersion("2026.12.7-alpha1-gmg", "2026.12.7-beta1-gmg"));
    ASSERT_TRUE(upd::isNewerVersion("2026.12.7-beta1-gmg", "2026.12.7-beta2-gmg"));
    ASSERT_TRUE(upd::isNewerVersion("2026.12.7-beta2-gmg", "2026.12.7-rc1-gmg"));
    ASSERT_TRUE(upd::isNewerVersion("2026.12.7-rc1-gmg", "2026.12.7-gmg"));
    ASSERT_FALSE(upd::isNewerVersion("2026.12.7-gmg", "2026.12.7-rc1-gmg"));
    ASSERT_FALSE(upd::isNewerVersion("2026.12.7-beta2-gmg", "2026.12.7-beta1-gmg"));

    // Invalid inputs
    ASSERT_FALSE(upd::isNewerVersion("2026.12.6-gmg", ""));
    ASSERT_FALSE(upd::isNewerVersion("2026.12.6-gmg", "not-a-version"));
    ASSERT_TRUE(upd::isNewerVersion("undefined", "2026.12.6-gmg"));
}

static void test_parse_single_release() {
    const std::string json = R"({
        "url": "https://api.github.com/repos/example/releases/1",
        "author": {"login": "bot", "html_url": "https://github.com/bot"},
        "tag_name": "v2026.12.7-gmg",
        "draft": false,
        "prerelease": false,
        "html_url": "https://github.com/gabrielemur/WThermostatBeca-gmg/releases/tag/v2026.12.7-gmg",
        "assets": [
            {"name": "fw.bin", "html_url": "https://github.com/wrong-asset-url"}
        ],
        "body": "Line 1\r\nLine \"2\" with \\slash\\\tand unicode \u2022 dot"
    })";
    g_fake_millis = 0;
    WiFiClient client(json);
    char tag[40], url[128], body[251];
    bool ok = upd::parseReleaseStream(&client, false, tag, sizeof(tag), url, sizeof(url), body, sizeof(body));
    ASSERT_TRUE(ok);
    ASSERT_STREQ(tag, "v2026.12.7-gmg");
    ASSERT_STREQ(url, "https://github.com/gabrielemur/WThermostatBeca-gmg/releases/tag/v2026.12.7-gmg");
    ASSERT_STREQ(body, "Line 1 Line \"2\" with \\slash\\ and unicode   dot");
}

static void test_parse_release_array_skips_draft_and_filters_prerelease() {
    const std::string json = R"([
        {
            "tag_name": "v2026.12.9-draft-gmg",
            "draft": true,
            "prerelease": false,
            "html_url": "https://github.com/draft",
            "body": "Draft notes"
        },
        {
            "tag_name": "v2026.12.8-beta1-gmg",
            "draft": false,
            "prerelease": true,
            "html_url": "https://github.com/beta1",
            "body": "Beta notes"
        },
        {
            "tag_name": "v2026.12.7-gmg",
            "draft": false,
            "prerelease": false,
            "html_url": "https://github.com/stable",
            "body": "Stable notes"
        }
    ])";

    // allowPrerelease = true -> picks beta1 (skips draft)
    {
        g_fake_millis = 0;
        WiFiClient client(json);
        char tag[40], url[128], body[251];
        ASSERT_TRUE(upd::parseReleaseStream(&client, true, tag, sizeof(tag), url, sizeof(url), body, sizeof(body)));
        ASSERT_STREQ(tag, "v2026.12.8-beta1-gmg");
        ASSERT_STREQ(url, "https://github.com/beta1");
        ASSERT_STREQ(body, "Beta notes");
    }

    // allowPrerelease = false -> skips draft and beta1, picks stable
    {
        g_fake_millis = 0;
        WiFiClient client(json);
        char tag[40], url[128], body[251];
        ASSERT_TRUE(upd::parseReleaseStream(&client, false, tag, sizeof(tag), url, sizeof(url), body, sizeof(body)));
        ASSERT_STREQ(tag, "v2026.12.7-gmg");
        ASSERT_STREQ(url, "https://github.com/stable");
        ASSERT_STREQ(body, "Stable notes");
    }
}

static void test_parse_truncates_long_body() {
    std::string longBody(400, 'A');
    std::string json = std::string(R"({"tag_name":"v2026.12.7-gmg","draft":false,"prerelease":false,"html_url":"https://x","body":")")
                       + longBody + R"("})";
    g_fake_millis = 0;
    WiFiClient client(json);
    char tag[40], url[128], body[251];
    ASSERT_TRUE(upd::parseReleaseStream(&client, false, tag, sizeof(tag), url, sizeof(url), body, sizeof(body)));
    ASSERT_TRUE(strlen(body) == 250);
}

static void test_sanitize_and_json_escape() {
    ASSERT_STREQ(upd::sanitizeSlug("Living Room-1").c_str(), "living_room_1");
    ASSERT_STREQ(upd::sanitizeSlug("BHT-002_Main!").c_str(), "bht_002_main");
    ASSERT_STREQ(upd::jsonEscape("a\"b\\c\nd\re\tf").c_str(), "\"a\\\"b\\\\c\\nd\\re\\tf\"");

    ASSERT_STREQ(mdns::sanitizeMdnsName("  Living Room.local ").c_str(), "livingroom");
    ASSERT_STREQ(mdns::sanitizeMdnsName("My_Thermostat--1.local").c_str(), "my-thermostat-1");
    ASSERT_STREQ(mdns::sanitizeMdnsName("----").c_str(), "");
}

int main() {
    test_version_comparison();
    test_parse_single_release();
    test_parse_release_array_skips_draft_and_filters_prerelease();
    test_parse_truncates_long_body();
    test_sanitize_and_json_escape();

    std::cout << "C++ logic tests: " << (g_tests_run - g_tests_failed) << "/" << g_tests_run << " passed";
    if (g_tests_failed > 0) {
        std::cout << " (" << g_tests_failed << " FAILED)\n";
        return 1;
    }
    std::cout << "\n";
    return 0;
}
