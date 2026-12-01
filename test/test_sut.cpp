// Data-driven test runner.
//
// Each YAML file in test/dataset describes ONE test case, for example:
//   target: Calc        # which SUT method to call
//   x: 5                # argument
//   stub:               # (optional) methods to replace with a fixed return value
//     Calc: 42
//   expected: 42        # expected return value ...
//   throws: true        # ... or: the call is expected to throw
//
// "SUT" below is really SUTStub (see SUTStub.h), so stubbing and access to
// protected/private members work without touching the production code.
#include <iostream>
#include <string>

#include "cppdatasetutil.h"

static int g_failures = 0;  // number of failed checks; decides the exit code

// CppDatasetUtil is test-only: each file in test/dataset is one test case.
//
// d[key] looks up a YAML entry and .value() yields a variant holding its
// value. get_if<T> returns a pointer to the contained T (or nullptr when the
// type differs), so the leading "*" reads the value. YAML integers are stored
// as std::int64_t, hence the static_cast down to int.
static int Int(const Dataset& d, const char* key) {
  return static_cast<int>(
      *cppdatasetutil::get_if<std::int64_t>(&d[key].value()));
}

// Same as Int(), for string entries.
static std::string Str(const Dataset& d, const char* key) {
  return *cppdatasetutil::get_if<std::string>(&d[key].value());
}

// Records a failure (and prints file name, line, and the failed condition)
// instead of aborting, so every dataset file is run even if one fails.
// - do { ... } while (0) makes the macro behave like a single statement.
// - #cond turns the condition's source text into a string literal.
#define CHECK(path, cond)                                           \
  do {                                                              \
    if (!(cond)) {                                                  \
      ++g_failures;                                                 \
      std::cerr << (path) << ": " << __LINE__ << ": " #cond "\n";   \
    }                                                               \
  } while (0)

int main(int argc, char** argv) {
  // Dataset directory can be overridden by the first command-line argument.
  const std::string dir = argc > 1 ? argv[1] : "test/dataset";
  using Method = SUT::Method;

  // Structured binding: path = file name, d = parsed contents of that file.
  for (const auto& [path, d] : Dataset::LoadDirectory(dir)) {
    // A fresh SUT per case so stub settings never leak between cases.
    SUT sut;
    // Everything is real unless the case stubs it.
    sut.SetUseReal(Method::Calc, true);
    sut.SetUseReal(Method::Process, true);
    if (d.contains("stub")) {
      const Dataset& stubs = d["stub"];
      // Check each stubbable method; if the YAML names it, switch it from
      // the real implementation to a fixed return value.
      for (auto m : {Method::Calc, Method::Process}) {
        const char* name = m == Method::Calc ? "Calc" : "Process";
        if (stubs.contains(name)) {
          sut.SetUseReal(m, false);
          sut.SetStubReturn(m, Int(stubs, name));
        }
      }
    }

    const std::string target = Str(d, "target");
    const int x = Int(d, "x");
    // Lambda that calls the method named by "target" with argument x.
    // [&] captures sut, target and x by reference. It is a lambda so the
    // same call can be run either plainly or inside try/catch below.
    // All branches return int, so the lambda's return type is int.
    auto run = [&]() {
      if (target == "Calc") return sut.Calc(x);
      if (target == "Process") return sut.Process(x);
      // Double / Increment are protected / private in production; the test
      // build exposes them (see SUTStub.h).
      if (target == "Double") return sut.Double(x);  // protected
      return sut.Increment(x);                       // private
    };

    if (d.contains("throws")) {
      // Expected-exception case: pass only if run() throws.
      bool thrown = false;
      try {
        run();
      } catch (const std::exception&) {
        thrown = true;
      }
      CHECK(path, thrown);
    } else {
      // Normal case: compare the return value with "expected".
      CHECK(path, run() == Int(d, "expected"));
    }
  }

  std::cout << (g_failures ? "FAILED\n" : "OK\n");
  return g_failures ? 1 : 0;
}
