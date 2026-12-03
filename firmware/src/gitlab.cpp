#include "gitlab.h"
#include <ArduinoJson.h>
#include <string.h>

static const char GL_PREFIX[] = "{\"gl\":";

static char known_stage(char c) {
    return strchr("swfrpckm", c) && c ? c : 'n';
}

static void copy_name(char* dst, const char* src) {
    size_t n = src ? strlen(src) : 0;
    if (n >= GL_NAME_LEN) n = GL_NAME_LEN - 1;
    if (n) memcpy(dst, src, n);
    dst[n] = '\0';
}

bool gitlab_is_payload(const char* json) {
    return json && strncmp(json, GL_PREFIX, sizeof(GL_PREFIX) - 1) == 0;
}

GitlabParse gitlab_parse(const char* json, GitlabData* out) {
    if (!gitlab_is_payload(json)) return GL_PARSE_NOT_GITLAB;

    JsonDocument doc;
    if (deserializeJson(doc, json)) return GL_PARSE_ERROR;
    JsonVariant gl = doc["gl"];
    if (!gl.is<JsonArray>()) return GL_PARSE_ERROR;

    GitlabData d = {};
    for (JsonVariant row : gl.as<JsonArray>()) {
        if (d.count == GL_MAX_PROJECTS) break;
        if (!row.is<JsonArray>() || !row[0].is<const char*>()) continue;
        GitlabProject& p = d.projects[d.count++];
        copy_name(p.name, row[0].as<const char*>());
        const char* stages = row[1] | "";
        int n = 0;
        for (; stages[n] && n < GL_MAX_STAGES; n++) p.stages[n] = known_stage(stages[n]);
        p.stages[n] = '\0';
    }
    *out = d;
    return GL_PARSE_OK;
}
