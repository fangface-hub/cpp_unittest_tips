#include <iostream>
#include <string>

#include "cppdatasetutil.h"

static int g_failures = 0;

// CppDatasetUtil is test-only: each file in test/dataset is one test case.
static int Int(const Dataset& d, const char* key) {
  return static_cast<int>(
      *cppdatasetutil::get_if<std::int64_t>(&d[key].value()));
}

static std::string Str(const Dataset& d, const char* key) {
  return *cppdatasetutil::get_if<std::string>(&d[key].value());
}

#define CHECK(path, cond)                                           \
  do {                                                              \
    if (!(cond)) {                                                  \
      ++g_failures;                                                 \
      std::cerr << (path) << ": " << __LINE__ << ": " #cond "\n";   \
    }                                                               \
  } while (0)

int main(int argc, char** argv) {
  const std::string dir = argc > 1 ? argv[1] : "test/dataset";
  using Method = SUT::Method;

  for (const auto& [path, d] : Dataset::LoadDirectory(dir)) {
    SUT sut;
    // Everything is real unless the case stubs it.
    sut.SetUseReal(Method::Calc, true);
    sut.SetUseReal(Method::Process, true);
    if (d.contains("stub")) {
      const Dataset& stubs = d["stub"];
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
    auto run = [&]() {
      if (target == "Calc") return sut.Calc(x);
      if (target == "Process") return sut.Process(x);
      if (target == "Double") return sut.Double(x);  // protected
      return sut.Increment(x);                       // private
    };

    if (d.contains("throws")) {
      bool thrown = false;
      try {
        run();
      } catch (const std::exception&) {
        thrown = true;
      }
      CHECK(path, thrown);
    } else {
      CHECK(path, run() == Int(d, "expected"));
    }
  }

  std::cout << (g_failures ? "FAILED\n" : "OK\n");
  return g_failures ? 1 : 0;
}
