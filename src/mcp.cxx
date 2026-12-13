module;
#include <nlohmann/json.hpp>

export module codeclipper:mcp;

import std;
import :config;
import :engine;

namespace codeclipper {

    using json = nlohmann::json;

    export class McpServer {
    public:
        explicit McpServer(std::optional<fs::path> allowedRoot = std::nullopt)
            : m_allowedRoot(std::move(allowedRoot))
        {}

        void run(std::istream& in, std::ostream& out) {
            std::string line;
            while (std::getline(in, line)) {
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                if (line.find_first_not_of(" \t") == std::string::npos) {
                    continue;
                }
                try {
                    auto msg = json::parse(line);
                    handleMessage(msg, out);
                } catch (const json::parse_error& e) {
                    std::println(std::cerr, "[MCP Error] Parse failed: {}", e.what());
                    sendError(out, nullptr, -32700, "Parse error");
                } catch (const std::exception& e) {
                    std::println(std::cerr, "[MCP Error] Parse failed: {}", e.what());
                    sendError(out, nullptr, -32600, "Invalid Request");
                }
            }
        }

    private:
        struct InvalidParamsError : std::runtime_error {
            using std::runtime_error::runtime_error;
        };

        std::optional<fs::path> m_allowedRoot;

        [[nodiscard]] static bool isWithinRoot(const fs::path& target, const fs::path& root) {
            auto rootIt = root.begin();
            auto targetIt = target.begin();
            for (; rootIt != root.end(); ++rootIt, ++targetIt) {
                if (targetIt == target.end() || *targetIt != *rootIt) {
                    return false;
                }
            }
            return true;
        }

        void handleMessage(const json& msg, std::ostream& out) {
            if (!msg.is_object()) {
                sendError(out, nullptr, -32600, "Invalid Request");
                return;
            }
            if (!msg.contains("jsonrpc") || !msg["jsonrpc"].is_string() || msg["jsonrpc"] != "2.0") {
                sendError(out, msg.contains("id") ? msg["id"] : json(nullptr), -32600, "Invalid Request");
                return;
            }
            if (!msg.contains("method") || !msg["method"].is_string()) {
                if (msg.contains("id")) {
                    sendError(out, msg["id"], -32600, "Invalid Request");
                }
                return;
            }

            const std::string method = msg["method"].get<std::string>();

            if (!msg.contains("id")) return;

            auto id = msg["id"];

            try {
                json result;
                if (method == "initialize") {
                    result = {
                        {"protocolVersion", "2024-11-05"},
                        {"capabilities", {{"tools", json::object()}}},
                        {"serverInfo", {{"name", "codeclipper-mcp"}, {"version", std::string(kVersion)}}}
                    };
                } else if (method == "ping") {
                    result = json::object();
                } else if (method == "tools/list") {
                    result = {
                        {"tools", {{
                            {"name", "clip_context"},
                            {"description", "Gathers code context from a local directory respecting .gitignore."},
                            {"inputSchema", {
                                {"type", "object"},
                                {"properties", {
                                    {"path", {
                                        {"type", "string"},
                                        {"description", "Root path to scan"}
                                    }},
                                    {"only_patterns", {
                                        {"type", "array"},
                                        {"items", {{"type", "string"}}}
                                    }},
                                    {"ignore_patterns", {
                                        {"type", "array"},
                                        {"items", {{"type", "string"}}}
                                    }},
                                    {"verbose", {
                                        {"type", "boolean"}
                                    }}
                                }}
                            }}
                        }}}
                    };
                } else if (method == "tools/call") {
                    if (!msg.contains("params") || !msg["params"].is_object()) {
                        throw InvalidParamsError("Expected object 'params'");
                    }
                    result = handleToolCall(msg["params"]);
                } else {
                    sendError(out, id, -32601, "Method not found");
                    return;
                }
                sendResponse(out, id, result);
            } catch (const InvalidParamsError& e) {
                sendError(out, id, -32602, e.what());
            } catch (const std::exception& e) {
                sendError(out, id, -32000, e.what());
            }
        }

        json handleToolCall(const json& params) {
            if (!params.contains("name") || !params["name"].is_string()) {
                throw InvalidParamsError("Missing or invalid tool 'name'");
            }
            const std::string name = params["name"].get<std::string>();
            if (name != "clip_context") {
                throw InvalidParamsError("Unknown tool: " + name);
            }

            json args = json::object();
            if (params.contains("arguments") && !params["arguments"].is_null()) {
                if (!params["arguments"].is_object()) {
                    throw InvalidParamsError("Expected object 'arguments'");
                }
                args = params["arguments"];
            }

            RuntimeConfig config;

            if (args.contains("path") && !args["path"].is_null()) {
                if (!args["path"].is_string()) {
                    throw InvalidParamsError("'path' must be a string");
                }
                config.rootPath = args["path"].get<std::string>();
            } else if (m_allowedRoot) {
                config.rootPath = *m_allowedRoot;
            } else {
                std::error_code cwdEc;
                const auto cwd = fs::current_path(cwdEc);
                config.rootPath = cwdEc ? fs::path(".") : cwd;
            }

            if (args.contains("only_patterns") && !args["only_patterns"].is_null()) {
                if (!args["only_patterns"].is_array()) {
                    throw InvalidParamsError("'only_patterns' must be an array of strings");
                }
                for (const auto& p : args["only_patterns"]) {
                    if (!p.is_string()) {
                        throw InvalidParamsError("'only_patterns' elements must be strings");
                    }
                    config.onlyPatterns.push_back(p.get<std::string>());
                }
            }

            if (args.contains("ignore_patterns") && !args["ignore_patterns"].is_null()) {
                if (!args["ignore_patterns"].is_array()) {
                    throw InvalidParamsError("'ignore_patterns' must be an array of strings");
                }
                for (const auto& p : args["ignore_patterns"]) {
                    if (!p.is_string()) {
                        throw InvalidParamsError("'ignore_patterns' elements must be strings");
                    }
                    config.ignorePatterns.push_back(p.get<std::string>());
                }
            }

            if (args.contains("verbose") && !args["verbose"].is_null()) {
                if (!args["verbose"].is_boolean()) {
                    throw InvalidParamsError("'verbose' must be a boolean");
                }
                config.verbose = args["verbose"].get<bool>();
            }

            config.useClipboard = false;
            config.listOnly = false;

            std::error_code ec;
            const auto canonicalTarget = fs::canonical(config.rootPath, ec);
            if (ec) {
                return {
                    {"content", {{
                        {"type", "text"},
                        {"text", "Error: Path does not exist: " + config.rootPath.generic_string()}
                    }}},
                    {"isError", true}
                };
            }

            if (m_allowedRoot) {
                std::error_code rootEc;
                const auto canonicalRoot = fs::canonical(*m_allowedRoot, rootEc);
                if (rootEc || !isWithinRoot(canonicalTarget, canonicalRoot)) {
                    return {
                        {"content", {{
                            {"type", "text"},
                            {"text", "Error: Access denied: path is outside the allowed root directory"}
                        }}},
                        {"isError", true}
                    };
                }
            }

            config.rootPath = canonicalTarget;

            std::ostringstream ss;
            std::ostringstream errStream;
            ContextEngine engine(config, ss, errStream);
            auto res = engine.run();

            if (!res) {
                std::string errText = std::format("Error: {}", toString(res.error()));
                if (const auto details = errStream.str(); !details.empty()) {
                    errText += "\n" + details;
                }
                return {
                    {"content", {{
                        {"type", "text"},
                        {"text", std::move(errText)}
                    }}},
                    {"isError", true}
                };
            }

            return {
                {"content", {{
                    {"type", "text"},
                    {"text", ss.str()}
                }}},
                {"isError", false}
            };
        }

        void sendResponse(std::ostream& out, const json& id, const json& result) {
            json resp = {
                {"jsonrpc", "2.0"},
                {"id", id},
                {"result", result}
            };
            out << resp.dump() << '\n';
            out.flush();
        }

        void sendError(std::ostream& out, const json& id, int code, const std::string& message) {
            json resp = {
                {"jsonrpc", "2.0"},
                {"id", id},
                {"error", {
                    {"code", code},
                    {"message", message}
                }}
            };
            out << resp.dump() << '\n';
            out.flush();
        }
    };

} // namespace codeclipper