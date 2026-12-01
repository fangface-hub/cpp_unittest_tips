English | [日本語](README_ja.md) | [Deutsch](README_de.md) | [Français](README_fr.md) | [Italiano](README_it.md) | [한국어](README_ko.md) | [简体中文](README_zh.md)

# C++ Stub Design Techniques

Know-how on stub design for reaching 100% unit-test coverage in C++.
This repository is a concrete example of the technique, applied to a SUT that
uses [CppDatasetUtil](https://github.com/fangface-hub/CppDatasetUtil).

- No changes to the code under test (SUT)
- `virtual` and `private`/`protected` are handled by the test build only; SUT sources are untouched
- Test code only ever writes the name `SUT`; only the stub knows the real class
- Each method can be switched individually between real and stubbed

## Code under test

**src/SUT.h**

```cpp
#pragma once
#include "cppdatasetutil.h"

class SUT {
 public:
  // 2 * data["x"]; 0 if "x" is absent. Throws std::invalid_argument if "x" is
  // not an integer.
  int Calc(const Dataset& data);
  // Calc(data) + 1; -1 if Calc throws. Calls Calc internally.
  int Process(const Dataset& data);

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

int SUT::Calc(const Dataset& data) {
  if (!data.contains("x")) {
    return 0;
  }
  const auto* x = cppdatasetutil::get_if<std::int64_t>(&data["x"].value());
  if (!x) {
    throw std::invalid_argument("x must be an integer");
  }
  return Double(static_cast<int>(*x));
}

int SUT::Process(const Dataset& data) {
  try {
    return Increment(Calc(data));  // internal call
  } catch (const std::invalid_argument&) {
    return -1;
  }
}

int SUT::Double(int v) { return v * 2; }

int SUT::Increment(int v) { return v + 1; }
```
`Calc` has three paths (key absent / integer / not an integer) and `Process`
has two (normal / exception). `Process` calls `Calc` internally.

## Test stub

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
#include "cppdatasetutil.h"

// Make the SUT's methods virtual (test build only) so that calls inside the
// SUT, such as Calc(data) in Process, dispatch to SUTStub and can be stubbed.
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
    bool useReal = false;
    StubTag tag = StubTag::None;
    StubValue value;
  };

  std::map<Method, StubConfig> configMap;

  void SetUseReal(Method m, bool use) { configMap[m].useReal = use; }

  void SetStubReturn(Method m, int v) {
    configMap[m].value.i = v;
    configMap[m].tag = StubTag::Int;
  }

  int Calc(const Dataset& data) override;
  int Process(const Dataset& data) override;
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

int SUTStub::Calc(const Dataset& data) {
  auto& c = configMap[Method::Calc];
  return c.useReal ? SUT::Calc(data) : c.value.i;
}

int SUTStub::Process(const Dataset& data) {
  auto& c = configMap[Method::Process];
  return c.useReal ? SUT::Process(data) : c.value.i;
}
```

**test/SUTReal.cpp**

```cpp
// Compiles the unmodified src/SUT.cpp. SUT.h is read with "virtual" injected
// (same as SUTStub.h) so SUT's internal calls go through SUTStub. Only this
// object is instrumented.
#include "cppdatasetutil.h"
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
  headers) **before** these macros. Keyword-like macros are formally
  unspecified territory; it works in practice with g++/clang++.
- **Compile the real SUT the same way.** The production build never uses
  `SUTStub.h`. `test/SUTReal.cpp` applies the same macros while reading
  `SUT.h` and then includes the unmodified `SUT.cpp`. The `Calc(data)` call
  inside `Process` is now a virtual call, so **the SUT's self-calls reach
  `SUTStub` and can be stubbed**.
- **Why `SUTReal.cpp` is separate from `SUTStub.cpp`.** Only `SUTReal.o` is
  built with `--coverage` and passed to `gcov`, so coverage covers just the
  SUT. Merging them (`#include "SUT.cpp"` in `SUTStub.cpp`) would mix the stub
  bodies into the report, or lose SUT coverage if `--coverage` were dropped.
- **Stub class.** `SUTStub` derives from `SUT` and overrides `Calc` /
  `Process` (bodies in `SUTStub.cpp`). If `useReal` is true it calls the real
  code with a qualified call, `SUT::Calc(data)` (non-virtual, so no
  recursion); otherwise it returns the configured stub value.
- **Return types.** To support more, add a member to `StubValue` (the union)
  and a value to `StubTag`. One `configMap` manages methods with different
  return types.
- **`#define SUT SUTStub`** at the end of the header makes test code just
  write `SUT sut;` and get the stub. `SUTStub.cpp` undoes it with `#undef SUT`
  to name the real class.

## Test code

**test/test_sut.cpp** (excerpt; it does not `#include "SUTStub.h"`)

```cpp
int main() {
  SUT stub;
  using Method = SUT::Method;

  Dataset empty;                // Calc: "x" absent
  Dataset five;
  five["x"] = 5;                // Calc: integer
  Dataset text;
  text["x"] = "five";           // Calc: not an integer

  // Real Calc covers all three paths.
  stub.SetUseReal(Method::Calc, true);
  CHECK(stub.Calc(empty) == 0);
  CHECK(stub.Calc(five) == 10);
  CHECK_THROWS(stub.Calc(text));

  // Stubbed Process.
  stub.SetStubReturn(Method::Process, 100);
  CHECK(stub.Process(five) == 100);

  // Real Process with real Calc inside.
  stub.SetUseReal(Method::Process, true);
  CHECK(stub.Process(five) == 11);
  CHECK(stub.Process(text) == -1);  // exception branch

  // Stubbed Calc is used when called from the test.
  stub.SetUseReal(Method::Calc, false);
  stub.SetStubReturn(Method::Calc, 42);
  CHECK(stub.Calc(five) == 42);
  CHECK(stub.Process(five) == 43);  // Calc inside Process is stubbed too

  // protected / private members are reachable because SUTStub.h exposes them.
  CHECK(stub.Double(21) == 42);
  CHECK(stub.Increment(41) == 42);
}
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

Requires g++ (C++17), make, and gcov. CppDatasetUtil is a submodule in
`third_party/CppDatasetUtil`.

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
  calling the real method with different inputs. Here, the three paths of
  `Calc` are covered with three `Dataset`s and real `Calc`, and the exception
  branch of `Process` with real `Process` and a non-integer `x`.
- **Measure only the SUT.** Add `--coverage` only when compiling `SUT.cpp` and
  when linking. Including the test code or the library dilutes the number
  (`make coverage` judges `SUT.cpp` only).
- **Gate on line coverage.** gcov's branch coverage includes compiler-generated
  exception and `std::string` internals that tests cannot reach. Here branch
  coverage is 68.75% although every `Dataset` branch is covered;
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
| `Makefile` | Build and coverage gate |
| `third_party/CppDatasetUtil` | Submodule |

---

Document version: 1.1.1
