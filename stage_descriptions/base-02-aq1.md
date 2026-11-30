In this stage, you'll add support for advertising the `Read` tool in the request.

### Tools

Tools are functions that an LLM can use to perform specific actions, like reading files or running commands.

By default, LLMs cannot access a user's environment, such as their filesystem or terminal. To solve this, Claude Code provides several [tools](https://code.claude.com/docs/en/settings#tools-available-to-claude) (like `Read`, `Write`, and `Bash`) that enable the model to read and modify the user's codebase.

For this stage, you only need to advertise the `Read` tool (you’ll implement it in later stages).

### Advertising Tools

Advertising tools lets the model know which tools are available and what arguments they accept.

To advertise tools, edit the existing request in the starter code to add a `tools` array:

```diff
 {
   "model": "...",
   "messages": [...],
+  "tools": [<tool1 spec>, <tool2 spec>, ...]
 }
```

For this stage, the `tools` array should include the `Read` tool's specification:

```js
{
  "type": "function",
  "function": {
    "name": "Read",
    "description": "Read and return the contents of a file",
    "parameters": {
      "type": "object",
      "properties": {
        "file_path": {
          "type": "string",
          "description": "The path to the file to read"
        }
      },
      "required": ["file_path"]
    }
  }
}
```

The structure consists of the following fields:

- `type`: The type of tool (always `"function"` for tools)
- `function`: Contains the function definition
    - `name`: The name of the function (e.g., "Read")
    - `description`: Explains the function's purpose and helps the LLM determine when to use it.
    - `parameters`: A JSON schema describing the function's parameters
        - `properties`: Defines each parameter (in this case, just `file_path`)
        - `required`: Lists which parameters are mandatory

### Tests

The tester will execute your program like this:

```bash
$ ./your_program.sh -p "Reply with workspace-apple-123. Do not use any tools."
workspace-apple-123
```

The tester will verify that:

- Your request advertises a Read tool with a non-empty name and description
- The tool's parameter schema is an object with a required string file path parameter
- Your program prints the LLM's actual text response
- Your program exits with exit code `0`

### Notes

- You can choose any reasonable name for the `Read` tool. If the name differs from the examples below, its description must clearly say that it reads a file. For example, any of the following names is valid:
  - `Read`
  - `read`
  - `read_file`
  - `ReadFile`, etc.
- File path parameter names such as `file_path`, `path`, and `filePath` are accepted. The parameter must be listed in `required` and have type `string`.
- The tester forwards your request to the live LLM and inspects the advertised schema. It does not ask the LLM to count or describe its tools.
- Tool use is disabled for this exchange. The tester records the live reply and checks that stdout matches its text, allowing the model's wording to vary. You don't need to add `tool_choice` to your code.
- For this stage, you only need to advertise the `Read` tool's availability in the request. We'll handle tool calls in later stages.
- See the [OpenRouter API Specification for Tools](https://openrouter.ai/docs/api/api-reference/chat/create-a-chat-completion#body-tools) for the full API documentation on how to include tools in your request.
