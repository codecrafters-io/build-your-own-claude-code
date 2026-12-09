import argparse
import os
from pathlib import Path

from openai import OpenAI


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("-p", required=True)
    args = parser.parse_args()
    catalog = "You have access to the following skills:\n"
    for file in sorted(Path(".claude/skills").glob("*/SKILL.md")):
        lines = iter(file.read_text().splitlines())
        if next(lines, None) != "---":
            continue
        metadata = {}
        for line in lines:
            if line == "---":
                break
            key, separator, value = line.partition(":")
            if separator:
                metadata[key.strip()] = value.strip().strip("\"'")
        catalog += f"\n- {metadata.get('name', file.parent.name)}: {metadata.get('description', '')}"
    client = OpenAI(
        api_key=os.environ["OPENROUTER_API_KEY"],
        base_url=os.getenv("OPENROUTER_BASE_URL", "https://openrouter.ai/api/v1"),
    )
    response = client.chat.completions.create(
        model="anthropic/claude-haiku-4.5",
        messages=[{"role": "system", "content": catalog}, {"role": "user", "content": args.p}],
    )
    print(response.choices[0].message.content)


if __name__ == "__main__":
    main()
