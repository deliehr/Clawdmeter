#pragma once
// The GitLab page: a second LVGL screen beside the meters, reached by a
// right-to-left swipe and left by a left-to-right one (main.cpp). Each row
// is a project's name over its newest pipeline's stages, drawn as GitLab's
// connected status circles.
#include "gitlab.h"

void gitlab_page_init(void);

void gitlab_page_set_data(const GitlabData* d);

void gitlab_page_show(void);
void gitlab_page_hide(void);
bool gitlab_page_visible(void);

// Once a second or so: dims the rows when no `gl` write came for a while.
void gitlab_page_tick(void);
