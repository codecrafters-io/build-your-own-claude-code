mod lsp_client;

use async_openai::{Client, config::OpenAIConfig};
use clap::Parser;
use serde_json::{Value, json};
use std::{env, fs, process::Command};

#[derive(Parser)]
struct Args {
    #[arg(short = 'p', long)]
    prompt: String,
}

#[tokio::main]
async fn main() -> Result<(), Box<dyn std::error::Error>> {
    let args = Args::parse();
    let lsp = lsp_client::LspClient::from_environment()?;
    if lsp.is_some() {
        eprintln!("LSP client connected");
    }
    let client = Client::with_config(
        OpenAIConfig::new()
            .with_api_base(
                env::var("OPENROUTER_BASE_URL")
                    .unwrap_or_else(|_| "https://openrouter.ai/api/v1".into()),
            )
            .with_api_key(env::var("OPENROUTER_API_KEY")?),
    );
    let mut tools = vec![
        json!({"type":"function","function":{"name":"Read","description":"Read a file","parameters":{"type":"object","properties":{"file_path":{"type":"string"}},"required":["file_path"]}}}),
        json!({"type":"function","function":{"name":"Write","description":"Write a file","parameters":{"type":"object","properties":{"file_path":{"type":"string"},"content":{"type":"string"}},"required":["file_path","content"]}}}),
        json!({"type":"function","function":{"name":"Bash","description":"Run a shell command","parameters":{"type":"object","properties":{"command":{"type":"string"}},"required":["command"]}}}),
    ];
    if lsp.is_some() {
        tools.push(serde_json::from_str(include_str!("../lsp_tool.json"))?);
    }
    let mut messages = vec![
        json!({"role":"system","content":"Use the LSP tool to find where a symbol is defined. Lines and characters are 1-based, as in an editor."}),
        json!({"role":"user","content":args.prompt}),
    ];
    loop {
        let response: Value = client
            .chat()
            .create_byot(json!({
                "model":"anthropic/claude-haiku-4.5", "messages":messages, "tools":tools
            }))
            .await?;
        let message = response["choices"][0]["message"].clone();
        let calls = message["tool_calls"]
            .as_array()
            .cloned()
            .unwrap_or_default();
        messages.push(message.clone());
        if calls.is_empty() {
            println!("{}", message["content"].as_str().unwrap_or(""));
            return Ok(());
        }
        for call in calls {
            let arguments: Value = serde_json::from_str(
                call["function"]["arguments"]
                    .as_str()
                    .ok_or("Missing tool arguments")?,
            )?;
            let result = match call["function"]["name"]
                .as_str()
                .ok_or("Missing tool name")?
            {
                "LSP" => "LSP is not implemented yet".to_owned(),
                "Read" => {
                    fs::read_to_string(arguments["file_path"].as_str().ok_or("Missing file_path")?)?
                }
                "Write" => {
                    fs::write(
                        arguments["file_path"].as_str().ok_or("Missing file_path")?,
                        arguments["content"].as_str().ok_or("Missing content")?,
                    )?;
                    "OK".to_owned()
                }
                "Bash" => {
                    let output = Command::new("sh")
                        .arg("-c")
                        .arg(arguments["command"].as_str().ok_or("Missing command")?)
                        .output()?;
                    json!({"stdout":String::from_utf8_lossy(&output.stdout),"stderr":String::from_utf8_lossy(&output.stderr),"exit_code":output.status.code()}).to_string()
                }
                name => return Err(format!("Unknown tool: {name}").into()),
            };
            messages.push(json!({"role":"tool","tool_call_id":call["id"],"content":result}));
        }
    }
}
