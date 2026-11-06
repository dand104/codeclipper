export module codeclipper:filter;
import std;
import :config;

namespace codeclipper {

    [[nodiscard]] constexpr bool matchBracket(char c, std::string_view pat, size_t& p) noexcept {
        if (c == '/') return false;

        size_t i = p + 1;
        if (i >= pat.size()) return false;

        bool negated = false;
        if (pat[i] == '!' || pat[i] == '^') {
            negated = true;
            ++i;
        }

        bool matched = false;
        bool first = true;

        while (i < pat.size()) {
            if (pat[i] == ']' && !first) {
                p = i + 1;
                return negated ? !matched : matched;
            }
            first = false;

            char startChar = pat[i++];
            if (startChar == '\\' && i < pat.size()) {
                startChar = pat[i++];
            }

            if (i + 1 < pat.size() && pat[i] == '-' && pat[i + 1] != ']') {
                ++i;
                char endChar = pat[i++];
                if (endChar == '\\' && i < pat.size()) {
                    endChar = pat[i++];
                }
                if (startChar <= c && c <= endChar) {
                    matched = true;
                }
            } else if (c == startChar) {
                matched = true;
            }
        }

        if (c == '[') {
            ++p;
            return true;
        }
        return false;
    }

    export [[nodiscard]] constexpr bool globMatch(std::string_view str, std::string_view pat) noexcept {
        size_t s = 0;
        size_t p = 0;
        size_t starPat = std::string_view::npos;
        size_t starStr = 0;

        while (s < str.size()) {
            if (p + 1 < pat.size() && pat[p] == '*' && pat[p + 1] == '*') {
                while (p < pat.size() && pat[p] == '*') ++p;
                if (p == pat.size()) return true;

                if (pat[p] == '/') {
                    ++p;
                    if (globMatch(str.substr(s), pat.substr(p))) return true;
                    for (size_t i = s; i < str.size(); ++i) {
                        if (str[i] == '/' && globMatch(str.substr(i + 1), pat.substr(p))) {
                            return true;
                        }
                    }
                    return false;
                }

                for (size_t i = s; i <= str.size(); ++i) {
                    if (globMatch(str.substr(i), pat.substr(p))) {
                        return true;
                    }
                }
                return false;
            }

            if (p < pat.size() && pat[p] == '*') {
                starPat = p++;
                starStr = s;
                continue;
            }

            if (p < pat.size() && pat[p] == '?' && str[s] != '/') {
                ++s;
                ++p;
                continue;
            }

            if (p < pat.size() && pat[p] == '[') {
                if (matchBracket(str[s], pat, p)) {
                    ++s;
                    continue;
                }
            } else if (p < pat.size() && pat[p] == '\\') {
                ++p;
                if (p < pat.size() && pat[p] == str[s]) {
                    ++s;
                    ++p;
                    continue;
                }
            } else if (p < pat.size() && pat[p] == str[s]) {
                ++s;
                ++p;
                continue;
            }

            if (starPat != std::string_view::npos && str[starStr] != '/') {
                p = starPat + 1;
                s = ++starStr;
                continue;
            }

            return false;
        }

        while (p < pat.size() && pat[p] == '*') ++p;
        return p == pat.size();
    }

    export [[nodiscard]] std::vector<std::string> expandBraces(std::string_view pattern) {
        size_t openBrace = std::string_view::npos;
        size_t closeBrace = std::string_view::npos;
        int depth = 0;
        bool hasComma = false;

        for (size_t i = 0; i < pattern.size(); ++i) {
            if (pattern[i] == '\\') {
                ++i;
                continue;
            }
            if (pattern[i] == '{') {
                if (depth == 0) openBrace = i;
                ++depth;
            } else if (pattern[i] == '}' && depth > 0) {
                --depth;
                if (depth == 0) {
                    closeBrace = i;
                    break;
                }
            } else if (pattern[i] == ',' && depth == 1) {
                hasComma = true;
            }
        }

        if (openBrace == std::string_view::npos || closeBrace == std::string_view::npos || !hasComma) {
            return {std::string(pattern)};
        }

        const auto prefix = pattern.substr(0, openBrace);
        const auto body   = pattern.substr(openBrace + 1, closeBrace - openBrace - 1);
        const auto suffix = pattern.substr(closeBrace + 1);

        std::vector<std::string> results;
        size_t partStart = 0;
        depth = 0;

        for (size_t i = 0; i <= body.size(); ++i) {
            if (i < body.size() && body[i] == '\\') {
                ++i;
                continue;
            }
            if (i < body.size()) {
                if (body[i] == '{') ++depth;
                else if (body[i] == '}' && depth > 0) --depth;
            }
            if (i == body.size() || (body[i] == ',' && depth == 0)) {
                std::string combined;
                combined.reserve(prefix.size() + (i - partStart) + suffix.size());
                combined.append(prefix);
                combined.append(body.substr(partStart, i - partStart));
                combined.append(suffix);

                for (auto&& expanded : expandBraces(combined)) {
                    results.push_back(std::move(expanded));
                }
                partStart = i + 1;
            }
        }
        return results;
    }

    export class PathFilter {
    public:
        explicit PathFilter(const RuntimeConfig& config) : m_config(config) {
            for (const auto& pat : config.onlyPatterns) {
                compileRuleInto(pat, m_onlyRules);
            }
            for (const auto& pat : config.ignorePatterns) {
                compileRuleInto(pat, m_ignoreRules);
            }
        }

        void pushDirectory(const fs::path& dir) {
            if (m_rulesStack.empty()) {
                m_rootDir = dir;
            }

            std::string relBase;
            if (!m_rulesStack.empty() && !m_rootDir.empty()) {
                std::error_code ec;
                auto rel = fs::relative(dir, m_rootDir, ec);
                if (!ec && rel != ".") {
                    relBase = rel.generic_string();
                }
            }

            if (m_config.ignoreGitIgnore) {
                return;
            }
            loadGitIgnore(dir);
        }

        void popDirectory() {
            if (!m_rulesStack.empty()) {
                m_rulesStack.pop_back();
            }
        }

        [[nodiscard]] bool isIgnored(const fs::path& relativePath, bool isDirectory) const {
            if (relativePath.empty() || relativePath == ".") return false;

            const std::string pathStr = relativePath.generic_string();

            if (pathStr == ".git" || pathStr.starts_with(".git/")) {
                return true;
            }

            if (m_onlyRules.empty()) {
                for (const auto& part : relativePath) {
                    const std::string s = part.generic_string();
                    if (s.starts_with('.') && s != "." && s != ".." && s != ".gitignore") {
                        return true;
                    }
                }
            }

            if (!checkOnlyRules(pathStr, isDirectory)) return true;
            if (evaluateRules(pathStr, isDirectory, m_ignoreRules).value_or(false)) return true;

            bool ignored = false;
            for (const auto& scope : m_rulesStack) {
                std::string_view scopedPath = pathStr;
                if (!scope.baseRelPath.empty()) {
                    if (!scopedPath.starts_with(scope.baseRelPath) ||
                        scopedPath.size() <= scope.baseRelPath.size() ||
                        scopedPath[scope.baseRelPath.size()] != '/') {
                        continue;
                    }
                    scopedPath.remove_prefix(scope.baseRelPath.size() + 1);
                }

                if (auto res = evaluateRules(scopedPath, isDirectory, scope.rules)) {
                    ignored = *res;
                }
            }
            return ignored;
        }

    private:
        struct GlobRule {
            std::string pattern;
            std::vector<std::string> segments;
            bool isNegation{false};
            bool isDirectoryOnly{false};
            bool isAnchored{false};
        };

        struct ScopedRules {
            std::string baseRelPath;
            std::vector<GlobRule> rules;
        };

        const RuntimeConfig& m_config;
        fs::path m_rootDir;
        std::vector<GlobRule> m_onlyRules;
        std::vector<GlobRule> m_ignoreRules;
        std::vector<ScopedRules> m_rulesStack;

        [[nodiscard]] static std::string normalizeSlashes(std::string_view raw) {
            std::string out;
            out.reserve(raw.size());
            for (size_t i = 0; i < raw.size(); ++i) {
                if (raw[i] == '\\' && i + 1 < raw.size()) {
                    const char next = raw[i + 1];
                    if (std::string_view("*?[]{}!# ").contains(next)) {
                        out.push_back('\\');
                        out.push_back(next);
                        ++i;
                        continue;
                    }
                    out.push_back('/');
                } else {
                    out.push_back(raw[i]);
                }
            }
            auto [first, last] = std::ranges::unique(out, [](char a, char b) {
                return a == '/' && b == '/';
            });
            out.erase(first, last);
            return out;
        }

        static void compileRuleInto(std::string_view rawLine, std::vector<GlobRule>& outRules) {
            const auto start = rawLine.find_first_not_of(" \t");
            if (start == std::string_view::npos || rawLine[start] == '#') return;
            const auto end = rawLine.find_last_not_of(" \t\r\n");
            std::string_view trimmed = rawLine.substr(start, end - start + 1);
            if (trimmed.empty()) return;

            bool isNegation = false;
            if (trimmed.starts_with('!')) {
                isNegation = true;
                trimmed.remove_prefix(1);
            } else if (trimmed.starts_with("\\!") || trimmed.starts_with("\\#")) {
                trimmed.remove_prefix(1);
            }

            const std::string normalized = normalizeSlashes(trimmed);
            for (std::string p : expandBraces(normalized)) {
                if (p.starts_with("./")) {
                    p.erase(0, 2);
                }
                if (p == "." || p.empty()) {
                    if (normalized == "." || normalized == "./") {
                        p = "**";
                    } else {
                        continue;
                    }
                }

                GlobRule rule;
                rule.isNegation = isNegation;

                if (p.ends_with('/')) {
                    rule.isDirectoryOnly = true;
                    p.pop_back();
                }
                if (p.starts_with('/')) {
                    rule.isAnchored = true;
                    p.erase(0, 1);
                }
                if (p.empty()) continue;

                if (p.contains('/')) {
                    rule.isAnchored = true;
                }

                for (const auto part : std::views::split(p, '/')) {
                    rule.segments.emplace_back(part.begin(), part.end());
                }
                rule.pattern = std::move(p);
                outRules.push_back(std::move(rule));
            }
        }

        void loadGitIgnore(const fs::path& dir, std::string relBase) {
            std::vector<GlobRule> currentRules;
            const auto gitignorePath = dir / ".gitignore";

            if (std::ifstream file(gitignorePath); file.is_open()) {
                std::string line;
                while (std::getline(file, line)) {
                    compileRuleInto(line, currentRules);
                }
            }
            m_rulesStack.push_back({std::move(relBase), std::move(currentRules)});
        }

        [[nodiscard]] static bool matchSingleRule(std::string_view relPath, bool isDirectory, const GlobRule& rule) noexcept {
            if (rule.pattern.empty()) return false;

            if (rule.isAnchored) {
                if ((!rule.isDirectoryOnly || isDirectory) && globMatch(relPath, rule.pattern)) {
                    return true;
                }
                for (size_t pos = relPath.find('/'); pos != std::string_view::npos; pos = relPath.find('/', pos + 1)) {
                    if (globMatch(relPath.substr(0, pos), rule.pattern)) {
                        return true;
                    }
                }
                return false;
            }

            size_t start = 0;
            while (start < relPath.size()) {
                const size_t slash = relPath.find('/', start);
                if (slash == std::string_view::npos) {
                    if (!rule.isDirectoryOnly || isDirectory) {
                        return globMatch(relPath.substr(start), rule.pattern);
                    }
                    return false;
                }
                if (globMatch(relPath.substr(start, slash - start), rule.pattern)) {
                    return true;
                }
                start = slash + 1;
            }
            return false;
        }

        [[nodiscard]] static std::optional<bool> evaluateRules(
            std::string_view relPath,
            bool isDirectory,
            const std::vector<GlobRule>& rules) noexcept
        {
            std::optional<bool> matched;
            for (const auto& rule : rules) {
                if (matchSingleRule(relPath, isDirectory, rule)) {
                    matched = !rule.isNegation;
                }
            }
            return matched;
        }

        [[nodiscard]] bool canTraverseDirectory(std::string_view dirPath) const noexcept {
            for (const auto& rule : m_onlyRules) {
                if (rule.isNegation) continue;
                if (!rule.isAnchored) return true;

                size_t segIdx = 0;
                size_t start = 0;
                bool prefixMatches = true;

                while (start < dirPath.size() && segIdx < rule.segments.size()) {
                    const auto& patSeg = rule.segments[segIdx];
                    if (patSeg.contains("**")) {
                        return true;
                    }

                    const size_t slash = dirPath.find('/', start);
                    const auto dirSeg = (slash == std::string_view::npos)
                        ? dirPath.substr(start)
                        : dirPath.substr(start, slash - start);

                    if (!globMatch(dirSeg, patSeg)) {
                        prefixMatches = false;
                        break;
                    }

                    ++segIdx;
                    if (slash == std::string_view::npos) break;
                    start = slash + 1;
                }

                if (prefixMatches && segIdx <= rule.segments.size()) {
                    return true;
                }
            }
            return false;
        }

        [[nodiscard]] bool checkOnlyRules(std::string_view pathStr, bool isDirectory) const noexcept {
            if (m_onlyRules.empty()) return true;

            if (evaluateRules(pathStr, isDirectory, m_onlyRules).value_or(false)) {
                return true;
            }
            if (isDirectory) {
                return canTraverseDirectory(pathStr);
            }
            return false;
        }
    };
}