use async_openai::{Client, config::OpenAIConfig};
use clap::Parser;
use serde_json::{Value, json};
use std::{env, fs, path::Path};

#[derive(Parser)]
struct Args {
    #[arg(short = 'p', long)]
    prompt: String,
}

#[tokio::main]
async fn main() -> Result<(), Box<dyn std::error::Error>> {
    let args = Args::parse();
    let directory = Path::new(".claude/skills");
    let mut catalog = String::from("You have access to the following skills:\n");
    if directory.is_dir() {
        let mut entries = fs::read_dir(directory)?.collect::<Result<Vec<_>, _>>()?;
        entries.sort_by_key(|entry| entry.file_name());
        for entry in entries {
            let file = entry.path().join("SKILL.md");
            if !file.is_file() {
                continue;
            }
            let text = fs::read_to_string(file)?;
            let mut lines = text.lines();
            if lines.next() != Some("---") {
                continue;
            }
            let mut name = entry.file_name().to_string_lossy().into_owned();
            let mut description = String::new();
            for line in lines.take_while(|line| *line != "---") {
                if let Some((key, value)) = line.split_once(':') {
                    let value = value.trim().trim_matches(['\'', '"']);
                    match key.trim() {
                        "name" => name = value.to_owned(),
                        "description" => description = value.to_owned(),
                        _ => {}
                    }
                }
            }
            catalog.push_str(&format!("\n- {name}: {description}"));
        }
    }
    let client = Client::with_config(
        OpenAIConfig::new()
            .with_api_base(
                env::var("OPENROUTER_BASE_URL")
                    .unwrap_or_else(|_| "https://openrouter.ai/api/v1".into()),
            )
            .with_api_key(env::var("OPENROUTER_API_KEY")?),
    );
    let response: Value = client
        .chat()
        .create_byot(json!({
            "model":"anthropic/claude-haiku-4.5",
            "messages":[{"role":"system","content":catalog},{"role":"user","content":args.prompt}]
        }))
        .await?;
    println!(
        "{}",
        response["choices"][0]["message"]["content"]
            .as_str()
            .ok_or("Missing model response")?
    );
    Ok(())
}
