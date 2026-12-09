import OpenAI from "openai";
import fs from "node:fs";
import path from "node:path";

async function main() {
  const [, , flag, prompt] = process.argv;
  if (flag !== "-p" || !prompt) throw new Error("-p is required");
  const directory = ".claude/skills";
  let catalog = "You have access to the following skills:\n";
  if (fs.existsSync(directory)) {
    for (const name of fs.readdirSync(directory).sort()) {
      const file = path.join(directory, name, "SKILL.md");
      if (!fs.existsSync(file)) continue;
      const lines = fs.readFileSync(file, "utf8").split(/\r?\n/);
      if (lines.shift() !== "---") continue;
      const metadata: Record<string, string> = {};
      for (const line of lines) {
        if (line === "---") break;
        const separator = line.indexOf(":");
        if (separator !== -1)
          metadata[line.slice(0, separator).trim()] = line
            .slice(separator + 1)
            .trim()
            .replace(/^["']|["']$/g, "");
      }
      catalog += `\n- ${metadata.name ?? name}: ${metadata.description ?? ""}`;
    }
  }
  const client = new OpenAI({
    apiKey: process.env.OPENROUTER_API_KEY,
    baseURL: process.env.OPENROUTER_BASE_URL ?? "https://openrouter.ai/api/v1",
  });
  const response = await client.chat.completions.create({
    model: "anthropic/claude-haiku-4.5",
    messages: [
      { role: "system", content: catalog },
      { role: "user", content: prompt },
    ],
  });
  console.log(response.choices[0].message.content);
}

main();
