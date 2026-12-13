import std;
import codeclipper;
import codeclipper.cli;

int main(int argc, char** argv) {
    codeclipper::platform::setupConsole();

    codeclipper::CliParser parser(argc, argv);
    if (parser.shouldExit()) {
        return parser.exitCode();
    }

    const auto& config = parser.config();

    if (config.runMcpServer) {
        codeclipper::McpServer server(config.rootPath);
        server.run(std::cin, std::cout);
        return 0;
    }

    codeclipper::ContextEngine engine(config, std::cout, std::cerr);
    if (auto res = engine.run(); !res) {
        std::println(std::cerr, "Error: {}", codeclipper::toString(res.error()));
        return 1;
    }

    return 0;
}