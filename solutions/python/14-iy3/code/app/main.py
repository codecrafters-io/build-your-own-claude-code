import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

from openai import OpenAI
from app.lsp_client import LSPClient


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("-p", required=True)
    args = parser.parse_args()
    lsp = LSPClient.from_environment()
    if lsp is not None:
        print("LSP client connected", file=sys.stderr)
    client = OpenAI(
        api_key=os.environ["OPENROUTER_API_KEY"],
        base_url=os.getenv("OPENROUTER_BASE_URL", "https://openrouter.ai/api/v1"),
    )
    tools = [
        {"type": "function", "function": {"name": "Read", "description": "Read a file", "parameters": {"type": "object", "properties": {"file_path": {"type": "string"}}, "required": ["file_path"]}}},
        {"type": "function", "function": {"name": "Write", "description": "Write a file", "parameters": {"type": "object", "properties": {"file_path": {"type": "string"}, "content": {"type": "string"}}, "required": ["file_path", "content"]}}},
        {"type": "function", "function": {"name": "Bash", "description": "Run a shell command", "parameters": {"type": "object", "properties": {"command": {"type": "string"}}, "required": ["command"]}}},
    ]
    if lsp is not None:
        tools.append(json.loads((Path(__file__).resolve().parents[1] / "lsp_tool.json").read_text()))
    messages = [
        {"role": "system", "content": "Use the LSP tool to find where a symbol is defined. Lines and characters are 1-based, as in an editor."},
        {"role": "user", "content": args.p},
    ]
    while True:
        response = client.chat.completions.create(model="anthropic/claude-haiku-4.5", messages=messages, tools=tools)
        message = response.choices[0].message
        messages.append(message.model_dump(exclude_none=True))
        if not message.tool_calls:
            print(message.content or "")
            return
        for call in message.tool_calls:
            arguments = json.loads(call.function.arguments)
            if call.function.name == "LSP":
                result = "LSP is not implemented yet"
            elif call.function.name == "Read":
                result = Path(arguments["file_path"]).read_text()
            elif call.function.name == "Write":
                Path(arguments["file_path"]).write_text(arguments["content"])
                result = "OK"
            elif call.function.name == "Bash":
                output = subprocess.run(arguments["command"], shell=True, capture_output=True, text=True)
                result = json.dumps({"stdout": output.stdout, "stderr": output.stderr, "exit_code": output.returncode})
            else:
                raise ValueError(f"Unknown tool: {call.function.name}")
            messages.append({"role": "tool", "tool_call_id": call.id, "content": result})


if __name__ == "__main__":
    main()
