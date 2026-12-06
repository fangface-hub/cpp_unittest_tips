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

## 工作原理

SUT 是 **System Under Test** 的缩写，指被测试的类。通常，传统 Mock 无法替换同一对象中一个方法对另一个方法的内部调用。因此，本技巧只在测试构建时为选定的 SUT 方法注入 `virtual`。这样，`Process()` 内部调用 `Calc()` 时会分派到 `SUTStub::Calc()`，测试可以选择真实实现或配置的桩值。例如，若 `Calc()` 的桩返回 `42`，真实的 `Process()` 将返回 `43`。生产环境中的 SUT 源码保持不变。

## 被测代码

**src/SUT.h**

```cpp
#pragma once

class SUT {
 public:
  // 返回 2 * x。若 x 为负数，则抛出 std::invalid_argument。
  int Calc(int x);
  // 返回 Calc(x) + 1；若 Calc 抛出异常，则返回 -1。
  // 内部会调用 Calc。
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
  return c.useReal ? SUT::Calc(x) : c.value.i;
}

int SUTStub::Process(int x) {
  auto& c = configMap[Method::Process];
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
      // 使用 CHECK 验证 run() 会抛出异常。
    } else {
      // 普通用例：将返回值与 "expected" 比较。
      CHECK(path, run() == Int(d, "expected"));
    }
  }
}
```

`test/dataset` 中的每个文件对应一个测试用例，例如 `process_calc_stubbed.yaml`：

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

文档版本: 1.4.0
