// gitlab: the `gl` write the GitLab page draws from.
//   pio test -d firmware -e native -f test_gitlab
#include <unity.h>
#include <string.h>
#include "gitlab.h"

void setUp(void) {}
void tearDown(void) {}

static void test_usage_payload_is_not_gitlab(void) {
    GitlabData d = {};
    d.count = 3;
    TEST_ASSERT_EQUAL(GL_PARSE_NOT_GITLAB, gitlab_parse("{\"s\":12,\"ok\":true}", &d));
    TEST_ASSERT_EQUAL(3, d.count);
}

static void test_projects_and_stages(void) {
    GitlabData d = {};
    TEST_ASSERT_EQUAL(GL_PARSE_OK, gitlab_parse("{\"gl\":[[\"web\",\"sswr\"],[\"api\",\"f\"]]}", &d));
    TEST_ASSERT_EQUAL(2, d.count);
    TEST_ASSERT_EQUAL_STRING("web", d.projects[0].name);
    TEST_ASSERT_EQUAL_STRING("sswr", d.projects[0].stages);
    TEST_ASSERT_EQUAL_STRING("api", d.projects[1].name);
    TEST_ASSERT_EQUAL_STRING("f", d.projects[1].stages);
}

static void test_empty_list_is_known_empty(void) {
    GitlabData d = {};
    d.count = -1;
    TEST_ASSERT_EQUAL(GL_PARSE_OK, gitlab_parse("{\"gl\":[]}", &d));
    TEST_ASSERT_EQUAL(0, d.count);
}

static void test_unknown_codes_and_limits(void) {
    GitlabData d = {};
    TEST_ASSERT_EQUAL(GL_PARSE_OK,
        gitlab_parse("{\"gl\":[[\"a-very-long-project-name-that-keeps-going-on-and-on\",\"sxsssssssssss\"]]}", &d));
    TEST_ASSERT_EQUAL(1, d.count);
    TEST_ASSERT_EQUAL(GL_NAME_LEN - 1, (int)strlen(d.projects[0].name));
    TEST_ASSERT_EQUAL(GL_MAX_STAGES, (int)strlen(d.projects[0].stages));
    TEST_ASSERT_EQUAL_CHAR('n', d.projects[0].stages[1]);
}

static void test_too_many_projects_are_dropped(void) {
    char json[400] = "{\"gl\":[";
    for (int i = 0; i < GL_MAX_PROJECTS + 3; i++) strcat(json, i ? ",[\"p\",\"s\"]" : "[\"p\",\"s\"]");
    strcat(json, "]}");
    GitlabData d = {};
    TEST_ASSERT_EQUAL(GL_PARSE_OK, gitlab_parse(json, &d));
    TEST_ASSERT_EQUAL(GL_MAX_PROJECTS, d.count);
}

static void test_malformed_rows_are_skipped(void) {
    GitlabData d = {};
    TEST_ASSERT_EQUAL(GL_PARSE_OK, gitlab_parse("{\"gl\":[42,[\"ok\"],[7,\"s\"]]}", &d));
    TEST_ASSERT_EQUAL(1, d.count);
    TEST_ASSERT_EQUAL_STRING("ok", d.projects[0].name);
    TEST_ASSERT_EQUAL_STRING("", d.projects[0].stages);
}

static void test_broken_gitlab_write_keeps_data(void) {
    GitlabData d = {};
    d.count = 2;
    TEST_ASSERT_EQUAL(GL_PARSE_ERROR, gitlab_parse("{\"gl\":[[\"web\"", &d));
    TEST_ASSERT_EQUAL(GL_PARSE_ERROR, gitlab_parse("{\"gl\":5}", &d));
    TEST_ASSERT_EQUAL(2, d.count);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_usage_payload_is_not_gitlab);
    RUN_TEST(test_projects_and_stages);
    RUN_TEST(test_empty_list_is_known_empty);
    RUN_TEST(test_unknown_codes_and_limits);
    RUN_TEST(test_too_many_projects_are_dropped);
    RUN_TEST(test_malformed_rows_are_skipped);
    RUN_TEST(test_broken_gitlab_write_keeps_data);
    return UNITY_END();
}
