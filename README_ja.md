[English](README.md) | 日本語 | [Deutsch](README_de.md) | [Français](README_fr.md) | [Italiano](README_it.md) | [한국어](README_ko.md) | [简体中文](README_zh.md)

# C++ スタブ設計のテクニック

単体テストのカバレッジを 100% にするためのスタブ設計のノウハウです。
このリポジトリは、そのテクニックを SUT に適用した具体例です。
テストは [CppDatasetUtil](https://github.com/fangface-hub/CppDatasetUtil) で入力を作りますが、SUT 自体はこれに依存しません。
このテクニックのスタブは [CppStubGenerater](https://github.com/fangface-hub/CppStubGenerater)(Clang LibTooling ベース)で自動生成できます。

- テスト対象(SUT)のコードを一切変更しない
- `virtual` や `private` / `protected` はテストビルドでだけ扱い、SUT のソースは変更しない
- テストコードは `SUT` という名前だけを書く。実クラスを知っているのはスタブだけ
- メソッドごとに「本物」と「スタブ」を切り替えられる

## テスト対象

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
`Calc` は 2 経路(正常 / 負の入力)、`Process` は 2 経路(正常 / 例外)を持ちます。
`Process` は内部で `Calc` を呼びます。

## テストスタブ

`test/SUTStub.h` はスタブの宣言、`test/SUTStub.cpp` はそのメソッド本体、`test/SUTReal.cpp` は本物の SUT をコンパイルします。各手順はコード中のコメントに書いてあります。押さえるべき点は以下のとおりです。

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

- **`virtual` の差し込み**: `#include "SUT.h"` を `#define Calc virtual Calc` / `#define Process virtual Process` で挟み、テストビルドでだけ SUT のメソッドを仮想関数にします。影響させたくない標準ヘッダやライブラリのヘッダは、これらのマクロの**前**にインクルードします。キーワードのようなマクロは規格上は未規定ですが、g++/clang++ では実用上動作します。
- **本物の SUT も同じ方法でコンパイル**: 実ビルドは `SUTStub.h` を一切使いません。`test/SUTReal.cpp` が `SUT.h` を読むときに同じマクロを適用し、そのあと無修正の `SUT.cpp` をインクルードします。`Process` 内の `Calc(x)` は仮想呼び出しになるため、**SUT 内部の自己呼び出しも `SUTStub` に届き、スタブ化できます**。
- **`SUTReal.cpp` を `SUTStub.cpp` と分ける理由**: `--coverage` を付けて `gcov` に渡すのは `SUTReal.o` だけなので、カバレッジの対象が SUT だけになります。両者を統合する(`SUTStub.cpp` で `SUT.cpp` をインクルードする)と、スタブ本体がレポートに混ざります。`--coverage` を外せば、今度は SUT のカバレッジが取れなくなります。
- **スタブクラス**: `SUTStub` は `SUT` を継承して `Calc` / `Process` をオーバーライドします(本体は `SUTStub.cpp`)。`useReal` が真なら修飾呼び出し `SUT::Calc(x)`(非仮想なので再帰しない)で本物を呼び、偽なら設定済みのスタブ値を返します。
- **戻り値の型**: 増やすときは `StubValue`(union)にメンバーを、`StubTag` に値を足します。メソッドごとに戻り値型が違っても、`configMap` 1 つで管理できます。
- ヘッダ末尾の **`#define SUT SUTStub`** により、テストコードは `SUT sut;` と書くだけで実体がスタブになります。`SUTStub.cpp` は `#undef SUT` でこれを解除し、本物のクラス名を使います。

## テストコード

**test/test_sut.cpp**(抜粋。`#include "SUTStub.h"` は書かない)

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

## ビルド

```makefile
# SUT: SUTReal.cpp が virtual を差し込んで本物の SUT.cpp をコンパイルする。計測対象はこのオブジェクトだけ
$(CXX) -std=c++17 $(CPPFLAGS) --coverage -c test/SUTReal.cpp -o build/SUTReal.o
# スタブのメソッド本体
$(CXX) -std=c++17 $(CPPFLAGS) -c test/SUTStub.cpp -o build/SUTStub.o

# テスト: テスト自体とライブラリは計測しない
$(CXX) -std=c++17 $(CPPFLAGS) --include SUTStub.h -c test/test_sut.cpp -o build/test_sut.o
$(CXX) --coverage build/test_sut.o build/SUTStub.o build/SUTReal.o libcppdatasetutil.a -o build/test_sut
```

実際の `Makefile` は [Makefile](Makefile) を参照してください。

```sh
git submodule update --init
make test       # build and run
make coverage   # gcov; fails unless line coverage of SUT.cpp is 100%
```

g++(C++17)、make、gcov が必要です。CppDatasetUtil は `third_party/CppDatasetUtil` にサブモジュールとして置いてあり、テストだけが使います。

## 内部呼び出しの挙動

| 呼び出し | 結果 |
| :-- | :-- |
| `stub.Calc(five)`、Calc を本物に設定 | `SUT::Calc(five)` → 10 |
| `stub.Calc(five)`、Calc をスタブに設定 | スタブ値 |
| `stub.Process(five)`、Process をスタブに設定 | スタブ値(100) |
| `stub.Process(five)`、Process を本物、Calc を本物に設定 | `SUT::Process` → `Calc`(仮想 → `SUTStub::Calc` → 本物)→ 11 |
| `stub.Process(five)`、Process を本物、Calc をスタブ(42)に設定 | `SUT::Process` → `Calc`(仮想 → `SUTStub::Calc` → スタブ)→ 43 |

- SUT 内部の自己呼び出し(`Process` → `Calc`)は `SUTStub` を通るため、本物にもスタブにもできる
- `virtual` はテストビルドだけに存在し、`src/SUT.h` は変更しない

## カバレッジ 100% を達成するコツ

- **本物を呼ぶテストで全経路を通す**: スタブはテストから見える入口を差し替えるだけです。SUT 内部の分岐は、本物のメソッドに入力を変えて呼ぶことで網羅します。
  この例では `Calc` の 2 経路は `Calc` を本物にして非負・負の入力で、`Process` の例外分岐は `Process` を本物にして負の `x` を渡して通します。
- **計測対象を SUT だけにする**: `--coverage` は `SUT.cpp` のコンパイルとリンクにだけ付けます。テストコードやライブラリを混ぜると数値が薄まります(`make coverage` は `SUT.cpp` だけを判定します)。
- **判定は行カバレッジ**: gcov の分岐カバレッジには、コンパイラが生成する例外処理や `std::string` 内部の分岐が含まれ、テストからは通せないものがあります。この例では分岐は 75.00% ですが、SUT の分岐は全て通しており、`make coverage` は参考値として出力するだけです。
- **`protected` / `private` のメンバを直接テストしたいとき**: `#include "SUT.h"` の前に `#define protected public` / `#define private public` を置き、後で `#undef` します(標準ヘッダやライブラリのヘッダを先にインクルードしておくこと)。`SUTStub.h` と `SUTReal.cpp` がこれを行うので、テストは `stub.Double(21)` や `stub.Increment(41)` を直接呼べます。

## ファイル構成

| ファイル | 役割 |
| :-- | :-- |
| `src/SUT.h`, `src/SUT.cpp` | テスト対象 |
| `test/SUTStub.h` | スタブクラスの宣言、`virtual` の差し込み、`#define SUT SUTStub` |
| `test/SUTStub.cpp` | スタブのメソッド本体(`SUTStub::Calc` / `Process`) |
| `test/SUTReal.cpp` | `virtual` を差し込んで無修正の `SUT.cpp` をコンパイル |
| `test/test_sut.cpp` | テストコード |
| `test/dataset/*.yaml` | テストケース(入力・スタブ設定・期待値)。1 ファイル 1 ケース |
| `Makefile` | ビルドとカバレッジ判定 |
| `third_party/CppDatasetUtil` | サブモジュール(テスト専用) |

---

文書バージョン: 1.3.0
