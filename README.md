English | [日本語](README_ja.md) | [Deutsch](README_de.md) | [Français](README_fr.md) | [Italiano](README_it.md) | [한국어](README_ko.md) | [简体中文](README_zh.md)

# Stubbing Internal Calls in C++ Without Changing the System Under Test

This article shows how to stub internal method calls without changing the **System Under Test (SUT)**.

- No changes to the SUT source or production `private` / `protected` access
- No `virtual` added to production code
- Internal self-calls can be stubbed
- Compatible with gcov coverage and data-driven tests

[Complete sample](https://github.com/fangface-hub/cpp_unittest_tips)

## What is the SUT?

SUT means **System Under Test**. The example calls the class `SUT`; in a real project it might be `OrderService`, `PacketParser`, or `UserManager`.

## The problem

Suppose `Process()` calls the non-virtual `Calc()` on the same object:

```cpp
class SUT {
 public:
  int Calc(int x);
  int Process(int x);
};
```

```text
Process()
 └─ Calc()  ← real implementation
```

With a conventional mock, `sut.Process(5)` cannot replace this non-virtual internal call. That prevents testing the real `Process` with only `Calc` stubbed.

## The technique

The test build injects `virtual` into selected methods, allowing internal calls to dispatch to `SUTStub`:

```text
Process()
 └─ virtual Calc()
      ↓
   SUTStub::Calc()
```

```cpp
using Method = SUT::Method;
SUT sut;
sut.SetUseReal(Method::Process, true);
sut.SetUseReal(Method::Calc, false);
sut.SetStubReturn(Method::Calc, 42);

sut.Process(5);
```

The real `Process` calls the stubbed `Calc`, which returns `42`; `Process` adds one and returns `43`.

| Aspect | Conventional mock framework | This technique |
| :-- | :-- | :-- |
| Production virtual methods | Often required | Not required |
| Dependency injection or interface extraction | Often required | Not required |
| Changes to SUT source | Sometimes required | Not required |
| Replacing internal self-calls | Difficult for non-virtual methods | Possible for methods made virtual in the test build |

## Code under test

**src/SUT.h**

```cpp
#pragma once

class SUT {
 public:
  // 2 * x. Throws std::invalid_argument if x is negative.
  int Calc(int x);
  // Calls Calc internally and returns Calc(x) + 1.
  // Returns -1 if Calc throws std::invalid_argument.
  int Process(int x);

 protected:
  // 2 * v. Used by Calc.
  int Double(int v);

 private:
  // v + 1. Used by Process.
  int Increment(int v);
};
```

**src/SUT.cpp**

```cpp
#include "SUT.h"

#include <stdexcept>

int SUT::Calc(int x) {
  if (x < 0) {
    throw std::invalid_argument("x must not be negative");
  }
  return Double(x);
}

int SUT::Process(int x) {
  try {
    return Increment(Calc(x));  // internal call
  } catch (const std::invalid_argument&) {
    return -1;
  }
}

int SUT::Double(int v) { return v * 2; }

int SUT::Increment(int v) { return v + 1; }
```
`Calc` has two paths (normal / negative input) and `Process`
has two (normal / exception). `Process` calls `Calc` internally.

## Test stub

> Stubs for this technique can be generated automatically with [CppStubGenerater](https://github.com/fangface-hub/CppStubGenerater).

`test/SUTStub.h` declares the stub, `test/SUTStub.cpp` holds its method bodies,
and `test/SUTReal.cpp` compiles the real SUT. The comments in the code explain
each step; the points to remember are below.

**test/SUTStub.h**

```cpp
#pragma once
// Declaration of the SUT stub, compiled into the test with --include SUTStub.h.
// The production build never uses this header.
//
//  - SUT.h is read with "virtual" injected into Calc / Process, so SUT's
//    internal calls (Calc inside Process) dispatch to SUTStub and can be
//    stubbed. test/SUTReal.cpp compiles the unmodified SUT.cpp the same way.
//  - SUTStub overrides them; with useReal it calls SUT::Calc (qualified, so
//    non-virtual) which is the real code.
//  - Stub method bodies live in test/SUTStub.cpp.
//  - SUTStub derives from SUT and defines the original names.
//  - The final #define turns "SUT" into SUTStub, so the test only ever writes
//    "SUT" and SUTStub is the only code that knows the real class.
#include <cstdint>
#include <map>
#include <stdexcept>

// Include everything that must not see the macros BEFORE the macros below.

// Make the SUT's methods virtual (test build only) so that calls inside the
// SUT, such as Calc(x) in Process, dispatch to SUTStub and can be stubbed.
#define Calc virtual Calc
#define Process virtual Process
// Expose protected / private members so the test (and SUTStub) can reach them.
#define protected public
#define private public
// Drop a leftover "#define SUT SUTStub" if this header is seen again.
#ifdef SUT
#undef SUT
#endif
#include "SUT.h"

#undef private
#undef protected
#undef Calc
#undef Process

class SUTStub : public SUT {
 public:
  enum class Method { Calc, Process };

  // One slot per return type; add members (and StubTag values) as needed.
  union StubValue {
    int i;
    StubValue() {}
    ~StubValue() {}
  };

  enum class StubTag { None, Int };

  struct StubConfig {
    // Use the real implementation when true.
    bool useReal = false;

    // Type of the value stored in value.
    StubTag tag = StubTag::None;

    // Stub return value.
    StubValue value;
  };

  // Stub configuration for each method.
  std::map<Method, StubConfig> configMap;

  // Choose whether a method uses its real implementation.
  void SetUseReal(Method m, bool use) { configMap[m].useReal = use; }

  // Set an int return value.
  void SetStubReturn(Method m, int v) {
    configMap[m].value.i = v;
    configMap[m].tag = StubTag::Int;
  }

  int Calc(int x) override;
  int Process(int x) override;
};

// From here on, "SUT" means the stub.
#define SUT SUTStub
```

**test/SUTStub.cpp**

```cpp
// Stub method bodies. useReal forwards to the real implementation, which is
// compiled separately in SUTReal.cpp.
#include "SUTStub.h"

// The header ends with "#define SUT SUTStub"; this file needs the real name.
#undef SUT

int SUTStub::Calc(int x) {
  auto& c = configMap[Method::Calc];

  // If useReal is true, call the real implementation; otherwise return the stub value.
  return c.useReal ? SUT::Calc(x) : c.value.i;
}

int SUTStub::Process(int x) {
  auto& c = configMap[Method::Process];

  // If useReal is true, call the real implementation; otherwise return the stub value.
  return c.useReal ? SUT::Process(x) : c.value.i;
}
```

**test/SUTReal.cpp**

```cpp
// Compiles the unmodified src/SUT.cpp. SUT.h is read with "virtual" injected
// (same as SUTStub.h) so SUT's internal calls go through SUTStub. Only this
// object is instrumented.
#define Calc virtual Calc
#define Process virtual Process
// Expose protected / private members so the test (and SUTStub) can reach them.
#define protected public
#define private public
#include "SUT.h"
#undef private
#undef protected
#undef Calc
#undef Process
#include "SUT.cpp"
```

- **Inject `virtual`.** `#define Calc virtual Calc` / `#define Process virtual Process`
  around `#include "SUT.h"` make the SUT's methods virtual in the test build
  only. Include every header that must not be affected (standard and library
  headers) **before** these macros. C++ forbids defining keywords such as
  `private` and `protected` as macros; this example depends on compiler extensions.
- **Compile the real SUT the same way.** The production build never uses
  `SUTStub.h`. `test/SUTReal.cpp` applies the same macros while reading
  `SUT.h` and then includes the unmodified `SUT.cpp`. The `Calc(x)` call
  inside `Process` is now a virtual call, so **the SUT's self-calls reach
  `SUTStub` and can be stubbed**.
- **Why `SUTReal.cpp` is separate from `SUTStub.cpp`.** Only `SUTReal.o` is
  built with `--coverage` and passed to `gcov`, so coverage covers just the
  SUT. Merging them (`#include "SUT.cpp"` in `SUTStub.cpp`) would mix the stub
  bodies into the report, or lose SUT coverage if `--coverage` were dropped.
- **Stub class.** `SUTStub` derives from `SUT` and overrides `Calc` /
  `Process` (bodies in `SUTStub.cpp`). If `useReal` is true it calls the real
  code with a qualified call, `SUT::Calc(x)` (non-virtual, so no
  recursion); otherwise it returns the configured stub value.
- **Return types.** To support more, add a member to `StubValue` (the union)
  and a value to `StubTag`, and update the configuration and stub read logic.
  One `configMap` manages different return types. This example records the tag
  but does not check it when reading a value.
- **`#define SUT SUTStub`** at the end of the header makes test code just
  write `SUT sut;` and get the stub. `SUTStub.cpp` undoes it with `#undef SUT`
  to name the real class.

## Test code

**test/test_sut.cpp** (excerpt; it does not `#include "SUTStub.h"`)

```cpp
int main(int argc, char** argv) {
  // Get the YAML test case directory, defaulting to test/dataset.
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
      // ... SetUseReal(m, false) and SetStubReturn(m, ...) per stubbed method
    }

    const std::string target = Str(d, "target");
    const int x = Int(d, "x");
    // Lambda that calls the method named by "target" with argument x.
    // [&] captures sut, target and x by reference. It is a lambda so the
    // same call can be run plainly or inside try/catch below.
    auto run = [&]() {
      if (target == "Calc") return sut.Calc(x);
      if (target == "Process") return sut.Process(x);
      // Double / Increment are protected / private in production; the test
      // build exposes them (see SUTStub.h).
      if (target == "Double") return sut.Double(x);  // protected
      return sut.Increment(x);                       // private
    };

    if (d.contains("throws")) {
      // Exception case example: target: Calc, x: -1, throws: true
      // CHECK that run() throws
    } else {
      // Normal case example: target: Calc, x: 3, expected: 6
      // Normal case: compare the return value with "expected".
      CHECK(path, run() == Int(d, "expected"));
    }
  }
}
```

Each YAML file in `test/dataset` is one test case. For example, `process_calc_stubbed.yaml` stubs the internal `Calc` call to return 42 and checks that `Process` returns 43:

```yaml
target: Process
x: 5
stub:
  Calc: 42
expected: 43
```

## Build

```makefile
# SUT: SUTReal.cpp compiles the real SUT.cpp with virtual injected; only this object is instrumented
$(CXX) -std=c++17 $(CPPFLAGS) --coverage -c test/SUTReal.cpp -o build/SUTReal.o
# Stub method bodies
$(CXX) -std=c++17 $(CPPFLAGS) -c test/SUTStub.cpp -o build/SUTStub.o

# Test: the test itself and the library are not measured
$(CXX) -std=c++17 $(CPPFLAGS) --include SUTStub.h -c test/test_sut.cpp -o build/test_sut.o
$(CXX) --coverage build/test_sut.o build/SUTStub.o build/SUTReal.o libcppdatasetutil.a -o build/test_sut
```

See the [Makefile](Makefile) for the real build.

```sh
git submodule update --init
make test       # build and run
make coverage   # gcov; fails unless line coverage of SUT.cpp is 100%
```

Requires g++ (C++17), make, and gcov. CppDatasetUtil (a submodule in
`third_party/CppDatasetUtil`) is used by the tests only.

## Behavior of internal calls

| Call | Result |
| :-- | :-- |
| `stub.Calc(five)`, Calc set to real | `SUT::Calc(five)` → 10 |
| `stub.Calc(five)`, Calc set to stub | the stub value |
| `stub.Process(five)`, Process set to stub | the stub value (100) |
| `stub.Process(five)`, Process real, Calc real | `SUT::Process` → `Calc` (virtual → `SUTStub::Calc` → real) → 11 |
| `stub.Process(five)`, Process real, Calc stubbed (42) | `SUT::Process` → `Calc` (virtual → `SUTStub::Calc` → stub) → 43 |

- The SUT's self-calls (`Process` → `Calc`) go through `SUTStub`, so they can
  be real or stubbed
- `virtual` exists only in the test build; `src/SUT.h` is unchanged

## Tips for reaching 100% coverage

- **Cover every path with tests that call the real method.** A stub only
  replaces the entry point the test sees. Cover the SUT's internal branches by
  calling the real method with different inputs. Here, the two paths of
`Calc` are covered with real `Calc` and non-negative / negative inputs, and the exception
branch of `Process` with real `Process` and a negative `x`.
- **Measure only the SUT.** Add `--coverage` only when compiling `SUT.cpp` and
  when linking. Including the test code or the library dilutes the number
  (`make coverage` judges `SUT.cpp` only).
- **Gate on line coverage.** gcov's branch coverage includes compiler-generated
  exception and `std::string` internals that tests cannot reach. Here branch
  coverage is 75.00% although every branch in the SUT is covered;
  `make coverage` prints it for reference only.
- **To test `protected` / `private` members directly**, define `#define protected public` / `#define private public` before `#include "SUT.h"` and `#undef` them afterwards (after the standard and library headers are included). `SUTStub.h` and `SUTReal.cpp` do this, so the test calls `stub.Double(21)` and `stub.Increment(41)` directly.

## Files

| File | Role |
| :-- | :-- |
| `src/SUT.h`, `src/SUT.cpp` | Code under test |
| `test/SUTStub.h` | Stub class declaration, `virtual` injection and `#define SUT SUTStub` |
| `test/SUTStub.cpp` | Stub method bodies (`SUTStub::Calc` / `Process`) |
| `test/SUTReal.cpp` | Compiles the unmodified `SUT.cpp` with `virtual` injected |
| `test/test_sut.cpp` | Test code |
| `test/dataset/*.yaml` | Test cases (input, stubs, expected result), one per file |
| `Makefile` | Build and coverage gate |
| `third_party/CppDatasetUtil` | Submodule (used by the tests only) |

---

## Summary

Only in the test build, this technique injects `virtual`, exposes `private` / `protected` members, and replaces `SUT` with `SUTStub`. The key benefit is routing self-calls such as `Process()` → `Calc()` to `SUTStub::Calc()` without changing the SUT. It can help when production code cannot be extensively changed and partial stubs are needed alongside high coverage.

---

Document version: 1.4.0
