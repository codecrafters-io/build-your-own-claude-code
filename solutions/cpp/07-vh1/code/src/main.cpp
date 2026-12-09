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

static std::string trim(std::string value) {
    auto start = value.find_first_not_of(" \t\r\n\"'");
    return start == std::string::npos ? "" : value.substr(start, value.find_last_not_of(" \t\r\n\"'") - start + 1);
}

static std::string skill_catalog() {
    std::string catalog = "You have access to the following skills:\n";
    if (!std::filesystem::is_directory(".claude/skills")) return catalog;
    for (const auto& entry : std::filesystem::directory_iterator(".claude/skills")) {
        auto path = entry.path() / "SKILL.md";
        if (!std::filesystem::is_regular_file(path)) continue;
        std::istringstream file(read_file(path));
        std::string line, name = entry.path().filename(), description;
        if (!std::getline(file, line) || trim(line) != "---") continue;
        while (std::getline(file, line) && trim(line) != "---") {
            auto colon = line.find(':');
            if (colon == std::string::npos) continue;
            auto key = trim(line.substr(0, colon));
            if (key == "name") name = trim(line.substr(colon + 1));
            if (key == "description") description = trim(line.substr(colon + 1));
        }
        catalog += "\n- " + name + ": " + description;
    }
    return catalog;
}

int main(int argc, char** argv) {
    try {
        if (argc != 3 || std::string(argv[1]) != "-p") throw std::runtime_error("-p is required");
        std::string system = skill_catalog();
        auto tools = json::array();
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
