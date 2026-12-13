export module codeclipper:config;
import std;

namespace codeclipper {
    export namespace fs = std::filesystem;

    export inline constexpr std::string_view kVersion =
#ifdef CODECLIPPER_VERSION
            CODECLIPPER_VERSION;
#else
            "0.2.1";
#endif

    export enum class ErrorCode {
        Success = 0,
        PathNotFound,
        NotADirectory,
        AccessDenied,
        ClipboardFailure,
        Unknown
    };

    export [[nodiscard]] constexpr std::string_view toString(ErrorCode code) noexcept {
        switch (code) {
            case ErrorCode::Success: return "Success";
            case ErrorCode::PathNotFound: return "Path not found";
            case ErrorCode::NotADirectory: return "Path is not a directory";
            case ErrorCode::AccessDenied: return "Access denied";
            case ErrorCode::ClipboardFailure: return "Failed to copy to clipboard";
            case ErrorCode::Unknown: return "Unknown error";
        }
        return "Unknown error";
    }

    export template<typename T = void>
    using Result = std::expected<T, ErrorCode>;

    export struct RuntimeConfig {
        fs::path rootPath = ".";
        std::vector<std::string> onlyPatterns;
        std::vector<std::string> ignorePatterns;
        bool useClipboard = true;
        bool listOnly = false;
        bool verbose = false;
        bool ignoreGitIgnore = false;
        bool runMcpServer = false;
    };
}
