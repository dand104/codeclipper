export module codeclipper:filter;
import std;
import :config;

namespace codeclipper {

    [[nodiscard]] constexpr std::size_t findClosingBracket(std::string_view pat, std::size_t openPos) noexcept {
        std::size_t i = openPos + 1;
        if (i < pat.size() && (pat[i] == '!' || pat[i] == '^')) {
            ++i;
        }
        bool first = true;
        while (i < pat.size()) {
            if (pat[i] == ']' && !first) {
                return i;
            }
            first = false;
            if (pat[i] == '\\' && i + 1 < pat.size()) {
                i += 2;
            } else {
                ++i;
            }
        }
        return std::string_view::npos;
    }

    [[nodiscard]] constexpr bool matchBracketClass(
        char c,
        std::string_view pat,
        std::size_t contentStart,
        std::size_t contentEnd) noexcept
    {
        if (c == '/') return false;

        const auto uc = static_cast<unsigned char>(c);
        std::size_t i = contentStart;
        bool negated = false;
        if (i < contentEnd && (pat[i] == '!' || pat[i] == '^')) {
            negated = true;
            ++i;
        }

        bool matched = false;
        while (i < contentEnd) {
            char startChar = pat[i++];
            if (startChar == '\\' && i < contentEnd) {
                startChar = pat[i++];
            }

            if (i + 1 < contentEnd && pat[i] == '-') {
                ++i;
                char endChar = pat[i++];
                if (endChar == '\\' && i < contentEnd) {
                    endChar = pat[i++];
                }
                if (static_cast<unsigned char>(startChar) <= uc &&
                    uc <= static_cast<unsigned char>(endChar)) {
                    matched = true;
                }
            } else if (c == startChar) {
                matched = true;
            }
        }
        return negated ? !matched : matched;
    }

    export [[nodiscard]] constexpr bool globMatch(std::string_view str, std::string_view pat) {
        const std::size_t n = str.size();
        constexpr std::size_t kStackCap = 512;
        std::array<std::uint8_t, kStackCap> stackBuf{};
        std::vector<std::uint8_t> heapBuf;

        std::uint8_t* dp = nullptr;
        if (n < kStackCap) {
            dp = stackBuf.data();
        } else {
            heapBuf.assign(n + 1, 0);
            dp = heapBuf.data();
        }
        dp[0] = 1;

        std::size_t p = 0;
        while (p < pat.size()) {
            if (p + 1 < pat.size() && pat[p] == '*' && pat[p + 1] == '*') {
                const bool atSegmentStart = (p == 0 || pat[p - 1] == '/');
                while (p < pat.size() && pat[p] == '*') ++p;

                if (atSegmentStart && p < pat.size() && pat[p] == '/') {
                    ++p;
                    bool active = false;
                    for (std::size_t s = 0; s <= n; ++s) {
                        if (dp[s] != 0) active = true;
                        if (active && (s == 0 || str[s - 1] == '/')) {
                            dp[s] = 1;
                        }
                    }
                } else {
                    bool active = false;
                    for (std::size_t s = 0; s <= n; ++s) {
                        if (dp[s] != 0) active = true;
                        if (active) dp[s] = 1;
                    }
                }
                continue;
            }

            if (pat[p] == '*') {
                ++p;
                bool active = false;
                for (std::size_t s = 0; s <= n; ++s) {
                    if (s > 0 && str[s - 1] == '/') {
                        active = false;
                    }
                    if (dp[s] != 0) {
                        active = true;
                    }
                    dp[s] = static_cast<std::uint8_t>(active);
                }
                continue;
            }

            if (pat[p] == '?') {
                ++p;
                bool any = false;
                for (std::size_t s = n; s > 0; --s) {
                    const bool ok = (dp[s - 1] != 0) && str[s - 1] != '/';
                    dp[s] = static_cast<std::uint8_t>(ok);
                    any = any || ok;
                }
                dp[0] = 0;
                if (!any) return false;
                continue;
            }

            if (pat[p] == '[') {
                const std::size_t closePos = findClosingBracket(pat, p);
                if (closePos != std::string_view::npos) {
                    const std::size_t contentStart = p + 1;
                    p = closePos + 1;
                    bool any = false;
                    for (std::size_t s = n; s > 0; --s) {
                        const bool ok = (dp[s - 1] != 0) &&
                            matchBracketClass(str[s - 1], pat, contentStart, closePos);
                        dp[s] = static_cast<std::uint8_t>(ok);
                        any = any || ok;
                    }
                    dp[0] = 0;
                    if (!any) return false;
                    continue;
                }
            }

            char literal = pat[p++];
            if (literal == '\\') {
                if (p >= pat.size()) return false;
                literal = pat[p++];
            }

            bool any = false;
            for (std::size_t s = n; s > 0; --s) {
                const bool ok = (dp[s - 1] != 0) && str[s - 1] == literal;
                dp[s] = static_cast<std::uint8_t>(ok);
                any = any || ok;
            }
            dp[0] = 0;
            if (!any) return false;
        }

        return dp[n] != 0;
    }

    constexpr std::size_t kMaxBraceDepth = 16;
    constexpr std::size_t kMaxBraceExpansions = 1024;

    void expandBracesImpl(
        std::string_view pattern,
        std::size_t recursionDepth,
        std::vector<std::string>& out,
        std::size_t maxResults)
    {
        if (out.size() >= maxResults) {
            return;
        }
        if (recursionDepth >= kMaxBraceDepth) {
            out.emplace_back(pattern);
            return;
        }

        std::size_t openBrace = std::string_view::npos;
        std::size_t closeBrace = std::string_view::npos;
        int depth = 0;
        bool hasComma = false;

        for (std::size_t i = 0; i < pattern.size(); ++i) {
            if (pattern[i] == '\\' && i + 1 < pattern.size()) {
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
            out.emplace_back(pattern);
            return;
        }

        const auto prefix = pattern.substr(0, openBrace);
        const auto body   = pattern.substr(openBrace + 1, closeBrace - openBrace - 1);
        const auto suffix = pattern.substr(closeBrace + 1);

        std::size_t partStart = 0;
        depth = 0;

        for (std::size_t i = 0; i <= body.size(); ++i) {
            if (i + 1 < body.size() && body[i] == '\\') {
                ++i;
                continue;
            }
            if (i < body.size()) {
                if (body[i] == '{') ++depth;
                else if (body[i] == '}' && depth > 0) --depth;
            }
            if (i == body.size() || (body[i] == ',' && depth == 0)) {
                if (out.size() >= maxResults) {
                    return;
                }
                std::string combined;
                combined.reserve(prefix.size() + (i - partStart) + suffix.size());
                combined.append(prefix);
                combined.append(body.substr(partStart, i - partStart));
                combined.append(suffix);

                expandBracesImpl(combined, recursionDepth + 1, out, maxResults);
                partStart = i + 1;
            }
        }
    }

    export [[nodiscard]] std::vector<std::string> expandBraces(std::string_view pattern) {
        std::vector<std::string> results;
        expandBracesImpl(pattern, 0, results, kMaxBraceExpansions);
        return results;
    }

    export class PathFilter {
    public:
        explicit PathFilter(const RuntimeConfig& config)
            : m_ignoreGitIgnore(config.ignoreGitIgnore)
        {
#ifdef _WIN32
            constexpr bool kCliBackslashIsSep = true;
#else
            constexpr bool kCliBackslashIsSep = false;
#endif
            for (const auto& pat : config.onlyPatterns) {
                compileRuleInto(pat, m_onlyRules, kCliBackslashIsSep, true);
            }
            for (const auto& pat : config.ignorePatterns) {
                compileRuleInto(pat, m_ignoreRules, kCliBackslashIsSep, false);
            }
        }

        void pushDirectory(const fs::path& dir) {
            if (m_ignoreGitIgnore) {
                return;
            }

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

            loadGitIgnore(dir, std::move(relBase));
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

            for (const auto& part : relativePath) {
                const std::string s = part.generic_string();
                if (s.starts_with('.') && s != "." && s != ".." && s != ".gitignore") {
                    if (!explicitlyAllowsHidden(s)) {
                        return true;
                    }
                }
            }

            if (!checkOnlyRules(pathStr, isDirectory)) return true;
            if (evaluateRules(pathStr, isDirectory, m_ignoreRules, false).value_or(false)) return true;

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

                if (auto res = evaluateRules(scopedPath, isDirectory, scope.rules, false)) {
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

        bool m_ignoreGitIgnore{false};
        fs::path m_rootDir;
        std::vector<GlobRule> m_onlyRules;
        std::vector<GlobRule> m_ignoreRules;
        std::vector<ScopedRules> m_rulesStack;

        [[nodiscard]] static std::string normalizeSlashes(
            std::string_view raw,
            bool treatBackslashAsSeparator)
        {
            std::string out;
            out.reserve(raw.size());
            for (std::size_t i = 0; i < raw.size(); ++i) {
                if (raw[i] == '\\') {
                    if (treatBackslashAsSeparator) {
                        out.push_back('/');
                        continue;
                    }
                    if (i + 1 < raw.size()) {
                        out.push_back('\\');
                        out.push_back(raw[++i]);
                        continue;
                    }
                    out.push_back('\\');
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

        static void compileRuleInto(
            std::string_view rawLine,
            std::vector<GlobRule>& outRules,
            bool treatBackslashAsSeparator,
            bool anchorDirectoryOnly = false)
        {
            const auto start = rawLine.find_first_not_of(" \t\r\n");
            if (start == std::string_view::npos || rawLine[start] == '#') return;
            const auto end = rawLine.find_last_not_of(" \t\r\n");
            if (end == std::string_view::npos || end < start) return;
            std::string_view trimmed = rawLine.substr(start, end - start + 1);
            if (trimmed.empty()) return;

            bool isNegation = false;
            if (trimmed.starts_with('!')) {
                isNegation = true;
                trimmed.remove_prefix(1);
            } else if (trimmed.starts_with("\\!") || trimmed.starts_with("\\#")) {
                trimmed.remove_prefix(1);
            }

            const std::string normalized = normalizeSlashes(trimmed, treatBackslashAsSeparator);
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
                    if (anchorDirectoryOnly && !isNegation) {
                        rule.isAnchored = true;
                    }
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
                    compileRuleInto(line, currentRules, false);
                }
            }
            m_rulesStack.push_back({std::move(relBase), std::move(currentRules)});
        }

        [[nodiscard]] static bool matchSingleRule(
            std::string_view relPath,
            bool isDirectory,
            const GlobRule& rule,
            bool forWhitelist)
        {
            if (rule.pattern.empty()) return false;

            const bool matchDescendants = !rule.isNegation && (!forWhitelist || rule.isDirectoryOnly);

            if (rule.isAnchored) {
                if ((!rule.isDirectoryOnly || isDirectory) && globMatch(relPath, rule.pattern)) {
                    return true;
                }
                if (matchDescendants) {
                    for (std::size_t pos = relPath.find('/'); pos != std::string_view::npos; pos = relPath.find('/', pos + 1)) {
                        if (globMatch(relPath.substr(0, pos), rule.pattern)) {
                            return true;
                        }
                    }
                }
                return false;
            }

            if (!matchDescendants) {
                const std::size_t lastSlash = relPath.rfind('/');
                const auto baseName = (lastSlash == std::string_view::npos)
                    ? relPath
                    : relPath.substr(lastSlash + 1);
                return (!rule.isDirectoryOnly || isDirectory) && globMatch(baseName, rule.pattern);
            }

            std::size_t start = 0;
            while (start < relPath.size()) {
                const std::size_t slash = relPath.find('/', start);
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
            const std::vector<GlobRule>& rules,
            bool forWhitelist)
        {
            std::optional<bool> matched;
            for (const auto& rule : rules) {
                if (matchSingleRule(relPath, isDirectory, rule, forWhitelist)) {
                    matched = !rule.isNegation;
                }
            }
            return matched;
        }

        [[nodiscard]] bool explicitlyAllowsHidden(std::string_view hiddenSegment) const {
            for (const auto& rule : m_onlyRules) {
                if (rule.isNegation) continue;
                for (const auto& seg : rule.segments) {
                    if (seg.starts_with('.') && globMatch(hiddenSegment, seg)) {
                        return true;
                    }
                }
            }
            return false;
        }

        [[nodiscard]] bool canTraverseDirectory(std::string_view dirPath) const {
            for (const auto& rule : m_onlyRules) {
                if (rule.isNegation) continue;
                if (!rule.isAnchored) return true;

                std::size_t segIdx = 0;
                std::size_t start = 0;
                bool prefixMatches = true;
                bool consumedAllDir = false;

                while (start < dirPath.size() && segIdx < rule.segments.size()) {
                    const auto& patSeg = rule.segments[segIdx];
                    if (patSeg.contains("**")) {
                        return true;
                    }

                    const std::size_t slash = dirPath.find('/', start);
                    const auto dirSeg = (slash == std::string_view::npos)
                        ? dirPath.substr(start)
                        : dirPath.substr(start, slash - start);

                    if (!globMatch(dirSeg, patSeg)) {
                        prefixMatches = false;
                        break;
                    }

                    ++segIdx;
                    if (slash == std::string_view::npos) {
                        consumedAllDir = true;
                        break;
                    }
                    start = slash + 1;
                }

                if (!prefixMatches) continue;
                if (consumedAllDir && (rule.isDirectoryOnly || segIdx < rule.segments.size())) {
                    return true;
                }
                if (!consumedAllDir && rule.isDirectoryOnly && segIdx == rule.segments.size()) {
                    return true;
                }
            }
            return false;
        }

        [[nodiscard]] bool checkOnlyRules(std::string_view pathStr, bool isDirectory) const {
            if (m_onlyRules.empty()) return true;

            const auto eval = evaluateRules(pathStr, isDirectory, m_onlyRules, true);
            if (eval.has_value()) {
                return *eval;
            }
            if (isDirectory) {
                return canTraverseDirectory(pathStr);
            }
            return false;
        }
    };
}