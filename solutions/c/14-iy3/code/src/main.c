#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lsp_client.h"

static void fail(const char *message) {
    fprintf(stderr, "%s\n", message);
    exit(1);
}

static const char *string_field(cJSON *object, const char *key) {
    const char *value = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, key));
    if (!value) fail("Missing JSON string");
    return value;
}

static char *read_stream(FILE *file) {
    struct lsp_buffer buffer = {NULL, 0};
    char chunk[4096];
    size_t count;
    while ((count = fread(chunk, 1, sizeof(chunk), file))) {
        if (lsp_append(chunk, 1, count, &buffer) != count) fail("Out of memory");
    }
    if (ferror(file)) fail("Cannot read file");
    return buffer.data ? buffer.data : strdup("");
}

static char *read_file(const char *path) {
    FILE *file = fopen(path, "r");
    if (!file) fail("Cannot open file");
    char *result = read_stream(file);
    fclose(file);
    return result;
}

static cJSON *message(const char *role, const char *content) {
    cJSON *value = cJSON_CreateObject();
    cJSON_AddStringToObject(value, "role", role);
    cJSON_AddStringToObject(value, "content", content);
    return value;
}


int main(int argc, char **argv) {
    if (argc != 3 || strcmp(argv[1], "-p")) fail("-p is required");
    curl_global_init(CURL_GLOBAL_DEFAULT);
    LSPClient lsp;
    int lsp_status = lsp_from_environment(&lsp);
    if (lsp_status < 0) return 1;
    if (lsp_status == 1) fprintf(stderr, "LSP client connected\n");
    char *system = strdup("Use the LSP tool to find where a symbol is defined. Lines and characters are 1-based, as in an editor.");
    cJSON *tools = lsp_status == 1 ? cJSON_Parse("[{\"type\": \"function\", \"function\": {\"name\": \"Read\", \"description\": \"Read a file\", \"parameters\": {\"type\": \"object\", \"properties\": {\"file_path\": {\"type\": \"string\"}}, \"required\": [\"file_path\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"Write\", \"description\": \"Write a file\", \"parameters\": {\"type\": \"object\", \"properties\": {\"file_path\": {\"type\": \"string\"}, \"content\": {\"type\": \"string\"}}, \"required\": [\"file_path\", \"content\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"Bash\", \"description\": \"Run a shell command\", \"parameters\": {\"type\": \"object\", \"properties\": {\"command\": {\"type\": \"string\"}}, \"required\": [\"command\"]}}}, {\"type\": \"function\", \"function\": {\"name\": \"LSP\", \"description\": \"Find where a symbol at a given file position is defined. Input line and character are one-based UTF-16; returned ranges are zero-based. Add 1 to each returned coordinate before reusing it as input.\", \"parameters\": {\"type\": \"object\", \"properties\": {\"operation\": {\"type\": \"string\", \"enum\": [\"goToDefinition\"]}, \"filePath\": {\"type\": \"string\", \"description\": \"Absolute path, or a path relative to the agent's current working directory.\"}, \"line\": {\"type\": \"integer\", \"minimum\": 1, \"description\": \"1-based line number of the symbol.\"}, \"character\": {\"type\": \"integer\", \"minimum\": 1, \"description\": \"1-based character offset in UTF-16 code units (same as character count for ASCII).\"}}, \"required\": [\"operation\", \"filePath\", \"line\", \"character\"]}}}]") : cJSON_CreateArray();
    const char *base = getenv("OPENROUTER_BASE_URL"), *key = getenv("OPENROUTER_API_KEY");
    if (!base) base = "https://openrouter.ai/api/v1";
    if (!key) fail("OPENROUTER_API_KEY is required");
    char *url = malloc(strlen(base) + 32), *auth = malloc(strlen(key) + 32);
    sprintf(url, "%s/chat/completions", base);
    sprintf(auth, "Authorization: Bearer %s", key);
    struct curl_slist *headers = curl_slist_append(NULL, "Content-Type: application/json");
    headers = curl_slist_append(headers, auth);
    cJSON *messages = cJSON_CreateArray();
    cJSON_AddItemToArray(messages, message("system", system));
    cJSON_AddItemToArray(messages, message("user", argv[2]));
    free(system);
    while (1) {
        cJSON *body = cJSON_CreateObject();
        cJSON_AddStringToObject(body, "model", "anthropic/claude-haiku-4.5");
        cJSON_AddItemReferenceToObject(body, "messages", messages);
        if (cJSON_GetArraySize(tools)) cJSON_AddItemReferenceToObject(body, "tools", tools);
        char *encoded = cJSON_PrintUnformatted(body);
        CURL *curl = curl_easy_init();
        struct lsp_buffer response = {NULL, 0};
        curl_easy_setopt(curl, CURLOPT_URL, url);
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, encoded);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, lsp_append);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
        CURLcode status = curl_easy_perform(curl);
        long http_status = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_status);
        curl_easy_cleanup(curl); free(encoded); cJSON_Delete(body);
        if (status != CURLE_OK || http_status != 200) fail(response.data ? response.data : "Model request failed");
        cJSON *json = cJSON_Parse(response.data);
        free(response.data);
        cJSON *choice = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(json, "choices"), 0);
        cJSON *assistant = cJSON_GetObjectItemCaseSensitive(choice, "message");
        if (!cJSON_IsObject(assistant)) fail("No assistant message");
        cJSON *calls = cJSON_GetObjectItemCaseSensitive(assistant, "tool_calls");
        if (!cJSON_GetArraySize(calls)) {
            cJSON *content = cJSON_GetObjectItemCaseSensitive(assistant, "content");
            puts(cJSON_IsString(content) ? content->valuestring : "");
            cJSON_Delete(json);
            break;
        }
        cJSON_AddItemToArray(messages, cJSON_Duplicate(assistant, 1));
        cJSON *call;
        cJSON_ArrayForEach(call, calls) {
            cJSON *function = cJSON_GetObjectItemCaseSensitive(call, "function");
            const char *name = string_field(function, "name");
            cJSON *args = cJSON_Parse(string_field(function, "arguments"));
            char *result;
            if (!strcmp(name, "LSP")) result = strdup("LSP is not implemented yet");
            else if (!strcmp(name, "Read")) result = read_file(string_field(args, "file_path"));
            else if (!strcmp(name, "Write")) {
                FILE *file = fopen(string_field(args, "file_path"), "w");
                if (!file) fail("Cannot write file");
                fputs(string_field(args, "content"), file); fclose(file); result = strdup("OK");
            } else if (!strcmp(name, "Bash")) {
                FILE *process = popen(string_field(args, "command"), "r");
                if (!process) fail("Cannot run command");
                result = read_stream(process); pclose(process);
            } else fail("Unknown tool");
            cJSON *reply = message("tool", result);
            cJSON_AddStringToObject(reply, "tool_call_id", string_field(call, "id"));
            cJSON_AddItemToArray(messages, reply);
            free(result); cJSON_Delete(args);
        }
        cJSON_Delete(json);
    }
    cJSON_Delete(messages); cJSON_Delete(tools);
    lsp_deinit(&lsp);
    curl_slist_free_all(headers); free(auth); free(url); curl_global_cleanup();
    return 0;
}
