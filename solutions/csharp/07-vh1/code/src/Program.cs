using System.Text;
using System.Text.Json.Nodes;

if (args.Length != 2 || args[0] != "-p") throw new ArgumentException("-p is required");
var system = SkillCatalog();
var tools = new JsonArray();
var messages = new JsonArray {
    new JsonObject { ["role"] = "system", ["content"] = system },
    new JsonObject { ["role"] = "user", ["content"] = args[1] }
};
var baseURL = Environment.GetEnvironmentVariable("OPENROUTER_BASE_URL") ?? "https://openrouter.ai/api/v1";
using var client = new HttpClient();
client.DefaultRequestHeaders.Add("Authorization", "Bearer " + Environment.GetEnvironmentVariable("OPENROUTER_API_KEY"));
while (true) {
    var body = new JsonObject { ["model"] = "anthropic/claude-haiku-4.5", ["messages"] = messages.DeepClone() };
    if (tools.Count > 0) body["tools"] = tools.DeepClone();
    using var content = new StringContent(body.ToJsonString(), Encoding.UTF8, "application/json");
    using var response = await client.PostAsync(baseURL + "/chat/completions", content);
    var text = await response.Content.ReadAsStringAsync();
    response.EnsureSuccessStatusCode();
    var message = JsonNode.Parse(text)!["choices"]![0]!["message"]!;
    if (message["tool_calls"] is not JsonArray calls || calls.Count == 0) {
        Console.WriteLine(message["content"]?.GetValue<string>() ?? "");
        return;
    }
    messages.Add(message.DeepClone());
    foreach (var call in calls) {
        var function = call!["function"]!;
        var arguments = JsonNode.Parse(function["arguments"]!.GetValue<string>())!;
        string result;
        switch (function["name"]!.GetValue<string>()) {
            case "LSP": result = "LSP is not implemented yet"; break;
            case "Read": result = await File.ReadAllTextAsync(arguments["file_path"]!.GetValue<string>()); break;
            case "Write":
                await File.WriteAllTextAsync(arguments["file_path"]!.GetValue<string>(), arguments["content"]!.GetValue<string>());
                result = "OK"; break;
            case "Bash":
                var start = new System.Diagnostics.ProcessStartInfo("sh") { RedirectStandardOutput = true, UseShellExecute = false };
                start.ArgumentList.Add("-c"); start.ArgumentList.Add(arguments["command"]!.GetValue<string>());
                using (var process = System.Diagnostics.Process.Start(start)!) {
                    result = await process.StandardOutput.ReadToEndAsync();
                    await process.WaitForExitAsync();
                }
                break;
            default: throw new ArgumentException("Unknown tool: " + function["name"]);
        }
        messages.Add(new JsonObject { ["role"] = "tool", ["tool_call_id"] = call["id"]!.GetValue<string>(), ["content"] = result });
    }
}

static string SkillCatalog() {
    var catalog = new StringBuilder("You have access to the following skills:\n");
    if (!Directory.Exists(".claude/skills")) return catalog.ToString();
    foreach (var entry in Directory.GetDirectories(".claude/skills").Order()) {
        var path = Path.Combine(entry, "SKILL.md");
        if (!File.Exists(path)) continue;
        var lines = File.ReadAllLines(path);
        if (lines.Length == 0 || lines[0] != "---") continue;
        var metadata = new Dictionary<string, string> { ["name"] = Path.GetFileName(entry) };
        foreach (var line in lines.Skip(1)) {
            if (line == "---") break;
            var colon = line.IndexOf(':');
            if (colon >= 0) metadata[line[..colon].Trim()] = line[(colon + 1)..].Trim().Trim('"', '\'');
        }
        catalog.Append($"\n- {metadata["name"]}: {metadata.GetValueOrDefault("description", "")}");
    }
    return catalog.ToString();
}
