using System.Text;
using System.Text.Json.Nodes;

if (args.Length != 2 || args[0] != "-p") throw new ArgumentException("-p is required");
var lsp = await LSPClient.FromEnvironmentAsync();
if (lsp is not null) Console.Error.WriteLine("LSP client connected");
var system = "Use the LSP tool to find where a symbol is defined. Lines and characters are 1-based, as in an editor.";
var tools = lsp is null ? new JsonArray() : JsonNode.Parse("[{\"type\": \"function\", \"function\": {\"name\": \"Read\", \"description\": \"Read a file\", \"parameters\": {\"type\": \"object\", \"properties\": {\"file_path\": {\"type\": \"string\"}}, \"required\": [\"file_path\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"Write\", \"description\": \"Write a file\", \"parameters\": {\"type\": \"object\", \"properties\": {\"file_path\": {\"type\": \"string\"}, \"content\": {\"type\": \"string\"}}, \"required\": [\"file_path\", \"content\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"Bash\", \"description\": \"Run a shell command\", \"parameters\": {\"type\": \"object\", \"properties\": {\"command\": {\"type\": \"string\"}}, \"required\": [\"command\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"LSP\", \"description\": \"Find where a symbol at a given file position is defined. Input line and character are one-based UTF-16; returned ranges are zero-based. Add 1 to each returned coordinate before reusing it as input.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"operation\": {\"type\": \"string\", \"enum\": [\"goToDefinition\"]}, \"filePath\": {\"type\": \"string\", \"description\": \"Absolute path, or a path relative to the agent's current working directory.\"}, \"line\": {\"type\": \"integer\", \"minimum\": 1, \"description\": \"1-based line number of the symbol.\"}, \"character\": {\"type\": \"integer\", \"minimum\": 1, \"description\": \"1-based character offset in UTF-16 code units (same as character count for ASCII).\"}}, \"required\": [\"operation\", \"filePath\", \"line\", \"character\"]}}}]")!.AsArray();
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
