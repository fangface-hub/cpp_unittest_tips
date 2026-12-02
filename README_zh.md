[English](README.md) | [日本語](README_ja.md) | [Deutsch](README_de.md) | [Français](README_fr.md) | [Italiano](README_it.md) | [한국어](README_ko.md) | 简体中文

# C++ 桩（Stub）设计技巧

在 C++ 中让单元测试覆盖率达到 100% 的桩设计经验。
本仓库是该技巧的具体示例，应用于一个 SUT。
测试使用 [CppDatasetUtil](https://github.com/fangface-hub/CppDatasetUtil) 构造输入，SUT 本身不依赖它。
该技巧的桩可以用 [CppStubGenerater](https://github.com/fangface-hub/CppStubGenerater)（基于 Clang LibTooling）自动生成。

- 完全不修改被测代码（SUT）
- `virtual` 以及 `private` / `protected` 仅在测试构建中处理，SUT 源码不变
- 测试代码只写 `SUT` 这个名字，只有桩知道真正的类
- 可以按方法逐个在真实实现和桩之间切换

## 被测代码

**src/SUT.h**

```cpp
#pragma once

class SUT {
 public:
  // 2 * x. Throws std::invalid_argument if x is negative.
  int Calc(int x);
  // Calc(x) + 1; -1 if Calc throws. Calls Calc internally.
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
`Calc` 有两条路径（正常 / 负数输入），`Process` 有两条路径（正常 /
异常）。`Process` 在内部调用 `Calc`。

## 测试桩

`test/SUTStub.h` 声明桩，`test/SUTStub.cpp` 包含其方法实现，`test/SUTReal.cpp` 编译真实的 SUT。每一步都在代码注释中说明，要点如下。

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
  return c.useReal ? SUT::Calc(x) : c.value.i;
}

int SUTStub::Process(int x) {
  auto& c = configMap[Method::Process];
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

- **注入 `virtual`**：用 `#define Calc virtual Calc` / `#define Process virtual Process` 包住 `#include "SUT.h"`，仅在测试构建中让 SUT 的方法成为虚函数。不能受影响的头文件（标准库和第三方库头文件）要在这些宏**之前**包含。类关键字的宏在标准中属未规定行为，但在 g++/clang++ 上实际可用。
- **用同样方式编译真实的 SUT**：正式构建完全不使用 `SUTStub.h`。`test/SUTReal.cpp` 在读取 `SUT.h` 时应用同样的宏，然后包含未修改的 `SUT.cpp`。`Process` 中的 `Calc(x)` 变为虚调用，因此 **SUT 内部的自调用也会到达 `SUTStub`，可以被桩替换**。
- **桩类**：`SUTStub` 继承 `SUT` 并重写 `Calc` / `Process`（实现在 `SUTStub.cpp`）。`useReal` 为真时用限定调用 `SUT::Calc(x)`（非虚，不会递归）调用真实代码；否则返回已设置的桩值。
- **返回类型**：要支持更多类型，在 `StubValue`（union）中加成员，在 `StubTag` 中加值。返回类型不同的方法也可由一个 `configMap` 统一管理。
- 头文件末尾的 **`#define SUT SUTStub`** 让测试代码只需写 `SUT sut;` 就得到桩。`SUTStub.cpp` 用 `#undef SUT` 取消它，以便使用真实的类名。

## 测试代码

**test/test_sut.cpp**（节选，不写 `#include "SUTStub.h"`）

```cpp
int main(int argc, char** argv) {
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
      // CHECK that run() throws
    } else {
      // Normal case: compare the return value with "expected".
      CHECK(path, run() == Int(d, "expected"));
    }
  }
}
```

Each file in `test/dataset` is one case, for example `process_calc_stubbed.yaml`:

```yaml
target: Process
x: 5
stub:
  Calc: 42
expected: 43
```
## 构建

```makefile
# SUT: SUTReal.cpp 注入 virtual 后编译真实的 SUT.cpp，只有该目标文件被插桩
$(CXX) -std=c++17 $(CPPFLAGS) --coverage -c test/SUTReal.cpp -o build/SUTReal.o
# 桩的方法实现
$(CXX) -std=c++17 $(CPPFLAGS) -c test/SUTStub.cpp -o build/SUTStub.o

# Test: the test itself and the library are not measured
$(CXX) -std=c++17 $(CPPFLAGS) --include SUTStub.h -c test/test_sut.cpp -o build/test_sut.o
$(CXX) --coverage build/test_sut.o build/SUTStub.o build/SUTReal.o libcppdatasetutil.a -o build/test_sut
```
实际的构建请参见 [Makefile](Makefile)。

```sh
git submodule update --init
make test       # build and run
make coverage   # gcov; fails unless line coverage of SUT.cpp is 100%
```
需要 g++（C++17）、make 和 gcov。CppDatasetUtil 作为子模块位于
`third_party/CppDatasetUtil`，仅供测试使用。

## 内部调用的行为

| 调用 | 结果 |
| :-- | :-- |
| `stub.Calc(five)`，Calc 设为真实 | `SUT::Calc(five)` → 10 |
| `stub.Calc(five)`，Calc 设为桩 | 桩值 |
| `stub.Process(five)`，Process 设为桩 | 桩值（100） |
| `stub.Process(five)`，Process 设为真实，Calc 设为真实 | `SUT::Process` → `Calc`（虚 → `SUTStub::Calc` → 真实）→ 11 |
| `stub.Process(five)`，Process 设为真实，Calc 设为桩（42） | `SUT::Process` → `Calc`（虚 → `SUTStub::Calc` → 桩）→ 43 |

- SUT 内部的自调用（`Process` → `Calc`）会经过 `SUTStub`，因此可真实也可为桩
- `virtual` 只存在于测试构建，`src/SUT.h` 不变

## 达到 100% 覆盖率的要点

- **用调用真实方法的测试覆盖所有路径。** 桩只替换测试所见的入口。SUT 内部的
  分支要通过用不同输入调用真实方法来覆盖。本例中，`Calc` 的两条路径通过真实
`Calc` 加非负 / 负数输入覆盖，`Process` 的异常分支通过真实 `Process` 加负数
`x` 覆盖。
- **只测量 SUT。** `--coverage` 只加在 `SUT.cpp` 的编译和链接上。混入测试代码或
  库会稀释数值（`make coverage` 只判定 `SUT.cpp`）。
- **以行覆盖率作为判定标准。** gcov 的分支覆盖率包含编译器生成的异常处理和
  `std::string` 内部分支，测试无法到达。本例的分支覆盖率为 75.00%，但
SUT 的分支已全部覆盖；`make coverage` 仅将其作为参考输出。
- **要直接测试 `protected` / `private` 成员**，在 `#include "SUT.h"` 之前写 `#define protected public` / `#define private public`，之后用 `#undef` 取消（需先包含标准库和第三方库头文件）。`SUTStub.h` 和 `SUTReal.cpp` 已这样做，因此测试可直接调用 `stub.Double(21)` 和 `stub.Increment(41)`。

## 文件结构

| 文件 | 作用 |
| :-- | :-- |
| `src/SUT.h`, `src/SUT.cpp` | 被测代码 |
| `test/SUTStub.h` | 桩类声明、`virtual` 注入和 `#define SUT SUTStub` |
| `test/SUTStub.cpp` | 桩的方法实现（`SUTStub::Calc` / `Process`） |
| `test/SUTReal.cpp` | 注入 `virtual` 后编译未修改的 `SUT.cpp` |
| `test/test_sut.cpp` | 测试代码 |
| `test/dataset/*.yaml` | 测试用例（输入、桩设置、期望结果），每个文件一个 |
| `Makefile` | 构建和覆盖率判定 |
| `third_party/CppDatasetUtil` | 子模块（仅测试使用） |

---

文档版本: 1.3.0
