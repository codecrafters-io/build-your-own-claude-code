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

static char *trim(char *value) {
    value += strspn(value, " \t\r\n\"'");
    size_t length = strlen(value);
    while (length && strchr(" \t\r\n\"'", value[length - 1])) value[--length] = 0;
    return value;
}

static char *skill_catalog(void) {
    struct lsp_buffer catalog = {strdup("You have access to the following skills:\n"), 0};
    catalog.size = strlen(catalog.data);
    DIR *directory = opendir(".claude/skills");
    if (!directory) return catalog.data;
    struct dirent *entry;
    while ((entry = readdir(directory))) {
        if (entry->d_name[0] == '.') continue;
        size_t size = strlen(entry->d_name) + 32;
        char *path = malloc(size);
        if (!path) fail("Out of memory");
        snprintf(path, size, ".claude/skills/%s/SKILL.md", entry->d_name);
        FILE *file = fopen(path, "r");
        free(path);
        if (!file) continue;
        char *line = NULL, *name = strdup(entry->d_name), *description = strdup("");
        size_t capacity = 0;
        if (getline(&line, &capacity, file) > 0 && !strcmp(trim(line), "---")) {
            while (getline(&line, &capacity, file) > 0 && strcmp(trim(line), "---")) {
                char *colon = strchr(line, ':');
                if (!colon) continue;
                *colon = 0;
                if (!strcmp(trim(line), "name")) { free(name); name = strdup(trim(colon + 1)); }
                if (!strcmp(trim(line), "description")) { free(description); description = strdup(trim(colon + 1)); }
            }
            lsp_append("\n- ", 1, 3, &catalog);
            lsp_append(name, 1, strlen(name), &catalog);
            lsp_append(": ", 1, 2, &catalog);
            lsp_append(description, 1, strlen(description), &catalog);
        }
        free(line); free(name); free(description); fclose(file);
    }
    closedir(directory);
    return catalog.data;
}

int main(int argc, char **argv) {
    if (argc != 3 || strcmp(argv[1], "-p")) fail("-p is required");
    curl_global_init(CURL_GLOBAL_DEFAULT);
    char *system = skill_catalog();
    cJSON *tools = cJSON_CreateArray();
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

    curl_slist_free_all(headers); free(auth); free(url); curl_global_cleanup();
    return 0;
}
