[English](README.md) | [日本語](README_ja.md) | [Deutsch](README_de.md) | [Français](README_fr.md) | [Italiano](README_it.md) | 한국어 | [简体中文](README_zh.md)

# C++ 스텁 설계 기법

C++에서 단위 테스트 커버리지 100%를 달성하기 위한 스텁 설계 노하우입니다.
이 저장소는 SUT에 이 기법을 적용한 구체적인 예입니다.
테스트는 [CppDatasetUtil](https://github.com/fangface-hub/CppDatasetUtil)로 입력을 만들며, SUT 자체는 이에 의존하지 않습니다.
이 기법의 스텁은 [CppStubGenerater](https://github.com/fangface-hub/CppStubGenerater)(Clang LibTooling 기반)로 자동 생성할 수 있습니다.

- 테스트 대상 코드(SUT)를 전혀 수정하지 않음
- `virtual`과 `private` / `protected`는 테스트 빌드에서만 처리하며 SUT 소스는 수정하지 않음
- 테스트 코드는 `SUT`라는 이름만 사용하며, 실제 클래스를 아는 것은 스텁뿐임
- 메서드별로 실제 구현과 스텁을 전환할 수 있음

## 테스트 대상 코드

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
`Calc`에는 두 가지 경로(정상 / 음수 입력)가 있고 `Process`에는 두
가지 경로(정상 / 예외)가 있습니다. `Process`는 내부에서 `Calc`를 호출합니다.

## 테스트 스텁

`test/SUTStub.h`는 스텁을 선언하고, `test/SUTStub.cpp`는 메서드 본문을, `test/SUTReal.cpp`는 실제 SUT를 컴파일합니다. 각 단계는 코드 주석에 설명되어 있으며, 기억할 점은 아래와 같습니다.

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

- **`virtual` 주입**: `#include "SUT.h"`를 `#define Calc virtual Calc` / `#define Process virtual Process`로 감싸 테스트 빌드에서만 SUT의 메서드를 가상 함수로 만듭니다. 영향을 받으면 안 되는 헤더(표준·라이브러리 헤더)는 이 매크로들보다 **앞**에 인클루드합니다. 키워드처럼 보이는 매크로는 규격상 미규정이지만 g++/clang++에서는 실제로 동작합니다.
- **실제 SUT도 같은 방식으로 컴파일**: 실제 빌드는 `SUTStub.h`를 전혀 쓰지 않습니다. `test/SUTReal.cpp`가 `SUT.h`를 읽을 때 같은 매크로를 적용한 뒤 수정하지 않은 `SUT.cpp`를 인클루드합니다. `Process` 안의 `Calc(x)`는 가상 호출이 되므로 **SUT 내부의 자기 호출도 `SUTStub`에 도달해 스텁으로 바꿀 수 있습니다**.
- **스텁 클래스**: `SUTStub`은 `SUT`를 상속하고 `Calc` / `Process`를 오버라이드합니다(본문은 `SUTStub.cpp`). `useReal`이 참이면 한정 호출 `SUT::Calc(x)`(비가상이므로 재귀 없음)로 실제 코드를 호출하고, 거짓이면 설정된 스텁 값을 반환합니다.
- **반환 타입**: 늘리려면 `StubValue`(union)에 멤버를, `StubTag`에 값을 추가합니다. 메서드마다 반환 타입이 달라도 `configMap` 하나로 관리할 수 있습니다.
- 헤더 끝의 **`#define SUT SUTStub`** 덕분에 테스트 코드는 `SUT sut;`만 쓰면 실체가 스텁이 됩니다. `SUTStub.cpp`는 `#undef SUT`로 이를 해제하고 실제 클래스 이름을 사용합니다.

## 테스트 코드

**test/test_sut.cpp** (발췌, `#include "SUTStub.h"`는 쓰지 않음)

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
## 빌드

```makefile
# SUT: SUTReal.cpp가 virtual을 주입해 실제 SUT.cpp를 컴파일한다. 계측 대상은 이 오브젝트뿐
$(CXX) -std=c++17 $(CPPFLAGS) --coverage -c test/SUTReal.cpp -o build/SUTReal.o
# 스텁의 메서드 본문
$(CXX) -std=c++17 $(CPPFLAGS) -c test/SUTStub.cpp -o build/SUTStub.o

# Test: the test itself and the library are not measured
$(CXX) -std=c++17 $(CPPFLAGS) --include SUTStub.h -c test/test_sut.cpp -o build/test_sut.o
$(CXX) --coverage build/test_sut.o build/SUTStub.o build/SUTReal.o libcppdatasetutil.a -o build/test_sut
```
실제 빌드는 [Makefile](Makefile)을 참조하세요.

```sh
git submodule update --init
make test       # build and run
make coverage   # gcov; fails unless line coverage of SUT.cpp is 100%
```
g++(C++17), make, gcov가 필요합니다. CppDatasetUtil은
`third_party/CppDatasetUtil`에 서브모듈로 들어 있으며 테스트에서만 사용합니다.

## 내부 호출의 동작

| 호출 | 결과 |
| :-- | :-- |
| `stub.Calc(five)`, Calc를 실제로 설정 | `SUT::Calc(five)` → 10 |
| `stub.Calc(five)`, Calc를 스텁으로 설정 | 스텁 값 |
| `stub.Process(five)`, Process를 스텁으로 설정 | 스텁 값(100) |
| `stub.Process(five)`, Process 실제, Calc 실제로 설정 | `SUT::Process` → `Calc`(가상 → `SUTStub::Calc` → 실제) → 11 |
| `stub.Process(five)`, Process 실제, Calc 스텁(42)으로 설정 | `SUT::Process` → `Calc`(가상 → `SUTStub::Calc` → 스텁) → 43 |

- SUT 내부의 자기 호출(`Process` → `Calc`)은 `SUTStub`을 거치므로 실제로도 스텁으로도 할 수 있음
- `virtual`은 테스트 빌드에만 존재하며 `src/SUT.h`는 변경하지 않음

## 커버리지 100%를 달성하는 요령

- **실제 메서드를 호출하는 테스트로 모든 경로를 지나가게 하세요.** 스텁은
  테스트에서 보이는 진입점만 바꿔 줍니다. SUT 내부의 분기는 실제 메서드를
  다양한 입력으로 호출하여 커버합니다. 이 예에서는 `Calc`의 두 경로를 실제
`Calc`와 음수가 아닌 값 / 음수 입력으로, `Process`의 예외 분기를 실제 `Process`와
음수 `x`로 지나갑니다.
- **측정 대상을 SUT만으로 하세요.** `--coverage`는 `SUT.cpp`의 컴파일과
  링크에만 붙입니다. 테스트 코드나 라이브러리를 포함하면 수치가 희석됩니다
  (`make coverage`는 `SUT.cpp`만 판정합니다).
- **판정은 라인 커버리지로 하세요.** gcov의 분기 커버리지에는 컴파일러가
  생성한 예외 처리나 `std::string` 내부의 분기가 포함되어 있어 테스트로는 도달할
  수 없습니다. 이 예에서 분기 커버리지는 75.00%이지만 SUT의 분기는 모두
지나갔으며, `make coverage`는 참고용으로만 출력합니다.
- **`protected` / `private` 멤버를 직접 테스트하려면** `#include "SUT.h"` 앞에 `#define protected public` / `#define private public`을 두고 뒤에서 `#undef`합니다(표준·라이브러리 헤더를 먼저 인클루드한 뒤). `SUTStub.h`와 `SUTReal.cpp`가 이를 수행하므로 테스트는 `stub.Double(21)`과 `stub.Increment(41)`을 직접 호출합니다.

## 파일 구성

| 파일 | 역할 |
| :-- | :-- |
| `src/SUT.h`, `src/SUT.cpp` | 테스트 대상 |
| `test/SUTStub.h` | 스텁 클래스 선언, `virtual` 주입, `#define SUT SUTStub` |
| `test/SUTStub.cpp` | 스텁의 메서드 본문(`SUTStub::Calc` / `Process`) |
| `test/SUTReal.cpp` | `virtual`을 주입해 수정하지 않은 `SUT.cpp`를 컴파일 |
| `test/test_sut.cpp` | 테스트 코드 |
| `test/dataset/*.yaml` | 테스트 케이스(입력, 스텁 설정, 기대값). 파일당 1케이스 |
| `Makefile` | 빌드와 커버리지 판정 |
| `third_party/CppDatasetUtil` | 서브모듈(테스트 전용) |

---

문서 버전: 1.2.1
