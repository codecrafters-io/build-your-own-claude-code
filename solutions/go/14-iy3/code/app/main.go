package main

import (
	"context"
	"encoding/json"
	"flag"
	"fmt"
	"log"
	"os"
	"os/exec"

	"github.com/openai/openai-go/v3"
	"github.com/openai/openai-go/v3/option"
)

func main() {
	var prompt string
	flag.StringVar(&prompt, "p", "", "Prompt to send to LLM")
	flag.Parse()
	if prompt == "" {
		log.Fatal("-p is required")
	}
	lsp, err := LSPClientFromEnvironment()
	if err != nil {
		log.Fatal(err)
	}
	if lsp != nil {
		fmt.Fprintln(os.Stderr, "LSP client connected")
	}
	system := "Use the LSP tool to find where a symbol is defined. Lines and characters are 1-based, as in an editor."
	tools := []any{}
	if lsp != nil {
		if err := json.Unmarshal([]byte("[{\"type\": \"function\", \"function\": {\"name\": \"Read\", \"description\": \"Read a file\", \"parameters\": {\"type\": \"object\", \"properties\": {\"file_path\": {\"type\": \"string\"}}, \"required\": [\"file_path\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"Write\", \"description\": \"Write a file\", \"parameters\": {\"type\": \"object\", \"properties\": {\"file_path\": {\"type\": \"string\"}, \"content\": {\"type\": \"string\"}}, \"required\": [\"file_path\", \"content\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"Bash\", \"description\": \"Run a shell command\", \"parameters\": {\"type\": \"object\", \"properties\": {\"command\": {\"type\": \"string\"}}, \"required\": [\"command\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"LSP\", \"description\": \"Find where a symbol at a given file position is defined. Input line and character are one-based UTF-16; returned ranges are zero-based. Add 1 to each returned coordinate before reusing it as input.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"operation\": {\"type\": \"string\", \"enum\": [\"goToDefinition\"]}, \"filePath\": {\"type\": \"string\", \"description\": \"Absolute path, or a path relative to the agent's current working directory.\"}, \"line\": {\"type\": \"integer\", \"minimum\": 1, \"description\": \"1-based line number of the symbol.\"}, \"character\": {\"type\": \"integer\", \"minimum\": 1, \"description\": \"1-based character offset in UTF-16 code units (same as character count for ASCII).\"}}, \"required\": [\"operation\", \"filePath\", \"line\", \"character\"]}}}]"), &tools); err != nil {
			log.Fatal(err)
		}
	}
	baseURL := os.Getenv("OPENROUTER_BASE_URL")
	if baseURL == "" {
		baseURL = "https://openrouter.ai/api/v1"
	}
	client := openai.NewClient(option.WithAPIKey(os.Getenv("OPENROUTER_API_KEY")), option.WithBaseURL(baseURL))
	messages := []map[string]any{{"role": "system", "content": system}, {"role": "user", "content": prompt}}
	for {
		var response struct {
			Choices []struct {
				Message struct {
					Content   *string `json:"content"`
					ToolCalls []struct {
						ID       string `json:"id"`
						Type     string `json:"type"`
						Function struct {
							Name      string `json:"name"`
							Arguments string `json:"arguments"`
						} `json:"function"`
					} `json:"tool_calls"`
				} `json:"message"`
			} `json:"choices"`
		}
		options := []option.RequestOption{option.WithJSONSet("messages", messages), option.WithResponseBodyInto(&response)}
		if len(tools) > 0 {
			options = append(options, option.WithJSONSet("tools", tools))
		}
		_, err := client.Chat.Completions.New(context.Background(), openai.ChatCompletionNewParams{Model: "anthropic/claude-haiku-4.5"}, options...)
		if err != nil {
			log.Fatal(err)
		}
		if len(response.Choices) == 0 {
			log.Fatal("No choices in response")
		}
		message := response.Choices[0].Message
		if len(message.ToolCalls) == 0 {
			if message.Content != nil {
				fmt.Println(*message.Content)
			}
			return
		}
		encoded, err := json.Marshal(message)
		if err != nil {
			log.Fatal(err)
		}
		var assistant map[string]any
		if err := json.Unmarshal(encoded, &assistant); err != nil {
			log.Fatal(err)
		}
		assistant["role"] = "assistant"
		messages = append(messages, assistant)
		for _, call := range message.ToolCalls {
			var args map[string]string
			// LSP positions are numbers; only the other tools need string arguments.
			if call.Function.Name != "LSP" {
				if err := json.Unmarshal([]byte(call.Function.Arguments), &args); err != nil {
					log.Fatal(err)
				}
			}
			var result string
			switch call.Function.Name {
			case "LSP":
				result = "LSP is not implemented yet"
			case "Read":
				data, err := os.ReadFile(args["file_path"])
				if err != nil {
					log.Fatal(err)
				}
				result = string(data)
			case "Write":
				if err := os.WriteFile(args["file_path"], []byte(args["content"]), 0644); err != nil {
					log.Fatal(err)
				}
				result = "OK"
			case "Bash":
				data, err := exec.Command("sh", "-c", args["command"]).CombinedOutput()
				result = string(data)
				if err != nil {
					result += "\n" + err.Error()
				}
			default:
				log.Fatalf("Unknown tool: %s", call.Function.Name)
			}
			messages = append(messages, map[string]any{"role": "tool", "tool_call_id": call.ID, "content": result})
		}
	}
}
