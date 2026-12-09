const std = @import("std");
const LSPClient = @import("lsp_client.zig").LSPClient;

fn value(allocator: std.mem.Allocator, data: anytype) !std.json.Value {
    const encoded = try std.json.Stringify.valueAlloc(allocator, data, .{});
    return (try std.json.parseFromSlice(std.json.Value, allocator, encoded, .{ .allocate = .alloc_always })).value;
}

pub fn main(init: std.process.Init) !void {
    const allocator = init.arena.allocator();
    const io = init.io;
    const args = try init.minimal.args.toSlice(allocator);
    if (args.len != 3 or !std.mem.eql(u8, args[1], "-p")) return error.InvalidArguments;
    var lsp = try LSPClient.fromEnvironment(allocator, io, init.environ_map);
    defer if (lsp) |*transport| transport.deinit();
    if (lsp != null) std.debug.print("LSP client connected\n", .{});
    const system = "Use the LSP tool to find where a symbol is defined. Lines and characters are 1-based, as in an editor.";
    const tools_json = if (lsp != null) "[{\"type\": \"function\", \"function\": {\"name\": \"Read\", \"description\": \"Read a file\", \"parameters\": {\"type\": \"object\", \"properties\": {\"file_path\": {\"type\": \"string\"}}, \"required\": [\"file_path\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"Write\", \"description\": \"Write a file\", \"parameters\": {\"type\": \"object\", \"properties\": {\"file_path\": {\"type\": \"string\"}, \"content\": {\"type\": \"string\"}}, \"required\": [\"file_path\", \"content\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"Bash\", \"description\": \"Run a shell command\", \"parameters\": {\"type\": \"object\", \"properties\": {\"command\": {\"type\": \"string\"}}, \"required\": [\"command\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"LSP\", \"description\": \"Find where a symbol at a given file position is defined. Input line and character are one-based UTF-16; returned ranges are zero-based. Add 1 to each returned coordinate before reusing it as input.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"operation\": {\"type\": \"string\", \"enum\": [\"goToDefinition\"]}, \"filePath\": {\"type\": \"string\", \"description\": \"Absolute path, or a path relative to the agent's current working directory.\"}, \"line\": {\"type\": \"integer\", \"minimum\": 1, \"description\": \"1-based line number of the symbol.\"}, \"character\": {\"type\": \"integer\", \"minimum\": 1, \"description\": \"1-based character offset in UTF-16 code units (same as character count for ASCII).\"}}, \"required\": [\"operation\", \"filePath\", \"line\", \"character\"]}}}]" else "[]";
    const tools = (try std.json.parseFromSlice(std.json.Value, allocator, tools_json, .{})).value;
    const api_key = init.environ_map.get("OPENROUTER_API_KEY") orelse return error.MissingAPIKey;
    const base_url = init.environ_map.get("OPENROUTER_BASE_URL") orelse "https://openrouter.ai/api/v1";
    const url = try std.fmt.allocPrint(allocator, "{s}/chat/completions", .{base_url});
    const authorization = try std.fmt.allocPrint(allocator, "Bearer {s}", .{api_key});
    var messages = std.array_list.Managed(std.json.Value).init(allocator);
    try messages.append(try value(allocator, .{ .role = "system", .content = system }));
    try messages.append(try value(allocator, .{ .role = "user", .content = args[2] }));
    var client: std.http.Client = .{ .allocator = allocator, .io = io };
    defer client.deinit();
    while (true) {
        var request = try value(allocator, .{ .model = "anthropic/claude-haiku-4.5", .messages = messages.items });
        if (tools.array.items.len > 0) try request.object.put(allocator, "tools", tools);
        const body = try std.json.Stringify.valueAlloc(allocator, request, .{});
        var output: std.Io.Writer.Allocating = .init(allocator);
        const response = try client.fetch(.{
            .location = .{ .url = url }, .method = .POST, .payload = body,
            .extra_headers = &.{ .{ .name = "content-type", .value = "application/json" }, .{ .name = "authorization", .value = authorization } },
            .response_writer = &output.writer,
        });
        if (response.status != .ok) return error.ModelRequestFailed;
        const parsed = try std.json.parseFromSlice(std.json.Value, allocator, output.written(), .{ .allocate = .alloc_always });
        const choices = parsed.value.object.get("choices") orelse return error.MissingChoices;
        if (choices.array.items.len == 0) return error.MissingChoices;
        const message = choices.array.items[0].object.get("message") orelse return error.MissingMessage;
        const calls = message.object.get("tool_calls");
        if (calls == null or calls.? == .null or calls.?.array.items.len == 0) {
            const content = message.object.get("content") orelse .null;
            if (content == .string) try std.Io.File.stdout().writeStreamingAll(io, content.string);
            try std.Io.File.stdout().writeStreamingAll(io, "\n");
            return;
        }
        try messages.append(message);
        for (calls.?.array.items) |call| {
            const function = call.object.get("function").?;
            const name = function.object.get("name").?.string;
            const arguments = try std.json.parseFromSlice(std.json.Value, allocator, function.object.get("arguments").?.string, .{});
            var result: []const u8 = undefined;
            if (std.mem.eql(u8, name, "LSP")) {
                result = "LSP is not implemented yet";
            } else if (std.mem.eql(u8, name, "Read")) {
                result = try std.Io.Dir.cwd().readFileAlloc(io, arguments.value.object.get("file_path").?.string, allocator, .limited(16 * 1024 * 1024));
            } else if (std.mem.eql(u8, name, "Write")) {
                try std.Io.Dir.cwd().writeFile(io, .{ .sub_path = arguments.value.object.get("file_path").?.string, .data = arguments.value.object.get("content").?.string });
                result = "OK";
            } else if (std.mem.eql(u8, name, "Bash")) {
                const run = try std.process.run(allocator, io, .{ .argv = &.{ "sh", "-c", arguments.value.object.get("command").?.string } });
                result = try std.mem.concat(allocator, u8, &.{ run.stdout, run.stderr });
            } else return error.UnknownTool;
            try messages.append(try value(allocator, .{ .role = "tool", .tool_call_id = call.object.get("id").?.string, .content = result }));
        }
    }
}
