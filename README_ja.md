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

## SUTとは

SUT は **System Under Test** の略で、テスト対象を意味します。この例では、テスト対象クラスの名前を `SUT` としています。

## 解決したい問題と仕組み

通常の Mock では、同じオブジェクト内のメソッド呼び出しを差し替えるのは困難です。そこでテストビルド時だけ対象メソッドに `virtual` を差し込みます。すると `Process()` 内の `Calc()` 呼び出しが `SUTStub::Calc()` にディスパッチされ、本物の実装かスタブ値を選べます。たとえば `Process()` を本物、`Calc()` を `42` のスタブにすると、結果は `43` になります。本番の SUT ソースは変更しません。

## テスト対象

**src/SUT.h**

```cpp
#pragma once

class SUT {
 public:
  // 2 * xを返す。xが負の場合、std::invalid_argumentを送出する。
  int Calc(int x);
  // Calc(x) + 1を返す。Calcが例外を送出した場合は-1。内部でCalcを呼び出す。
  int Process(int x);

 protected:
  // 2 * vを返す。Calcから呼び出される。
  int Double(int v);

 private:
  // v + 1を返す。Processから呼び出される。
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
    return Increment(Calc(x));  // 内部呼び出し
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
// SUTスタブの宣言。--include SUTStub.h でテストに強制インクルードする。
// 本番ビルドではこのヘッダを使用しない。
//
// - SUT.h の Calc / Process に virtual を差し込むため、Process 内の Calc
//   などSUT内部の呼び出しが SUTStub にディスパッチされ、スタブ化できる。
//   test/SUTReal.cpp も同じ方法で、変更していない SUT.cpp をコンパイルする。
// - SUTStub はこれらのメソッドをオーバーライドする。useReal の場合は
//   SUT::Calc のようにクラス名を指定して、本物の実装を非仮想呼び出しする。
// - スタブメソッドの本体は test/SUTStub.cpp に記述する。
// - SUTStub は SUT を継承し、元のメソッド名を定義する。
// - 最後の #define で SUT を SUTStub に置き換えるため、テストコードは
//   常に SUT と書くだけでよく、実クラスを知る必要がない。
#include <cstdint>
#include <map>
#include <stdexcept>

// 下記マクロの影響を受けてはいけないヘッダは、マクロより前にインクルードする。

// テストビルド時だけSUTのメソッドをvirtualにし、Process内のCalc(x)など
// SUT内部の呼び出しがSUTStubにディスパッチされるようにする。
#define Calc virtual Calc
#define Process virtual Process
// テストコードとSUTStubからprotected / privateメンバにアクセスできるようにする。
#define protected public
#define private public
// このヘッダが再度読み込まれた場合に備え、既存の "#define SUT SUTStub" を解除する。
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

  // 戻り値型ごとの格納領域。型を増やす場合はメンバとStubTagも追加する。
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

// ここから先の "SUT" はスタブを指す。
#define SUT SUTStub
```

**test/SUTStub.cpp**

```cpp
// スタブメソッドの本体。useReal の場合は、SUTReal.cpp で別にコンパイルした
// 本物の実装へ処理を委譲する。
#include "SUTStub.h"

// ヘッダ末尾で "#define SUT SUTStub" が定義されるため、このファイルでは実クラス名を使う。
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
// 変更していない src/SUT.cpp をコンパイルする。SUTStub.h と同じく SUT.h に
// virtual を差し込むため、SUT内部の呼び出しは SUTStub を経由する。
// カバレッジ計測するのはこのオブジェクトだけ。
#define Calc virtual Calc
#define Process virtual Process
// テストコードとSUTStubからprotected / privateメンバにアクセスできるようにする。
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

  // 構造化束縛: pathはファイル名、dはそのファイルを解析したデータ。
  for (const auto& [path, d] : Dataset::LoadDirectory(dir)) {
    // ケース間でスタブ設定が混ざらないよう、ケースごとにSUTを作る。
    SUT sut;
    // ケースでスタブを指定しない限り、すべて本物の実装を使う。
    sut.SetUseReal(Method::Calc, true);
    sut.SetUseReal(Method::Process, true);
    if (d.contains("stub")) {
      // ... スタブ化するメソッドごとに SetUseReal(m, false) と SetStubReturn(m, ...) を設定
    }

    const std::string target = Str(d, "target");
    const int x = Int(d, "x");
    // targetで指定されたメソッドを引数xで呼び出すラムダ。
    // [&] は sut / target / x を参照キャプチャする。ラムダにすることで、
    // 通常実行と下の try/catch 内の実行で同じ呼び出しを使える。
    auto run = [&]() {
      if (target == "Calc") return sut.Calc(x);
      if (target == "Process") return sut.Process(x);
      // Double / Increment は本番では protected / private だが、
      // テストビルドではアクセス可能 (SUTStub.h を参照)。
      if (target == "Double") return sut.Double(x);  // protected
      return sut.Increment(x);                       // private
    };

    if (d.contains("throws")) {
      // run() が例外を送出することを CHECK する
    } else {
      // 通常ケース: 戻り値と "expected" の値を比較する。
      CHECK(path, run() == Int(d, "expected"));
    }
  }
}
```

`test/dataset` 内の各ファイルが1つのテストケースです。例: `process_calc_stubbed.yaml`

```yaml
target: Process
x: 5
stub:
  Calc: 42
expected: 43
```

## ビルド

```makefile
# SUT: SUTReal.cpp が virtual を差し込んで本物の SUT.cpp をコンパイルする。計測対象はこのオブジェクトだけ。
$(CXX) -std=c++17 $(CPPFLAGS) --coverage -c test/SUTReal.cpp -o build/SUTReal.o
# スタブメソッドの本体
$(CXX) -std=c++17 $(CPPFLAGS) -c test/SUTStub.cpp -o build/SUTStub.o

# テスト: テストコードとライブラリは計測しない。
$(CXX) -std=c++17 $(CPPFLAGS) --include SUTStub.h -c test/test_sut.cpp -o build/test_sut.o
$(CXX) --coverage build/test_sut.o build/SUTStub.o build/SUTReal.o libcppdatasetutil.a -o build/test_sut
```

実際の `Makefile` は [Makefile](Makefile) を参照してください。

```sh
git submodule update --init
make test       # ビルドしてテストを実行
make coverage   # gcovを実行。SUT.cppの行カバレッジが100%でない場合は失敗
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

文書バージョン: 1.4.0
