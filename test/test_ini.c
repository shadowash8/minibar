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

#include <base/ini.h>

#include <minitest.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static char s_tmpfile_path[128];

static void delete_tmpfile(void) {
  if (s_tmpfile_path[0] != 0) {
    unlink(s_tmpfile_path);
  }
}

static const char* create_tmpfile(const char* str) {
  // Open a temporary file.
  char template[] = "/tmp/ini_test_XXXXXX";
  int fd = mkstemp(template);
  if (fd == -1) {
    abort();
  }

  // Copy the file name to a static scope variable (the return value).
  strncpy(s_tmpfile_path, template, sizeof(s_tmpfile_path) - 1);
  s_tmpfile_path[sizeof(s_tmpfile_path) - 1] = 0;

  // Write the string to the temporary file.
  const size_t num_bytes = strlen(str);
  const ssize_t bytes_written = write(fd, str, num_bytes);
  close(fd);
  if (((size_t)bytes_written) != num_bytes) {
    delete_tmpfile();
    abort();
  }

  return s_tmpfile_path;
}

static void set_str(const char** dst, const char* value) {
  free((void*)*dst);
  *dst = value != NULL ? strdup(value) : NULL;
}

//-------------------------------------------------------------------------------------------------
// Unit tests.
//-------------------------------------------------------------------------------------------------

//-----------------------------------------------------------------------------------------------
// Test all types.
//-----------------------------------------------------------------------------------------------
static void test_types(void) {
  TEST_CASE("Types") {
    // GIVEN
    static const char* TEST_STR =
        "[hello]\n"
        "val_str =   hello  \n"
        "val_int=-1234\n"
        "val_double =-1234.5  \n";
    const char* path = create_tmpfile(TEST_STR);
    ini_t* ini = ini_open(path);

    // WHEN
    const char* val_str = NULL;
    int val_int = -1;
    double val_double = -1.0;
    while (ini_next(ini)) {
      if (ini_is_key(ini, "hello.val_str")) {
        set_str(&val_str, ini_as_str(ini));
      } else if (ini_is_key(ini, "hello.val_int")) {
        val_int = ini_as_int(ini);
      } else if (ini_is_key(ini, "hello.val_double")) {
        val_double = ini_as_double(ini);
      }
    }

    // THEN
    CHECK_EQ_STR(val_str, "hello");
    CHECK_EQ_INT(val_int, -1234);
    CHECK_EQ_DBL(val_double, -1234.5);

    // (cleanup)
    free((void*)val_str);
    ini_close(ini);
    delete_tmpfile();
  }
}

//-----------------------------------------------------------------------------------------------
// Test strings.
//-----------------------------------------------------------------------------------------------
static void test_strings(void) {
  TEST_CASE("Strings") {
    // GIVEN
    static const char* TEST_STR =
        "[strings]\n"
        "a =   Lorem  \n"
        "b=Lorem ipsum dolor sit amet\n"
        "c= \" Lorem ipsum dolor sit amet \"\n"
        "d=Lorem  # A comment\n"
        "e =  Lorem ipsum dolor sit amet   \n"
        "f =  Lorem ipsum  # dolor sit amet   \n"
        "g =  \"Lorem ipsum  # dolor sit amet\"   \n"
        "h =  \n"
        "i =\"\"\n";
    const char* path = create_tmpfile(TEST_STR);
    ini_t* ini = ini_open(path);

    // WHEN
    const char* a = NULL;
    const char* b = NULL;
    const char* c = NULL;
    const char* d = NULL;
    const char* e = NULL;
    const char* f = NULL;
    const char* g = NULL;
    const char* h = NULL;
    const char* i = NULL;
    while (ini_next(ini)) {
      if (ini_is_key(ini, "strings.a")) {
        set_str(&a, ini_as_str(ini));
      } else if (ini_is_key(ini, "strings.b")) {
        set_str(&b, ini_as_str(ini));
      } else if (ini_is_key(ini, "strings.c")) {
        set_str(&c, ini_as_str(ini));
      } else if (ini_is_key(ini, "strings.d")) {
        set_str(&d, ini_as_str(ini));
      } else if (ini_is_key(ini, "strings.e")) {
        set_str(&e, ini_as_str(ini));
      } else if (ini_is_key(ini, "strings.f")) {
        set_str(&f, ini_as_str(ini));
      } else if (ini_is_key(ini, "strings.g")) {
        set_str(&g, ini_as_str(ini));
      } else if (ini_is_key(ini, "strings.h")) {
        set_str(&h, ini_as_str(ini));
      } else if (ini_is_key(ini, "strings.i")) {
        set_str(&i, ini_as_str(ini));
      }
    }

    // THEN
    CHECK_EQ_STR(a, "Lorem");
    CHECK_EQ_STR(b, "Lorem ipsum dolor sit amet");
    CHECK_EQ_STR(c, " Lorem ipsum dolor sit amet ");
    CHECK_EQ_STR(d, "Lorem");
    CHECK_EQ_STR(e, "Lorem ipsum dolor sit amet");
    CHECK_EQ_STR(f, "Lorem ipsum");
    CHECK_EQ_STR(g, "Lorem ipsum  # dolor sit amet")
    CHECK_EQ_STR(h, "");
    CHECK_EQ_STR(i, "");

    // (cleanup)
    free((void*)a);
    free((void*)b);
    free((void*)c);
    free((void*)d);
    free((void*)e);
    free((void*)f);
    free((void*)g);
    free((void*)h);
    free((void*)i);
    ini_close(ini);
    delete_tmpfile();
  }
}

//-----------------------------------------------------------------------------------------------
// Test keys.
//-----------------------------------------------------------------------------------------------
static void test_keys(void) {
  TEST_CASE("Keys") {
    // GIVEN
    static const char* TEST_STR =
        "[section1]\n"
        "a=1\n"
        "  # A comment\n"
        "b=2\n"
        "c=3\n"
        "= bare_value\n"
        "\n"
        "[section2]\n"
        "\n"
        " a=4\n"
        "  b =5\n"
        "   c  =6\n"
        "unhandled=x\n"
        "[unhandled_section]\n"
        "unhandled=y\n"
        "\n"
        "\n";
    const char* path = create_tmpfile(TEST_STR);
    ini_t* ini = ini_open(path);

    // WHEN
    int section1_a = -1;
    int section1_b = -1;
    int section1_c = -1;
    int section2_a = -1;
    int section2_b = -1;
    int section2_c = -1;
    int num_unhandled = 0;
    int num_empty_key = 0;
    while (ini_next(ini)) {
      if (ini_is_key(ini, "section1.a")) {
        CHECK_EQ_STR(ini_get_key(ini), "section1.a");
        section1_a = ini_as_int(ini);
      } else if (ini_is_key(ini, "section1.b")) {
        section1_b = ini_as_int(ini);
      } else if (ini_is_key(ini, "section1.c")) {
        section1_c = ini_as_int(ini);
      } else if (ini_is_key(ini, "section2.a")) {
        section2_a = ini_as_int(ini);
      } else if (ini_is_key(ini, "section2.b")) {
        section2_b = ini_as_int(ini);
      } else if (ini_is_key(ini, "section2.c")) {
        section2_c = ini_as_int(ini);
      } else if (ini_has_key_value(ini)) {
        ++num_unhandled;
      } else if (strcmp(ini_as_str(ini), "bare_value") == 0) {
        ++num_empty_key;
      }
    }

    // THEN
    CHECK_EQ_INT(section1_a, 1);
    CHECK_EQ_INT(section1_b, 2);
    CHECK_EQ_INT(section1_c, 3);
    CHECK_EQ_INT(section2_a, 4);
    CHECK_EQ_INT(section2_b, 5);
    CHECK_EQ_INT(section2_c, 6);
    CHECK_EQ_INT(num_unhandled, 2);
    CHECK_EQ_INT(num_empty_key, 1);

    // (cleanup)
    ini_close(ini);
    delete_tmpfile();
  }
}

//-----------------------------------------------------------------------------------------------
// Test section names with spaces (e.g. [Desktop Entry], [Desktop Action New]).
//-----------------------------------------------------------------------------------------------
static void test_sections_with_spaces(void) {
  TEST_CASE("Sections with spaces") {
    static const char* TEST_STR =
        "[Desktop Entry]\n"
        "Name=MyApp\n"
        "Exec=/usr/bin/myapp\n"
        "[Desktop Action New]\n"
        "Name=New Window\n"
        "Exec=/usr/bin/myapp --new-window\n";
    const char* path = create_tmpfile(TEST_STR);
    ini_t* ini = ini_open(path);

    const char* de_name = NULL;
    const char* de_exec = NULL;
    const char* da_name = NULL;
    const char* da_exec = NULL;
    while (ini_next(ini)) {
      if (ini_is_key(ini, "Desktop Entry.Name")) {
        set_str(&de_name, ini_as_str(ini));
      } else if (ini_is_key(ini, "Desktop Entry.Exec")) {
        set_str(&de_exec, ini_as_str(ini));
      } else if (ini_is_key(ini, "Desktop Action New.Name")) {
        set_str(&da_name, ini_as_str(ini));
      } else if (ini_is_key(ini, "Desktop Action New.Exec")) {
        set_str(&da_exec, ini_as_str(ini));
      }
    }

    CHECK_EQ_STR(de_name, "MyApp");
    CHECK_EQ_STR(de_exec, "/usr/bin/myapp");
    CHECK_EQ_STR(da_name, "New Window");
    CHECK_EQ_STR(da_exec, "/usr/bin/myapp --new-window");

    free((void*)de_name);
    free((void*)de_exec);
    free((void*)da_name);
    free((void*)da_exec);
    ini_close(ini);
    delete_tmpfile();
  }
}

//-----------------------------------------------------------------------------------------------
// Test key names with spaces.
//-----------------------------------------------------------------------------------------------
static void test_keys_with_spaces(void) {
  TEST_CASE("Keys with spaces") {
    static const char* TEST_STR =
        "[section]\n"
        "key with spaces = value1\n"
        "nospace=value2\n";
    const char* path = create_tmpfile(TEST_STR);
    ini_t* ini = ini_open(path);

    const char* spaced = NULL;
    const char* plain = NULL;
    while (ini_next(ini)) {
      if (ini_is_key(ini, "section.key with spaces")) {
        set_str(&spaced, ini_as_str(ini));
      } else if (ini_is_key(ini, "section.nospace")) {
        set_str(&plain, ini_as_str(ini));
      }
    }

    CHECK_EQ_STR(spaced, "value1");
    CHECK_EQ_STR(plain, "value2");

    free((void*)spaced);
    free((void*)plain);
    ini_close(ini);
    delete_tmpfile();
  }
}

//-----------------------------------------------------------------------------------------------
// Test '#' as the first character of a value (e.g. hex colors).
//-----------------------------------------------------------------------------------------------
static void test_hash_at_value_start(void) {
  TEST_CASE("Hash at value start") {
    static const char* TEST_STR =
        "[section]\n"
        "color=#af4853\n"
        "inline=value #comment\n"
        "nospace=value#notacomment\n";
    const char* path = create_tmpfile(TEST_STR);
    ini_t* ini = ini_open(path);

    const char* color = NULL;
    const char* inline_val = NULL;
    const char* nospace = NULL;
    while (ini_next(ini)) {
      if (ini_is_key(ini, "section.color")) {
        set_str(&color, ini_as_str(ini));
      } else if (ini_is_key(ini, "section.inline")) {
        set_str(&inline_val, ini_as_str(ini));
      } else if (ini_is_key(ini, "section.nospace")) {
        set_str(&nospace, ini_as_str(ini));
      }
    }

    CHECK_EQ_STR(color, "#af4853");
    CHECK_EQ_STR(inline_val, "value");
    CHECK_EQ_STR(nospace, "value#notacomment");

    free((void*)color);
    free((void*)inline_val);
    free((void*)nospace);
    ini_close(ini);
    delete_tmpfile();
  }
}

//-----------------------------------------------------------------------------------------------
// Test edge cases: empty sections, unclosed brackets, whitespace padding.
//-----------------------------------------------------------------------------------------------
static void test_section_edge_cases(void) {
  TEST_CASE("Section edge cases") {
    static const char* TEST_STR =
        "[Section A]\n"
        "x=1\n"
        "[]\n"
        "y=2\n"
        "[Valid]\n"
        "z=3\n";
    const char* path = create_tmpfile(TEST_STR);
    ini_t* ini = ini_open(path);

    int x = -1;
    int y = -1;
    int z = -1;
    while (ini_next(ini)) {
      if (ini_is_key(ini, "Section A.x")) {
        x = ini_as_int(ini);
      } else if (ini_is_key(ini, "Section A.y")) {
        y = ini_as_int(ini);
      } else if (ini_is_key(ini, "Valid.z")) {
        z = ini_as_int(ini);
      }
    }

    CHECK_EQ_INT(x, 1);
    // An empty section [] resets the section name to empty, so y gets key ".y"
    // (not "Section A.y") and should be ignored by the check above.
    CHECK_EQ_INT(y, -1);
    CHECK_EQ_INT(z, 3);

    ini_close(ini);
    delete_tmpfile();
  }
}

//-----------------------------------------------------------------------------------------------
// Test boolean parsing.
//-----------------------------------------------------------------------------------------------
static void test_booleans(void) {
  TEST_CASE("Booleans") {
    // GIVEN
    static const char* TEST_STR =
        "[flags]\n"
        "t1 = true\n"
        "t2 = TRUE\n"
        "t3 = True\n"
        "t4 = yes\n"
        "t5 = YES\n"
        "t6 = on\n"
        "t7 = ON\n"
        "t8 = 1\n"
        "f1 = false\n"
        "f2 = FALSE\n"
        "f3 = no\n"
        "f4 = off\n"
        "f5 = 0\n"
        "f6 = something\n"
        "f7 = \n";
    const char* path = create_tmpfile(TEST_STR);
    ini_t* ini = ini_open(path);

    while (ini_next(ini)) {
      if (ini_is_key(ini, "flags.t1")) {
        CHECK_EQ_INT(ini_as_bool(ini), 1);
      } else if (ini_is_key(ini, "flags.t2")) {
        CHECK_EQ_INT(ini_as_bool(ini), 1);
      } else if (ini_is_key(ini, "flags.t3")) {
        CHECK_EQ_INT(ini_as_bool(ini), 1);
      } else if (ini_is_key(ini, "flags.t4")) {
        CHECK_EQ_INT(ini_as_bool(ini), 1);
      } else if (ini_is_key(ini, "flags.t5")) {
        CHECK_EQ_INT(ini_as_bool(ini), 1);
      } else if (ini_is_key(ini, "flags.t6")) {
        CHECK_EQ_INT(ini_as_bool(ini), 1);
      } else if (ini_is_key(ini, "flags.t7")) {
        CHECK_EQ_INT(ini_as_bool(ini), 1);
      } else if (ini_is_key(ini, "flags.t8")) {
        CHECK_EQ_INT(ini_as_bool(ini), 1);
      } else if (ini_is_key(ini, "flags.f1")) {
        CHECK_EQ_INT(ini_as_bool(ini), 0);
      } else if (ini_is_key(ini, "flags.f2")) {
        CHECK_EQ_INT(ini_as_bool(ini), 0);
      } else if (ini_is_key(ini, "flags.f3")) {
        CHECK_EQ_INT(ini_as_bool(ini), 0);
      } else if (ini_is_key(ini, "flags.f4")) {
        CHECK_EQ_INT(ini_as_bool(ini), 0);
      } else if (ini_is_key(ini, "flags.f5")) {
        CHECK_EQ_INT(ini_as_bool(ini), 0);
      } else if (ini_is_key(ini, "flags.f6")) {
        CHECK_EQ_INT(ini_as_bool(ini), 0);
      } else if (ini_is_key(ini, "flags.f7")) {
        CHECK_EQ_INT(ini_as_bool(ini), 0);
      }
    }

    // THEN
    // All assertions are done inline above.

    // (cleanup)
    ini_close(ini);
    delete_tmpfile();
  }
}

//-----------------------------------------------------------------------------------------------
// Test line continuation with '\'.
//-----------------------------------------------------------------------------------------------
static void test_line_continuation(void) {
  TEST_CASE("Line continuation") {
    // GIVEN
    static const char* TEST_STR =
        "[section]\n"
        "a = hello \\\n"
        "  world\n"
        "b = foo \\\n"
        "  bar \\\n"
        "  baz\n"
        "c = long \\\n"
        "  value\n"
        "d = x\\\n"
        "   y\\\n"
        "  z\n"
        "e = \\\n"
        "  cont\n"
        "f = normal\n"
        "g = \"quoted\\\"\n"
        "  not continuation\n"
        "h = alpha \\\n"
        "beta \\\n"
        "gamma\n"
        "j = cont_ws \\\n"
        "   part2   \n"
        "k = \"unclosed\n"
        "l = after\n"
        "i = lone backslash\\";
    const char* path = create_tmpfile(TEST_STR);
    ini_t* ini = ini_open(path);

    const char* a = NULL;
    const char* b = NULL;
    const char* c = NULL;
    const char* d = NULL;
    const char* e = NULL;
    const char* f = NULL;
    const char* g = NULL;
    const char* h = NULL;
    const char* i = NULL;
    const char* j = NULL;
    const char* l_val = NULL;
    while (ini_next(ini)) {
      if (ini_is_key(ini, "section.a")) {
        set_str(&a, ini_as_str(ini));
      } else if (ini_is_key(ini, "section.b")) {
        set_str(&b, ini_as_str(ini));
      } else if (ini_is_key(ini, "section.c")) {
        set_str(&c, ini_as_str(ini));
      } else if (ini_is_key(ini, "section.d")) {
        set_str(&d, ini_as_str(ini));
      } else if (ini_is_key(ini, "section.e")) {
        set_str(&e, ini_as_str(ini));
      } else if (ini_is_key(ini, "section.f")) {
        set_str(&f, ini_as_str(ini));
      } else if (ini_is_key(ini, "section.g")) {
        set_str(&g, ini_as_str(ini));
      } else if (ini_is_key(ini, "section.h")) {
        set_str(&h, ini_as_str(ini));
      } else if (ini_is_key(ini, "section.i")) {
        set_str(&i, ini_as_str(ini));
      } else if (ini_is_key(ini, "section.j")) {
        set_str(&j, ini_as_str(ini));
      } else if (ini_is_key(ini, "section.l")) {
        set_str(&l_val, ini_as_str(ini));
      }
    }

    // THEN
    CHECK_EQ_STR(a, "hello world");
    CHECK_EQ_STR(b, "foo bar baz");
    CHECK_EQ_STR(c, "long value");
    CHECK_EQ_STR(d, "xyz");
    CHECK_EQ_STR(e, "cont");
    CHECK_EQ_STR(f, "normal");
    CHECK_EQ_STR(g, "quoted\\");
    CHECK_EQ_STR(h, "alpha beta gamma");
    CHECK_EQ_STR(i, "lone backslash");
    CHECK_EQ_STR(j, "cont_ws part2");
    CHECK_EQ_STR(l_val, "after");

    free((void*)a);
    free((void*)b);
    free((void*)c);
    free((void*)d);
    free((void*)e);
    free((void*)f);
    free((void*)g);
    free((void*)h);
    free((void*)i);
    free((void*)j);
    free((void*)l_val);
    ini_close(ini);
    delete_tmpfile();
  }
}

//-----------------------------------------------------------------------------------------------
// Test the strict value conversions.
//-----------------------------------------------------------------------------------------------
static void test_strict_values(void) {
  TEST_CASE("Strict values") {
    // GIVEN
    static const char* TEST_STR =
        "[s]\n"
        "i1 = -42\n"
        "i2 = 32px\n"
        "i3 = \n"
        "b1 = Off\n"
        "b2 = yes\n"
        "b3 = maybe\n";
    ini_t* ini = ini_open(create_tmpfile(TEST_STR));

    // WHEN / THEN
    while (ini_next(ini)) {
      int i = 7;
      bool b = true;
      if (ini_is_key(ini, "s.i1")) {
        CHECK(ini_try_int(ini, &i));
        CHECK_EQ_INT(i, -42);
        CHECK_EQ_INT(ini_line(ini), 2);
      } else if (ini_is_key(ini, "s.i2") || ini_is_key(ini, "s.i3")) {
        CHECK(!ini_try_int(ini, &i));
        CHECK_EQ_INT(i, 7);
      } else if (ini_is_key(ini, "s.b1")) {
        CHECK(ini_try_bool(ini, &b));
        CHECK_EQ_BOOL(b, false);
      } else if (ini_is_key(ini, "s.b2")) {
        b = false;
        CHECK(ini_try_bool(ini, &b));
        CHECK_EQ_BOOL(b, true);
      } else if (ini_is_key(ini, "s.b3")) {
        CHECK(!ini_try_bool(ini, &b));
        CHECK_EQ_BOOL(b, true);
      }
    }

    ini_close(ini);
    delete_tmpfile();
  }
}

TEST_MAIN("ini file loader") {
  test_types();
  test_strings();
  test_keys();
  test_sections_with_spaces();
  test_keys_with_spaces();
  test_hash_at_value_start();
  test_section_edge_cases();
  test_booleans();
  test_line_continuation();
  test_strict_values();
}
