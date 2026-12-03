#pragma once
// GitLab pipelines for the second page (gitlab_page.cpp): the newest
// pipeline of each recently active project, one status code per stage.
//
// The app sends them as their own write, never mixed with usage:
//   {"gl":[["project name","sswr"],["other","f"]]}
// Stage codes: s success, w success with warnings, f failed, r running,
// p pending (created, preparing, waiting), c canceled, k skipped,
// m manual or scheduled. Anything else draws as `p`'s grey sibling, `n`.
//
// Pure (no Arduino / LVGL) so the native tests cover it:
//   pio test -d firmware -e native -f test_gitlab
#include <stdint.h>

#define GL_MAX_PROJECTS 8
#define GL_MAX_STAGES   10
#define GL_NAME_LEN     40

struct GitlabProject {
    char name[GL_NAME_LEN];
    char stages[GL_MAX_STAGES + 1];
};

struct GitlabData {
    int8_t        count;    // -1 until the first `gl` write
    GitlabProject projects[GL_MAX_PROJECTS];
};

enum GitlabParse {
    GL_PARSE_NOT_GITLAB,   // a usage payload: hand it to payload_parse
    GL_PARSE_OK,
    GL_PARSE_ERROR,        // a `gl` write that didn't parse; `out` untouched
};

// Fills `out` from a `{"gl":…}` write. Projects past GL_MAX_PROJECTS and
// stages past GL_MAX_STAGES are dropped; unknown stage codes become 'n'.
GitlabParse gitlab_parse(const char* json, GitlabData* out);

bool gitlab_is_payload(const char* json);
