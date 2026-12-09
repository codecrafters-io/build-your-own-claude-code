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
        String system = skillCatalog();
        var tools = json.createArrayNode();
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

    static String skillCatalog() throws Exception {
        var catalog = new StringBuilder("You have access to the following skills:\n");
        Path directory = Path.of(".claude/skills");
        if (!Files.isDirectory(directory)) return catalog.toString();
        try (var entries = Files.list(directory)) {
            for (Path entry : entries.sorted().toList()) {
                Path file = entry.resolve("SKILL.md");
                if (!Files.isRegularFile(file)) continue;
                var lines = Files.readAllLines(file);
                if (lines.isEmpty() || !lines.get(0).equals("---")) continue;
                var metadata = new HashMap<String, String>();
                metadata.put("name", entry.getFileName().toString());
                for (String line : lines.subList(1, lines.size())) {
                    if (line.equals("---")) break;
                    int colon = line.indexOf(':');
                    if (colon >= 0) metadata.put(line.substring(0, colon).strip(), line.substring(colon + 1).strip().replaceAll("^[\"']|[\"']$", ""));
                }
                catalog.append("\n- ").append(metadata.get("name")).append(": ").append(metadata.getOrDefault("description", ""));
            }
        }
        return catalog.toString();
    }
}
