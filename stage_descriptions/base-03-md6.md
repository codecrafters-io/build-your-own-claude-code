In this stage, you'll add support for detecting tool calls and executing the `Read` tool call.

### Tool Calls

When the LLM decides to use a tool, the response message will contain a `tool_calls` array. 

Here's what the response looks like:

```js
{
  "choices": [
    {
      "index": 0,
      "message": {
        "role": "assistant",
        "content": null,
        "tool_calls": [
          {
            "id": "call_abc123",
            "type": "function",
            "function": {
              "name": "Read",
              "arguments": "{\"file_path\": \"/path/to/file.txt\"}"
            }
          }
        ]
      },
      "finish_reason": "tool_calls"
    }
  ]
}
```

The key fields you need to handle are:

- `choices`: The list of generated responses. For this challenge, there will always be exactly **one choice**.
- `tool_calls`: The array of tool calls to make
    - `id`: A unique identifier for the tool call
    - `type`: The type of tool call (always `"function"` for tools)
    - `function`: Contains the function details:
        - `name`: The name of the function to call (e.g., `"Read"`)
        - `arguments`: A JSON string containing the function parameters
   
For this stage, you'll execute a single `Read` tool call.

### Executing the `Read` Tool

When you detect a `tool_calls` array in the response:

1. **Extract the tool call**: Get the message from the first choice, then extract the first tool call from the `tool_calls` array.
2. **Parse the function name**: Read the function name to determine which tool to execute.
3. **Parse the arguments**: Parse the function arguments as a JSON string to get the parameters.
4. **Execute the tool**: Your program must perform the action requested. For the `Read` tool, use your language's file system library to read the file at the requested `file_path`.
5. **Output the result**: Print the tool execution result. For the `Read` tool, print the raw file contents directly to stdout (just the contents, with no labels or formatting).

In previous stages, you printed the message content directly to stdout. Now that the model's response can include tool calls, you should **only print the message content if there's no `tool_calls` array** in the response.

### Tests

The tester will create a file (e.g., `apple.py`) with a generated marker in its contents and execute your program like this:

```bash
$ ./your_program.sh -p "What is the content of /tmp/workspace-apple-123/apple.py? Print exact file contents without backticks."
<file contents>
```

For this case, the tester uses the API's tool-choice controls to request your advertised Read tool and disable parallel tool calls. The live LLM still generates the tool-call arguments; the tester does not supply a scripted response. Your program must print the complete file, including its marker.

The tester will also run a text-only prompt with tool use disabled:

```bash
$ ./your_program.sh -p "Reply with text-workspace-apple-123. Do not use any tools."
text-workspace-apple-123
```

The tester will verify that:
- When the LLM requests a `Read` tool call, the output matches the exact file contents
- When the LLM does not request a tool call, stdout matches the LLM's actual text response
- Both prompts reach the live LLM
- Your program exits with code `0`

### Notes

- In later stages, you'll send the tool results back to the model (instead of printing them) as part of the "agent loop" that drives Claude Code.
- For this stage, you only need to print the result of the first tool call. We'll get to handling multiple tool calls in later stages.
- Treat both a missing `tool_calls` array and an empty array as a text-only response.
- You don't need to add `tool_choice` to your code; the tester applies these controls when forwarding the requests to the LLM.
- The first file-read request selects Read. Existing agent loops can continue with normal tool selection after that result.
- For a complete reference of the response structure, see the [OpenRouter API Specification](https://openrouter.ai/docs/api/api-reference/chat/create-a-chat-completion).
