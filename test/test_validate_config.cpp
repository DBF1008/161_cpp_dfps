/*
 * test_validate_config.cpp - Standalone regression test for config validation
 *
 * This file duplicates the parsing/validation logic from DynamicFps so it can
 * be compiled and tested on the host without the full dfps build tree (which
 * depends on spdlog, scnlib, Android NDK, etc.).
 *
 * Build:
 *   g++ -std=c++17 -o test_validate_config test_validate_config.cpp
 *
 * Run:
 *   ./test_validate_config
 */

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>

// --- Constants (must match dynamic_fps.cpp) ---
constexpr bool DEFAULT_USE_SF_BACKDOOR = false;
constexpr char UNIVERSIAL_PKG_NAME[] = "*";
constexpr char OFFSCREEN_PKG_NAME[] = "-";

// --- Validation logic (must match DynamicFps::ValidateConfig) ---

struct FpsRule {
    int idle = 0;
    int active = 0;
};

std::string TrimString(const std::string &str) {
    if (str.empty()) return str;
    auto firstScan = str.find_first_not_of(" \n\r");
    auto first = (firstScan == std::string::npos) ? str.length() : firstScan;
    auto last = str.find_last_not_of(" \n\r");
    return str.substr(first, last - first + 1);
}

bool IsInvalidRule(const FpsRule &rule, bool useSfBackdoor) {
    auto isDefault = [](const FpsRule &r) { return r.idle == -1 && r.active == -1; };
    auto isSfBackdoor = [](const FpsRule &r) { return r.idle < 20 && r.active < 20; };
    return !isDefault(rule) && useSfBackdoor != isSfBackdoor(rule);
}

bool ParseLine(const std::string &line, bool &useSfBackdoor,
               bool &hasOffscreen, bool &hasUniversial,
               FpsRule &offscreen, FpsRule &universial,
               std::map<std::string, FpsRule> &rules,
               std::string &errMsg) {
    auto isComment = [](const std::string &l) { return l[0] == '#'; };
    auto isTunable = [](const std::string &l) { return l[0] == '/'; };

    char name[256], value[256];
    name[0] = '\0';
    value[0] = '\0';

    if (line.empty() || isComment(line)) return true;

    if (isTunable(line)) {
        if (sscanf(line.c_str(), "/%s %s", name, value) == 2) {
            std::string tunable(name), val(value);
            if (tunable == "useSfBackdoor") {
                try { useSfBackdoor = (std::stoi(val) > 0); }
                catch (...) { errMsg = "Invalid value for tunable 'useSfBackdoor': " + val; return false; }
            } else if (tunable == "touchSlackMs") {
                try { std::stoi(val); }
                catch (...) { errMsg = "Invalid value for tunable 'touchSlackMs': " + val; return false; }
            } else if (tunable == "enableMinBrightness") {
                try { std::stoi(val); }
                catch (...) { errMsg = "Invalid value for tunable 'enableMinBrightness': " + val; return false; }
            }
        }
    } else {
        FpsRule rule;
        if (sscanf(line.c_str(), "%s %d %d", name, &rule.idle, &rule.active) == 3) {
            std::string pkgName(name);
            if (pkgName == UNIVERSIAL_PKG_NAME) { hasUniversial = true; universial = rule; }
            else if (pkgName == OFFSCREEN_PKG_NAME) { hasOffscreen = true; offscreen = rule; }
            else { rules.emplace(pkgName, rule); }
        }
    }
    return true;
}

std::string ValidateConfig(const std::string &configPath) {
    FILE *fp = fopen(configPath.c_str(), "re");
    if (!fp) return "Cannot open config '" + configPath + "'";

    bool useSfBackdoor = DEFAULT_USE_SF_BACKDOOR;
    bool hasOffscreen = false, hasUniversial = false;
    FpsRule offscreen = {}, universial = {};
    std::map<std::string, FpsRule> rules;

    char buf[256];
    while (!feof(fp)) {
        buf[0] = '\0';
        fgets(buf, sizeof(buf), fp);
        auto line = TrimString(buf);
        std::string errMsg;
        if (!ParseLine(line, useSfBackdoor, hasOffscreen, hasUniversial,
                       offscreen, universial, rules, errMsg)) {
            fclose(fp);
            return errMsg;
        }
    }
    fclose(fp);

    if (!hasOffscreen) return "Offscreen rule not specified in the config file";
    if (!hasUniversial) return "Default rule not specified in the config file";

    if (IsInvalidRule(offscreen, useSfBackdoor)) return "Rule of 'offscreen' is invalid";
    if (IsInvalidRule(universial, useSfBackdoor)) return "Rule of 'default' is invalid";
    for (const auto &[name, rule] : rules) {
        if (IsInvalidRule(rule, useSfBackdoor)) return "Rule of '" + name + "' is invalid";
    }

    return {};
}

// --- Test harness ---

int passed = 0, failed = 0;

void expect_valid(const std::string &path, const std::string &test_name) {
    auto err = ValidateConfig(path);
    if (err.empty()) {
        std::cout << "PASS: " << test_name << "\n";
        passed++;
    } else {
        std::cout << "FAIL: " << test_name << " (expected valid, got: " << err << ")\n";
        failed++;
    }
}

void expect_invalid(const std::string &path, const std::string &test_name,
                    const std::string &expected_substring) {
    auto err = ValidateConfig(path);
    if (err.empty()) {
        std::cout << "FAIL: " << test_name << " (expected invalid, got valid)\n";
        failed++;
    } else if (err.find(expected_substring) != std::string::npos) {
        std::cout << "PASS: " << test_name << " (error: " << err << ")\n";
        passed++;
    } else {
        std::cout << "FAIL: " << test_name
                  << " (expected error containing '" << expected_substring
                  << "', got: " << err << ")\n";
        failed++;
    }
}

// Helper to write a temp config file for inline tests
std::string write_temp_config(const std::string &content, const std::string &suffix) {
    std::string path = "/tmp/dfps_test_" + suffix + ".txt";
    FILE *fp = fopen(path.c_str(), "w");
    if (fp) {
        fputs(content.c_str(), fp);
        fclose(fp);
    }
    return path;
}

int main() {
    const std::string configs_dir = "test/configs";

    std::cout << "=== Config validation regression tests ===\n\n";

    // --- Part 1: Valid configs ---
    std::cout << "--- Valid configs ---\n";
    expect_valid(configs_dir + "/valid_default.txt",
                 "valid_default: standard config");
    expect_valid(configs_dir + "/valid_sf_backdoor.txt",
                 "valid_sf_backdoor: SF backdoor config");
    expect_valid(configs_dir + "/valid_minimal.txt",
                 "valid_minimal: minimal config");
    expect_valid(configs_dir + "/valid_with_comments.txt",
                 "valid_with_comments: config with comments");

    std::cout << "\n--- Invalid configs ---\n";
    expect_invalid(configs_dir + "/invalid_missing_offscreen.txt",
                   "invalid_missing_offscreen: missing offscreen rule",
                   "Offscreen rule not specified");
    expect_invalid(configs_dir + "/invalid_missing_default.txt",
                   "invalid_missing_default: missing default rule",
                   "Default rule not specified");
    expect_invalid(configs_dir + "/invalid_backdoor_mismatch.txt",
                   "invalid_backdoor_mismatch: Hz rules with backdoor=0",
                   "is invalid");
    expect_invalid(configs_dir + "/invalid_hz_with_backdoor.txt",
                   "invalid_hz_with_backdoor: backdoor rules with backdoor=1",
                   "is invalid");
    expect_invalid(configs_dir + "/invalid_bad_tunable.txt",
                   "invalid_bad_tunable: non-numeric tunable",
                   "Invalid value");

    std::cout << "\n--- Edge cases ---\n";
    expect_invalid("/nonexistent/path/config.txt",
                   "nonexistent_file: file not found",
                   "Cannot open config");

    // Inline test: empty config
    auto empty_path = write_temp_config("", "empty");
    expect_invalid(empty_path, "empty_config: no rules at all",
                   "Offscreen rule not specified");

    // Inline test: only comments
    auto comments_path = write_temp_config("# just a comment\n# another\n", "comments_only");
    expect_invalid(comments_path, "comments_only: only comments",
                   "Offscreen rule not specified");

    // Inline test: useSfBackdoor with non-numeric value
    auto bad_sf_path = write_temp_config(
        "/useSfBackdoor yes\n- -1 -1\n* 60 120\n", "bad_sf_value");
    expect_invalid(bad_sf_path, "bad_useSfBackdoor_value: non-numeric",
                   "Invalid value for tunable 'useSfBackdoor'");

    // Inline test: switching from standard to backdoor mode correctly validates
    // useSfBackdoor 1 with Hz-style rules should fail
    auto switch_fail_path = write_temp_config(
        "/useSfBackdoor 1\n- -1 -1\n* 60 120\n", "switch_mode_fail");
    expect_invalid(switch_fail_path, "switch_to_backdoor_with_hz_rules: should reject",
                   "is invalid");

    // useSfBackdoor 1 with backdoor-style rules should pass
    auto switch_ok_path = write_temp_config(
        "/useSfBackdoor 1\n- -1 -1\n* 2 3\n", "switch_mode_ok");
    expect_valid(switch_ok_path, "switch_to_backdoor_with_backdoor_rules: should accept");

    // Inline test: valid config with all tunables
    auto all_tunables_path = write_temp_config(
        "/useSfBackdoor 0\n/touchSlackMs 2000\n/enableMinBrightness 16\n"
        "com.test.app 60 90\n- -1 -1\n* 60 120\n", "all_tunables");
    expect_valid(all_tunables_path, "all_tunables: valid with all settings");

    std::cout << "\n================================\n";
    std::cout << "Results: " << passed << "/" << (passed + failed)
              << " passed, " << failed << " failed\n";
    std::cout << "================================\n";

    return failed > 0 ? 1 : 0;
}
