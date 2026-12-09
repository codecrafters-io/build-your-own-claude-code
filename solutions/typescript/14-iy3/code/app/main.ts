import OpenAI from "openai";
import type {
  ChatCompletionMessageParam,
  ChatCompletionTool,
} from "openai/resources/chat/completions";
import fs from "node:fs";
import { execSync } from "node:child_process";
import { LSPClient } from "./lsp_client.ts";

async function main() {
  const [, , flag, prompt] = process.argv;
  if (flag !== "-p" || !prompt) throw new Error("-p is required");
  const lsp = await LSPClient.fromEnvironment();
  if (lsp !== null) console.error("LSP client connected");
  const client = new OpenAI({
    apiKey: process.env.OPENROUTER_API_KEY,
    baseURL: process.env.OPENROUTER_BASE_URL ?? "https://openrouter.ai/api/v1",
  });
  const tools: ChatCompletionTool[] = [
    {
      type: "function",
      function: {
        name: "Read",
        description: "Read a file",
        parameters: {
          type: "object",
          properties: { file_path: { type: "string" } },
          required: ["file_path"],
        },
      },
    },
    {
      type: "function",
      function: {
        name: "Write",
        description: "Write a file",
        parameters: {
          type: "object",
          properties: {
            file_path: { type: "string" },
            content: { type: "string" },
          },
          required: ["file_path", "content"],
        },
      },
    },
    {
      type: "function",
      function: {
        name: "Bash",
        description: "Run a shell command",
        parameters: {
          type: "object",
          properties: { command: { type: "string" } },
          required: ["command"],
        },
      },
    },
  ];
  if (lsp !== null)
    tools.push(
      JSON.parse(
        fs.readFileSync(new URL("../lsp_tool.json", import.meta.url), "utf8"),
      ),
    );
  const messages: ChatCompletionMessageParam[] = [
    {
      role: "system",
      content:
        "Use the LSP tool to find where a symbol is defined. Lines and characters are 1-based, as in an editor.",
    },
    { role: "user", content: prompt },
  ];
  while (true) {
    const response = await client.chat.completions.create({
      model: "anthropic/claude-haiku-4.5",
      messages,
      tools,
    });
    const message = response.choices[0].message;
    messages.push(message);
    if (!message.tool_calls?.length) {
      console.log(message.content ?? "");
      return;
    }
    for (const call of message.tool_calls) {
      if (call.type !== "function")
        throw new Error("Unexpected tool call type");
      const args = JSON.parse(call.function.arguments);
      let result: string;
      switch (call.function.name) {
        case "LSP":
          result = "LSP is not implemented yet";
          break;
        case "Read":
          result = fs.readFileSync(args.file_path, "utf8");
          break;
        case "Write":
          fs.writeFileSync(args.file_path, args.content);
          result = "OK";
          break;
        case "Bash":
          result = execSync(args.command, { encoding: "utf8" });
          break;
        default:
          throw new Error(`Unknown tool: ${call.function.name}`);
      }
      messages.push({ role: "tool", tool_call_id: call.id, content: result });
    }
  }
}

main();
