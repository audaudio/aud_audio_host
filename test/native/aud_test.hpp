// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// A tiny test harness for the native tests: AUD_TEST registers a test,
// AUD_CHECK records a failure with its location, AUD_CHECK_MSG with a
// message of the test's own, the runner prints the summary and returns
// the failure count. AUD_TEST_FILTER in the
// environment runs only the tests whose name contains it, AUD_TEST_FILE the
// tests of the files whose name contains it, or of all others when it starts
// with a minus.

#ifndef AUD_TEST_HPP
#define AUD_TEST_HPP

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

namespace aud_test {

struct Test {
  std::string name;
  std::string file;
  std::function<void()> body;
};

inline std::vector<Test>& tests() {
  static std::vector<Test> list;
  return list;
}

inline int& failures() {
  static int count = 0;
  return count;
}

inline const char*& currentTest() {
  static const char* name = "";
  return name;
}

// Runs after every test body, e.g. a check of the watchdog.
inline std::function<void()>& afterEach() {
  static std::function<void()> hook;
  return hook;
}

struct Registrar {
  Registrar(const char* name, const char* file, std::function<void()> body) {
    tests().push_back({name, file, std::move(body)});
  }
};

inline void fail(const char* expression, const char* file, int line) {
  failures() += 1;
  std::printf("  FAILED %s:%d in %s: %s\n", file, line, currentTest(),
              expression);
}

inline bool isNear(double a, double b, double tolerance, const char* file,
                 int line) {
  if (std::fabs(a - b) <= tolerance) return true;
  std::printf("  %s:%d: %.9g is not within %g of %.9g\n", file, line, a,
              tolerance, b);
  return false;
}

inline bool isWanted(const Test& test) {
  const char* name = std::getenv("AUD_TEST_FILTER");
  const char* file = std::getenv("AUD_TEST_FILE");
  if (name != nullptr && test.name.find(name) == std::string::npos) {
    return false;
  }
  if (file == nullptr) return true;
  const bool others = file[0] == '-';
  return (test.file.find(file + others) == std::string::npos) == others;
}

inline int run() {
  int passed = 0;
  size_t ran = 0;
  for (const Test& test : tests()) {
    if (!isWanted(test)) continue;
    ran += 1;
    const int before = failures();
    currentTest() = test.name.c_str();
    test.body();
    if (afterEach()) afterEach()();
    if (failures() == before) {
      passed += 1;
    } else {
      std::printf("FAILED: %s\n", test.name.c_str());
    }
  }
  std::printf("%d of %zu native tests passed, %d checks failed\n", passed,
              ran, failures());
  return failures() == 0 ? 0 : 1;
}

}  // namespace aud_test

#define AUD_TEST(name)                                             \
  static void aud_test_##name();                                   \
  static aud_test::Registrar aud_registrar_##name(#name, __FILE__, \
                                                  aud_test_##name); \
  static void aud_test_##name()

#define AUD_CHECK(expression)                                   \
  do {                                                          \
    if (!(expression)) aud_test::fail(#expression, __FILE__, __LINE__); \
  } while (0)

// A check that reports `message` - what the run saw - instead of the
// expression.
#define AUD_CHECK_MSG(expression, message)                            \
  do {                                                                \
    if (!(expression)) aud_test::fail((message), __FILE__, __LINE__); \
  } while (0)

#define AUD_CHECK_NEAR(a, b, tolerance) \
  AUD_CHECK(aud_test::isNear((a), (b), (tolerance), __FILE__, __LINE__))

#endif  // AUD_TEST_HPP
