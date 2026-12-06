[English](README.md) | [日本語](README_ja.md) | [Deutsch](README_de.md) | [Français](README_fr.md) | [Italiano](README_it.md) | [한국어](README_ko.md) | 简体中文

# 不修改被测对象，在 C++ 中替换内部调用的桩技术

本文介绍如何不修改**被测对象（SUT: System Under Test）**，就能将内部方法调用替换为桩。

- 不修改 SUT 源码及生产代码中的 `private` / `protected`
- 不向生产代码添加 `virtual`
- 可以替换 SUT 内部的自调用
- 可以与 gcov 覆盖率测量和数据驱动测试结合

[完整示例](https://github.com/fangface-hub/cpp_unittest_tips)

## 什么是 SUT

SUT 是 **System Under Test** 的缩写，指被测对象。示例中的类名为 `SUT`；在实际项目中可以是 `OrderService`、`PacketParser` 或 `UserManager`。

## 要解决的问题

假设 `Process()` 调用同一对象的非虚方法 `Calc()`：

```cpp
class SUT {
 public:
  int Calc(int x);
  int Process(int x);
};
```

```text
Process()
 └─ Calc()  ← 真实实现
```

传统 Mock 无法在执行 `sut.Process(5)` 时替换这一非虚内部调用，因此无法在使用真实 `Process` 的同时只替换 `Calc`。

## 技术原理

仅在测试构建时为选定方法注入 `virtual`，使内部调用分派到 `SUTStub`：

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

真实的 `Process` 调用 `Calc` 的桩并得到 `42`，然后加一并返回 `43`。

| 项目 | 传统 Mock 框架 | 本技巧 |
| :-- | :-- | :-- |
| 生产代码中的虚方法 | 通常需要 | 不需要 |
| 依赖注入或接口提取 | 通常需要 | 不需要 |
| 修改 SUT 源码 | 有时需要 | 不需要 |
| 替换内部自调用 | 非虚方法难以替换 | 测试中虚拟化的方法可以替换 |

## 被测代码

**src/SUT.h**

```cpp
#pragma once

class SUT {
 public:
  // 返回 2 * x。若 x 为负数，则抛出 std::invalid_argument。
  int Calc(int x);
  // 内部调用 Calc 并返回 Calc(x) + 1。
  // 若 Calc 抛出 std::invalid_argument，则返回 -1。
  int Process(int x);

 protected:
  // 返回 2 * v。由 Calc 调用。
  int Double(int v);

 private:
  // 返回 v + 1。由 Process 调用。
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
    return Increment(Calc(x));  // 内部调用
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

> 该技巧的桩可以通过 [CppStubGenerater](https://github.com/fangface-hub/CppStubGenerater) 自动生成。

`test/SUTStub.h` 声明桩，`test/SUTStub.cpp` 包含其方法实现，`test/SUTReal.cpp` 编译真实的 SUT。每一步都在代码注释中说明，要点如下。

**test/SUTStub.h**

```cpp
#pragma once
// SUT 桩类声明，通过 --include SUTStub.h 强制包含到测试中。
// 生产构建不会使用此头文件。
//
// - 读取 SUT.h 时为 Calc / Process 注入 virtual，使 SUT 内部调用（例如
//   Process 中的 Calc）分派到 SUTStub，从而可以替换为桩。
//   test/SUTReal.cpp 也用相同方式编译未修改的 SUT.cpp。
// - SUTStub 重写这些方法；useReal 为真时，通过 SUT::Calc 这样的限定调用
//   执行真实实现（非虚调用）。
// - 桩方法的实现位于 test/SUTStub.cpp。
// - SUTStub 继承 SUT，并定义原有的方法名。
// - 末尾的 #define 将 SUT 替换为 SUTStub，因此测试始终只写 SUT，
//   只有桩类需要知道真实类名。
#include <cstdint>
#include <map>
#include <stdexcept>

// 不应受下方宏影响的头文件，必须在宏定义之前包含。

// 仅在测试构建中将 SUT 方法变为 virtual，使 Process 中的 Calc(x) 等内部
// 调用分派到 SUTStub，从而可以使用桩。
#define Calc virtual Calc
#define Process virtual Process
// 将 protected / private 成员开放给测试代码和 SUTStub。
#define protected public
#define private public
// 若再次包含此头文件，则先取消已有的 "#define SUT SUTStub"。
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

  // 每种返回类型一个存储槽；需要时添加成员及对应的 StubTag 值。
  union StubValue {
    int i;
    StubValue() {}
    ~StubValue() {}
  };

  enum class StubTag { None, Int };

  struct StubConfig {
    // 为 true 时调用真实实现。
    bool useReal = false;

    // 存储在 value 中的值的类型。
    StubTag tag = StubTag::None;

    // 桩的返回值。
    StubValue value;
  };

  // 各方法的桩配置。
  std::map<Method, StubConfig> configMap;

  // 设置指定方法是否使用真实实现。
  void SetUseReal(Method m, bool use) { configMap[m].useReal = use; }

  // 设置 int 类型的返回值。
  void SetStubReturn(Method m, int v) {
    configMap[m].value.i = v;
    configMap[m].tag = StubTag::Int;
  }

  int Calc(int x) override;
  int Process(int x) override;
};

// 从此处开始，"SUT" 表示桩类。
#define SUT SUTStub
```

**test/SUTStub.cpp**

```cpp
// 桩方法实现。useReal 为真时，将调用转交给在 SUTReal.cpp 中单独编译的真实实现。
#include "SUTStub.h"

// 头文件末尾定义了 "#define SUT SUTStub"；本文件需要使用真实类名。
#undef SUT

int SUTStub::Calc(int x) {
  auto& c = configMap[Method::Calc];

  // useReal 为真时调用真实实现，否则返回配置的桩值。
  return c.useReal ? SUT::Calc(x) : c.value.i;
}

int SUTStub::Process(int x) {
  auto& c = configMap[Method::Process];

  // useReal 为真时调用真实实现，否则返回配置的桩值。
  return c.useReal ? SUT::Process(x) : c.value.i;
}
```

**test/SUTReal.cpp**

```cpp
// 编译未修改的 src/SUT.cpp。与 SUTStub.h 一样，在读取 SUT.h 时注入
// virtual，使 SUT 内部调用经过 SUTStub。只有此目标文件进行覆盖率插桩。
#define Calc virtual Calc
#define Process virtual Process
// 将 protected / private 成员开放给测试代码和 SUTStub。
#define protected public
#define private public
#include "SUT.h"
#undef private
#undef protected
#undef Calc
#undef Process
#include "SUT.cpp"
```

- **注入 `virtual`**：用 `#define Calc virtual Calc` / `#define Process virtual Process` 包住 `#include "SUT.h"`，仅在测试构建中让 SUT 的方法成为虚函数。不能受影响的头文件要在这些宏**之前**包含。C++ 禁止将 `private`、`protected` 等关键字用作宏名；此示例依赖编译器扩展。
- **用同样方式编译真实的 SUT**：正式构建完全不使用 `SUTStub.h`。`test/SUTReal.cpp` 在读取 `SUT.h` 时应用同样的宏，然后包含未修改的 `SUT.cpp`。`Process` 中的 `Calc(x)` 变为虚调用，因此 **SUT 内部的自调用也会到达 `SUTStub`，可以被桩替换**。
- **为什么单独编译 `SUTReal.cpp`**：只有 `SUTReal.o` 使用 `--coverage` 编译并传给 gcov。若将桩和 SUT 合并到一个目标文件，报告中会混入桩方法；若不插桩，则无法测量 SUT。
- **桩类**：`SUTStub` 继承 `SUT` 并重写 `Calc` / `Process`（实现在 `SUTStub.cpp`）。`useReal` 为真时用限定调用 `SUT::Calc(x)`（非虚，不会递归）调用真实代码；否则返回已设置的桩值。
- **返回类型**：要支持更多类型，在 `StubValue` 中加成员，在 `StubTag` 中加值，并相应修改配置和桩的读取逻辑。不同返回类型可由一个 `configMap` 管理。本例记录类型标签，但读取时不验证。
- 头文件末尾的 **`#define SUT SUTStub`** 让测试代码只需写 `SUT sut;` 就得到桩。`SUTStub.cpp` 用 `#undef SUT` 取消它，以便使用真实的类名。

## 测试代码

**test/test_sut.cpp**（节选，不写 `#include "SUTStub.h"`）

```cpp
int main(int argc, char** argv) {
  // 选择 YAML 测试用例目录，默认使用 test/dataset。
  const std::string dir = argc > 1 ? argv[1] : "test/dataset";
  using Method = SUT::Method;

  // 结构化绑定：path 是文件名，d 是解析后的文件内容。
  for (const auto& [path, d] : Dataset::LoadDirectory(dir)) {
    // 每个用例创建新的 SUT，避免桩配置在用例间相互影响。
    SUT sut;
    // 默认调用真实实现，除非当前用例明确配置了桩。
    sut.SetUseReal(Method::Calc, true);
    sut.SetUseReal(Method::Process, true);
    if (d.contains("stub")) {
      // ... 对每个桩方法设置 SetUseReal(m, false) 和 SetStubReturn(m, ...)
    }

    const std::string target = Str(d, "target");
    const int x = Int(d, "x");
    // 使用参数 x 调用 "target" 指定的方法。
    // [&] 按引用捕获 sut、target 和 x。用 lambda 可以在普通执行和下方
    // try/catch 中复用同一段调用代码。
    auto run = [&]() {
      if (target == "Calc") return sut.Calc(x);
      if (target == "Process") return sut.Process(x);
      // Double / Increment 在生产代码中为 protected / private；测试构建中
      // 会开放访问权限（参见 SUTStub.h）。
      if (target == "Double") return sut.Double(x);  // protected
      return sut.Increment(x);                       // private
    };

    if (d.contains("throws")) {
      // 异常用例示例：target: Calc, x: -1, throws: true
      // 使用 CHECK 验证 run() 会抛出异常。
    } else {
      // 普通用例示例：target: Calc, x: 3, expected: 6
      // 普通用例：将返回值与 "expected" 比较。
      CHECK(path, run() == Int(d, "expected"));
    }
  }
}
```

`test/dataset` 中每个 YAML 文件对应一个测试用例。例如，`process_calc_stubbed.yaml` 将内部 `Calc` 调用的桩值设为 42，并验证 `Process` 返回 43：

```yaml
target: Process
x: 5
stub:
  Calc: 42
expected: 43
```
## 构建

```makefile
# SUT：SUTReal.cpp 注入 virtual 后编译真实的 SUT.cpp，只有该目标文件被插桩。
$(CXX) -std=c++17 $(CPPFLAGS) --coverage -c test/SUTReal.cpp -o build/SUTReal.o
# 桩方法实现
$(CXX) -std=c++17 $(CPPFLAGS) -c test/SUTStub.cpp -o build/SUTStub.o

# 测试：测试代码和库不进行覆盖率统计。
$(CXX) -std=c++17 $(CPPFLAGS) --include SUTStub.h -c test/test_sut.cpp -o build/test_sut.o
$(CXX) --coverage build/test_sut.o build/SUTStub.o build/SUTReal.o libcppdatasetutil.a -o build/test_sut
```
实际的构建请参见 [Makefile](Makefile)。

```sh
git submodule update --init
make test       # 构建并运行测试
make coverage   # 运行 gcov；若 SUT.cpp 的行覆盖率未达到 100% 则失败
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

## 总结

本技巧仅在测试构建中注入 `virtual`、开放 `private` / `protected` 成员并将 `SUT` 替换为 `SUTStub`。其特点是不修改 SUT，也能将 `Process()` → `Calc()` 等自调用转发到 `SUTStub::Calc()`。当生产代码难以大幅修改，又需要高覆盖率和部分桩时，此方法很有用。

---

文档版本: 1.4.0
