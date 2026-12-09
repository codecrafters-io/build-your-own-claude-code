import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.fasterxml.jackson.databind.node.ArrayNode;
import com.fasterxml.jackson.databind.node.ObjectNode;
import java.net.URI;
import java.net.http.*;
import java.nio.file.*;
import java.util.*;

public class Main {
    static final ObjectMapper json = new ObjectMapper();

    public static void main(String[] args) throws Exception {
        if (args.length != 2 || !args[0].equals("-p")) throw new IllegalArgumentException("-p is required");
        var lsp = LSPClient.fromEnvironment();
        if (lsp != null) System.err.println("LSP client connected");
        String system = "Use the LSP tool to find where a symbol is defined. Lines and characters are 1-based, as in an editor.";
        var tools = lsp == null ? json.createArrayNode() : (ArrayNode) json.readTree("[{\"type\": \"function\", \"function\": {\"name\": \"Read\", \"description\": \"Read a file\", \"parameters\": {\"type\": \"object\", \"properties\": {\"file_path\": {\"type\": \"string\"}}, \"required\": [\"file_path\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"Write\", \"description\": \"Write a file\", \"parameters\": {\"type\": \"object\", \"properties\": {\"file_path\": {\"type\": \"string\"}, \"content\": {\"type\": \"string\"}}, \"required\": [\"file_path\", \"content\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"Bash\", \"description\": \"Run a shell command\", \"parameters\": {\"type\": \"object\", \"properties\": {\"command\": {\"type\": \"string\"}}, \"required\": [\"command\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"LSP\", \"description\": \"Find where a symbol at a given file position is defined. Input line and character are one-based UTF-16; returned ranges are zero-based. Add 1 to each returned coordinate before reusing it as input.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"operation\": {\"type\": \"string\", \"enum\": [\"goToDefinition\"]}, \"filePath\": {\"type\": \"string\", \"description\": \"Absolute path, or a path relative to the agent's current working directory.\"}, \"line\": {\"type\": \"integer\", \"minimum\": 1, \"description\": \"1-based line number of the symbol.\"}, \"character\": {\"type\": \"integer\", \"minimum\": 1, \"description\": \"1-based character offset in UTF-16 code units (same as character count for ASCII).\"}}, \"required\": [\"operation\", \"filePath\", \"line\", \"character\"]}}}]");
        var messages = json.createArrayNode();
        messages.addObject().put("role", "system").put("content", system);
        messages.addObject().put("role", "user").put("content", args[1]);
        String baseURL = Objects.requireNonNullElse(System.getenv("OPENROUTER_BASE_URL"), "https://openrouter.ai/api/v1");
        var client = HttpClient.newHttpClient();
        while (true) {
            var body = json.createObjectNode().put("model", "anthropic/claude-haiku-4.5");
            body.set("messages", messages);
            if (!tools.isEmpty()) body.set("tools", tools);
            var request = HttpRequest.newBuilder(URI.create(baseURL + "/chat/completions"))
                .header("Content-Type", "application/json")
                .header("Authorization", "Bearer " + System.getenv("OPENROUTER_API_KEY"))
                .POST(HttpRequest.BodyPublishers.ofString(body.toString())).build();
            var response = client.send(request, HttpResponse.BodyHandlers.ofString());
            if (response.statusCode() != 200) throw new IllegalStateException(response.body());
            JsonNode message = json.readTree(response.body()).path("choices").get(0).path("message");
            if (message.path("tool_calls").isEmpty()) {
                System.out.println(message.path("content").asText(""));
                return;
            }
            messages.add(message);
            for (var call : message.path("tool_calls")) {
                var function = call.path("function");
                var arguments = json.readTree(function.path("arguments").asText());
                String result = switch (function.path("name").asText()) {
                    case "LSP" -> "LSP is not implemented yet";
                    case "Read" -> Files.readString(Path.of(arguments.path("file_path").asText()));
                    case "Write" -> {
                        Files.writeString(Path.of(arguments.path("file_path").asText()), arguments.path("content").asText());
                        yield "OK";
                    }
                    case "Bash" -> {
                        var process = new ProcessBuilder("sh", "-c", arguments.path("command").asText()).redirectErrorStream(true).start();
                        String output = new String(process.getInputStream().readAllBytes(), java.nio.charset.StandardCharsets.UTF_8);
                        process.waitFor();
                        yield output;
                    }
                    default -> throw new IllegalArgumentException("Unknown tool: " + function.path("name"));
                };
                messages.addObject().put("role", "tool").put("tool_call_id", call.path("id").asText()).put("content", result);
            }
        }
    }

}
