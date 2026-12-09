const std = @import("std");
const LSPClient = @import("lsp_client.zig").LSPClient;

fn value(allocator: std.mem.Allocator, data: anytype) !std.json.Value {
    const encoded = try std.json.Stringify.valueAlloc(allocator, data, .{});
    return (try std.json.parseFromSlice(std.json.Value, allocator, encoded, .{ .allocate = .alloc_always })).value;
}

fn skillCatalog(allocator: std.mem.Allocator, io: std.Io) ![]const u8 {
    var output: std.Io.Writer.Allocating = .init(allocator);
    try output.writer.writeAll("You have access to the following skills:\n");
    var directory = std.Io.Dir.cwd().openDir(io, ".claude/skills", .{ .iterate = true }) catch |err| switch (err) {
        error.FileNotFound => return output.written(),
        else => return err,
    };
    defer directory.close(io);
    var entries = directory.iterate();
    while (try entries.next(io)) |entry| {
        if (entry.kind != .directory) continue;
        const path = try std.fmt.allocPrint(allocator, "{s}/SKILL.md", .{entry.name});
        const content = directory.readFileAlloc(io, path, allocator, .limited(1024 * 1024)) catch |err| switch (err) {
            error.FileNotFound => continue,
            else => return err,
        };
        var lines = std.mem.splitScalar(u8, content, '\n');
        if (!std.mem.eql(u8, std.mem.trim(u8, lines.next() orelse continue, "\r"), "---")) continue;
        var name: []const u8 = entry.name;
        var description: []const u8 = "";
        while (lines.next()) |line| {
            if (std.mem.eql(u8, std.mem.trim(u8, line, "\r"), "---")) break;
            const colon = std.mem.indexOfScalar(u8, line, ':') orelse continue;
            const key = std.mem.trim(u8, line[0..colon], " \t");
            const text = std.mem.trim(u8, line[colon + 1 ..], " \t\r\"'");
            if (std.mem.eql(u8, key, "name")) name = text;
            if (std.mem.eql(u8, key, "description")) description = text;
        }
        try output.writer.print("\n- {s}: {s}", .{ name, description });
    }
    return output.written();
}

pub fn main(init: std.process.Init) !void {
    const allocator = init.arena.allocator();
    const io = init.io;
    const args = try init.minimal.args.toSlice(allocator);
    if (args.len != 3 or !std.mem.eql(u8, args[1], "-p")) return error.InvalidArguments;
    const system = try skillCatalog(allocator, io);
    const tools = (try std.json.parseFromSlice(std.json.Value, allocator, "[]", .{})).value;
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
