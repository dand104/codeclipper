export module codeclipper:engine;

import std;
import :config;
import :filter;
import :clipboard;

namespace codeclipper {

    export class ContextEngine {
    public:
        ContextEngine(RuntimeConfig config, std::ostream& out, std::ostream& err = std::cerr)
            : m_config(std::move(config)),
              m_out(out),
              m_err(err),
              m_filter(m_config)
        {}

        Result<> run() {
            m_clipboardBuffer.clear();

            std::error_code ec;
            const auto status = fs::status(m_config.rootPath, ec);
            if (ec) {
                if (ec == std::errc::permission_denied) {
                    return std::unexpected(ErrorCode::AccessDenied);
                }
                if (ec == std::errc::no_such_file_or_directory ||
                    ec == std::errc::not_a_directory) {
                    return std::unexpected(ErrorCode::PathNotFound);
                }
                return std::unexpected(ErrorCode::Unknown);
            }
            if (!fs::exists(status)) {
                return std::unexpected(ErrorCode::PathNotFound);
            }
            if (!fs::is_directory(status)) {
                return std::unexpected(ErrorCode::NotADirectory);
            }

            const auto absRoot = fs::canonical(m_config.rootPath, ec);
            if (ec) {
                if (ec == std::errc::permission_denied) {
                    return std::unexpected(ErrorCode::AccessDenied);
                }
                if (ec == std::errc::no_such_file_or_directory) {
                    return std::unexpected(ErrorCode::PathNotFound);
                }
                return std::unexpected(ErrorCode::Unknown);
            }

            if (m_config.verbose) {
                std::println(m_err, "[Info] Starting traversal at: {}", absRoot.generic_string());
            }

            auto traverse = [&](auto& self, const fs::path& currentDir) -> void {
                fs::path relDir;
                if (currentDir != absRoot) {
                    std::error_code relEc;
                    relDir = fs::relative(currentDir, absRoot, relEc);
                    if (relEc) {
                        if (m_config.verbose) {
                            std::println(m_err, "[FS Error] Failed to calculate relative path for: {}", currentDir.generic_string());
                        }
                        return;
                    }
                }

                if (!relDir.empty() && m_filter.isIgnored(relDir, true)) {
                    if (m_config.verbose) {
                        std::println(m_err, "[Skip Dir] {}", relDir.generic_string());
                    }
                    return;
                }

                m_filter.pushDirectory(currentDir);

                try {
                    for (const auto& entry : fs::directory_iterator(
                             currentDir,
                             fs::directory_options::skip_permission_denied))
                    {
                        const auto& entryAbs = entry.path();
                        const auto entryRel = relDir.empty()
                            ? entryAbs.filename()
                            : relDir / entryAbs.filename();

                        std::error_code symEc;
                        if (entry.is_symlink(symEc)) {
                            if (m_config.verbose) {
                                std::println(m_err, "[Skip Symlink] {}", entryRel.generic_string());
                            }
                            continue;
                        }
                        if (symEc) {
                            if (m_config.verbose) {
                                std::println(m_err, "[FS Warning] Failed to inspect {}: {}", entryRel.generic_string(), symEc.message());
                            }
                            continue;
                        }

                        std::error_code typeEc;
                        if (entry.is_directory(typeEc)) {
                            self(self, entryAbs);
                        } else if (!typeEc && entry.is_regular_file(typeEc)) {
                            processFile(entryRel, entryAbs);
                        } else if (typeEc && m_config.verbose) {
                            std::println(m_err, "[FS Warning] Failed to stat {}: {}", entryRel.generic_string(), typeEc.message());
                        }
                    }
                } catch (const fs::filesystem_error& e) {
                    if (m_config.verbose) {
                        std::println(m_err, "[FS Warning] Error traversing {}: {}", currentDir.generic_string(), e.what());
                    }
                }

                m_filter.popDirectory();
            };

            traverse(traverse, absRoot);
            m_out.flush();

            if (m_config.useClipboard && !m_config.listOnly) {
                if (!m_clipboardBuffer.empty()) {
                    auto clipRes = clipboard::copy(m_clipboardBuffer);
                    if (clipRes) {
                        if (m_config.verbose) {
                            std::println(m_err, "[Info] Copied to clipboard.");
                        }
                    } else {
                        std::println(m_err, "[Error] Failed to copy to clipboard.");
                        return clipRes;
                    }
                } else {
                    if (m_config.verbose) {
                        std::println(m_err, "[Info] Nothing to copy.");
                    }
                }
            }

            return {};
        }

    private:
        enum class ReadError {
            OpenFailed,
            TooLarge,
            Binary,
            ReadFailed
        };

        static constexpr std::streamoff kMaxFileSize = 50 * 1024 * 1024;
        static constexpr std::size_t kBinaryProbeSize = 4096;

        RuntimeConfig m_config;
        std::ostream& m_out;
        std::ostream& m_err;
        PathFilter m_filter;
        std::string m_clipboardBuffer;

        void processFile(const fs::path& relPath, const fs::path& absPath) {
            if (m_filter.isIgnored(relPath, false)) {
                if (m_config.verbose) {
                    std::println(m_err, "[Ignore] {}", relPath.generic_string());
                }
                return;
            }

            if (m_config.listOnly) {
                std::println(m_out, "{}", relPath.generic_string());
                return;
            }

            if (auto content = readFile(absPath)) {
                const std::string pathStr = relPath.generic_string();
                const std::string fence = makeCodeFence(*content);
                const std::string block = std::format("{}path={}\n{}\n{}\n", fence, pathStr, *content, fence);

                m_out << block;

                if (m_config.useClipboard) {
                    m_clipboardBuffer += block;
                }
            } else {
                if (m_config.verbose) {
                    const char* reason = [&]() {
                        switch (content.error()) {
                            case ReadError::Binary:     return "Binary";
                            case ReadError::TooLarge:   return "Too Large";
                            case ReadError::OpenFailed: return "Open Failed";
                            case ReadError::ReadFailed: return "Read Failed";
                        }
                        return "Unreadable";
                    }();
                    std::println(m_err, "[Skip {}] {}", reason, relPath.generic_string());
                }
            }
        }

        [[nodiscard]] static std::string makeCodeFence(std::string_view content) {
            std::size_t maxRun = 0;
            std::size_t currentRun = 0;
            for (char c : content) {
                if (c == '`') {
                    ++currentRun;
                    if (currentRun > maxRun) {
                        maxRun = currentRun;
                    }
                } else {
                    currentRun = 0;
                }
            }
            return std::string(std::max<std::size_t>(3, maxRun + 1), '`');
        }

        [[nodiscard]] static bool isBinary(std::string_view content) noexcept {
            const std::size_t checkLen = std::min(content.size(), kBinaryProbeSize);
            return content.substr(0, checkLen).find('\0') != std::string_view::npos;
        }

        [[nodiscard]] static std::expected<std::string, ReadError> readFile(const fs::path& path) {
            std::ifstream file(path, std::ios::in | std::ios::binary | std::ios::ate);
            if (!file) {
                return std::unexpected(ReadError::OpenFailed);
            }

            const auto size = static_cast<std::streamoff>(file.tellg());
            if (size < 0) {
                return std::unexpected(ReadError::ReadFailed);
            }
            if (size == 0) {
                return std::string{};
            }
            if (size > kMaxFileSize) {
                return std::unexpected(ReadError::TooLarge);
            }

            std::array<char, kBinaryProbeSize> probe{};
            const auto probeLen = static_cast<std::size_t>(
                std::min<std::streamoff>(size, static_cast<std::streamoff>(kBinaryProbeSize)));

            file.seekg(0, std::ios::beg);
            if (!file.read(probe.data(), static_cast<std::streamsize>(probeLen))) {
                return std::unexpected(ReadError::ReadFailed);
            }
            if (isBinary(std::string_view(probe.data(), probeLen))) {
                return std::unexpected(ReadError::Binary);
            }

            std::string buffer;
            buffer.reserve(static_cast<std::size_t>(size));
            buffer.append(probe.data(), probeLen);

            const auto remaining = size - static_cast<std::streamoff>(probeLen);
            if (remaining > 0) {
                buffer.resize(static_cast<std::size_t>(size));
                if (!file.read(buffer.data() + probeLen, static_cast<std::streamsize>(remaining))) {
                    return std::unexpected(ReadError::ReadFailed);
                }
            }

            return buffer;
        }
    };

} // namespace codeclipper