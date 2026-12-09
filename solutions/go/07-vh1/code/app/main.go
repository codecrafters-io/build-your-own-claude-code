package main

import (
	"context"
	"encoding/json"
	"flag"
	"fmt"
	"log"
	"os"
	"os/exec"
	"path/filepath"
	"strings"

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
	system := skillCatalog()
	tools := []any{}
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

func skillCatalog() string {
	catalog := "You have access to the following skills:\n"
	entries, err := os.ReadDir(".claude/skills")
	if os.IsNotExist(err) {
		return catalog
	}
	if err != nil {
		log.Fatal(err)
	}
	for _, entry := range entries {
		if !entry.IsDir() {
			continue
		}
		data, err := os.ReadFile(filepath.Join(".claude/skills", entry.Name(), "SKILL.md"))
		if os.IsNotExist(err) {
			continue
		}
		if err != nil {
			log.Fatal(err)
		}
		lines := strings.Split(strings.ReplaceAll(string(data), "\r\n", "\n"), "\n")
		if len(lines) == 0 || lines[0] != "---" {
			continue
		}
		metadata := map[string]string{"name": entry.Name()}
		for _, line := range lines[1:] {
			if line == "---" {
				break
			}
			key, value, ok := strings.Cut(line, ":")
			if ok {
				metadata[strings.TrimSpace(key)] = strings.Trim(strings.TrimSpace(value), "\"'")
			}
		}
		catalog += "\n- " + metadata["name"] + ": " + metadata["description"]
	}
	return catalog
}
