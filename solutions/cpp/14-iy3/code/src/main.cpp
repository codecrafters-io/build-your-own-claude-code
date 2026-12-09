#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <cstdio>
#include <cpr/cpr.h>
#include <nlohmann/json.hpp>
#include "lsp_client.hpp"

using json = nlohmann::json;

static std::string read_file(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file) throw std::runtime_error("Cannot open " + path.string());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}


int main(int argc, char** argv) {
    try {
        if (argc != 3 || std::string(argv[1]) != "-p") throw std::runtime_error("-p is required");
        auto lsp = LSPClient::from_environment();
        if (lsp) std::cerr << "LSP client connected\n";
        std::string system = "Use the LSP tool to find where a symbol is defined. Lines and characters are 1-based, as in an editor.";
        auto tools = lsp ? json::parse("[{\"type\": \"function\", \"function\": {\"name\": \"Read\", \"description\": \"Read a file\", \"parameters\": {\"type\": \"object\", \"properties\": {\"file_path\": {\"type\": \"string\"}}, \"required\": [\"file_path\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"Write\", \"description\": \"Write a file\", \"parameters\": {\"type\": \"object\", \"properties\": {\"file_path\": {\"type\": \"string\"}, \"content\": {\"type\": \"string\"}}, \"required\": [\"file_path\", \"content\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"Bash\", \"description\": \"Run a shell command\", \"parameters\": {\"type\": \"object\", \"properties\": {\"command\": {\"type\": \"string\"}}, \"required\": [\"command\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"LSP\", \"description\": \"Find where a symbol at a given file position is defined. Input line and character are one-based UTF-16; returned ranges are zero-based. Add 1 to each returned coordinate before reusing it as input.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"operation\": {\"type\": \"string\", \"enum\": [\"goToDefinition\"]}, \"filePath\": {\"type\": \"string\", \"description\": \"Absolute path, or a path relative to the agent's current working directory.\"}, \"line\": {\"type\": \"integer\", \"minimum\": 1, \"description\": \"1-based line number of the symbol.\"}, \"character\": {\"type\": \"integer\", \"minimum\": 1, \"description\": \"1-based character offset in UTF-16 code units (same as character count for ASCII).\"}}, \"required\": [\"operation\", \"filePath\", \"line\", \"character\"]}}}]") : json::array();
        const char* key = std::getenv("OPENROUTER_API_KEY");
        if (!key) throw std::runtime_error("OPENROUTER_API_KEY is required");
        const char* configured_url = std::getenv("OPENROUTER_BASE_URL");
        std::string url = configured_url ? configured_url : "https://openrouter.ai/api/v1";
        auto messages = json::array({{{"role", "system"}, {"content", system}}, {{"role", "user"}, {"content", argv[2]}}});
        while (true) {
            json request = {{"model", "anthropic/claude-haiku-4.5"}, {"messages", messages}};
            if (!tools.empty()) request["tools"] = tools;
            auto response = cpr::Post(cpr::Url{url + "/chat/completions"},
                cpr::Header{{"Content-Type", "application/json"}, {"Authorization", std::string("Bearer ") + key}},
                cpr::Body{request.dump()});
            if (response.status_code != 200) throw std::runtime_error(response.text);
            auto message = json::parse(response.text).at("choices").at(0).at("message");
            if (!message.contains("tool_calls") || message["tool_calls"].empty()) {
                if (message.contains("content") && message["content"].is_string()) std::cout << message["content"].get<std::string>();
                std::cout << '\n';
                return 0;
            }
            messages.push_back(message);
            for (const auto& call : message["tool_calls"]) {
                auto function = call.at("function");
                auto args = json::parse(function.at("arguments").get<std::string>());
                auto name = function.at("name").get<std::string>();
                std::string result;
                if (name == "LSP") result = "LSP is not implemented yet";
                else if (name == "Read") result = read_file(args.at("file_path").get<std::string>());
                else if (name == "Write") {
                    std::ofstream file(args.at("file_path").get<std::string>());
                    if (!file) throw std::runtime_error("Cannot write file");
                    file << args.at("content").get<std::string>();
                    result = "OK";
                } else if (name == "Bash") {
                    FILE* process = popen(args.at("command").get<std::string>().c_str(), "r");
                    if (!process) throw std::runtime_error("Cannot run command");
                    char buffer[4096];
                    while (auto count = fread(buffer, 1, sizeof(buffer), process)) result.append(buffer, count);
                    pclose(process);
                } else throw std::runtime_error("Unknown tool: " + name);
                messages.push_back({{"role", "tool"}, {"tool_call_id", call.at("id")}, {"content", result}});
            }
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
