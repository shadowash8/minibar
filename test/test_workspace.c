//-------------------------------------------------------------------------------------------------
// Copyright (c) 2026 Marcus Geelnard
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
// associated documentation files (the "Software"), to deal in the Software without restriction,
// including without limitation the rights to use, copy, modify, merge, publish, distribute,
// sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all copies or
// substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT
// NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//-------------------------------------------------------------------------------------------------

#include <system/workspace.h>

#include <minitest.h>
#include <stddef.h>
#include <stdint.h>

#include "workspace_internal.h"

static workspace_t make_workspace(uint64_t coord_key, const char* name) {
  return (workspace_t){.coord_key = coord_key, .name_key = workspace_name_key(name)};
}

TEST_MAIN("workspace") {
  TEST_CASE("an uninitialized monitor is inert") {
    uint8_t states[WORKSPACE_MAX];
    workspace_destroy();
    CHECK_EQ_INT(workspace_generation(), 0);
    CHECK_EQ_INT(workspace_get_states(NULL, states), 0);
    workspace_activate(NULL, 0);
  }

  TEST_CASE("initialization without a workspace manager is inert") {
    uint8_t states[WORKSPACE_MAX];
    workspace_init();
    CHECK_EQ_INT(workspace_generation(), 0);
    CHECK_EQ_INT(workspace_get_states(NULL, states), 0);
    workspace_activate(NULL, 0);
    workspace_destroy();
  }

  TEST_CASE("trailing numbers are parsed") {
    CHECK(workspace_name_key("Workspace 12") == 12);
    CHECK(workspace_name_key("42") == 42);
    CHECK(workspace_name_key("4 2") == 2);
    CHECK(workspace_name_key("0") == 0);
    CHECK(workspace_name_key("Workspace") == UINT64_MAX);
    CHECK(workspace_name_key("2nd") == UINT64_MAX);
    CHECK(workspace_name_key("") == UINT64_MAX);
  }

  TEST_CASE("workspaces are ordered by trailing number") {
    workspace_t workspaces[] = {
        make_workspace(UINT64_MAX, "Workspace 10"),
        make_workspace(UINT64_MAX, "Workspace 2"),
        make_workspace(UINT64_MAX, "no number"),
        make_workspace(UINT64_MAX, "Workspace 1"),
    };
    workspace_t* items[4];
    size_t count = 0;
    for (size_t i = 0; i < 4; ++i) {
      count = workspace_insert_sorted(items, count, 4, &workspaces[i]);
    }

    CHECK_EQ_INT(count, 4);
    CHECK(items[0] == &workspaces[3]);
    CHECK(items[1] == &workspaces[1]);
    CHECK(items[2] == &workspaces[0]);
    CHECK(items[3] == &workspaces[2]);
  }

  TEST_CASE("coordinates take precedence over names") {
    workspace_t workspaces[] = {
        make_workspace(2, "Workspace 1"),
        make_workspace(1, "Workspace 2"),
    };
    workspace_t* items[2];
    size_t count = 0;
    for (size_t i = 0; i < 2; ++i) {
      count = workspace_insert_sorted(items, count, 2, &workspaces[i]);
    }

    CHECK_EQ_INT(count, 2);
    CHECK(items[0] == &workspaces[1]);
    CHECK(items[1] == &workspaces[0]);
  }

  TEST_CASE("workspaces that compare equal keep their order") {
    workspace_t workspaces[] = {
        make_workspace(UINT64_MAX, "first"),
        make_workspace(UINT64_MAX, "second"),
        make_workspace(UINT64_MAX, "third"),
    };
    workspace_t* items[3];
    size_t count = 0;
    for (size_t i = 0; i < 3; ++i) {
      count = workspace_insert_sorted(items, count, 3, &workspaces[i]);
    }

    CHECK_EQ_INT(count, 3);
    CHECK(items[0] == &workspaces[0]);
    CHECK(items[1] == &workspaces[1]);
    CHECK(items[2] == &workspaces[2]);
  }

  TEST_CASE("a full array keeps the workspaces that sort first") {
    workspace_t workspaces[] = {
        make_workspace(UINT64_MAX, "5"),
        make_workspace(UINT64_MAX, "4"),
        make_workspace(UINT64_MAX, "9"),
        make_workspace(UINT64_MAX, "1"),
    };
    workspace_t* items[2];
    size_t count = 0;
    for (size_t i = 0; i < 4; ++i) {
      count = workspace_insert_sorted(items, count, 2, &workspaces[i]);
    }

    CHECK_EQ_INT(count, 2);
    CHECK(items[0] == &workspaces[3]);
    CHECK(items[1] == &workspaces[1]);
  }
}
