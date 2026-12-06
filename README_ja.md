[English](README.md) | 日本語 | [Deutsch](README_de.md) | [Français](README_fr.md) | [Italiano](README_it.md) | [한국어](README_ko.md) | [简体中文](README_zh.md)

# テスト対象(SUT)を変更せずに内部呼び出しまでスタブ化する C++ テクニック

この記事では、**テスト対象(SUT: System Under Test)** を変更せずに、
内部メソッド呼び出しまでスタブ化する方法を紹介します。

本手法には次の特徴があります。

- SUT のソースコードを変更しない
- `virtual` を本番コードに追加しない
- `private` / `protected` を本番コードで変更しない
- SUT 内部の自己呼び出しもスタブ化できる
- gcov による SUT のカバレッジ計測と両立できる
- データ駆動テストと組み合わせやすい

[サンプルコード一式](https://github.com/fangface-hub/cpp_unittest_tips)

---

## SUT とは

SUT は **System Under Test** の略で、テスト対象を意味します。

この記事では説明を簡単にするため、テスト対象クラス名を `SUT` としています。
実際のプロジェクトでは `OrderService`、`PacketParser`、`UserManager` などのクラスに読み替えてください。

---

## 解決したい問題

たとえば次のようなコードがあるとします。

```cpp
class SUT {
 public:
  int Calc(int x);
  int Process(int x);
};
```

`Process()` が SUT 内部で `Calc()` を呼び出すものとします。

```text
Process()
 └─ Calc()
```

このような非仮想メソッドの呼び出しは、一般的な Mock フレームワークでは差し替えられません。例えば `sut.Process(5)` を実行すると、内部の `Calc(x)` は本物の実装を呼び出します。

```text
Process()
 └─ Calc()  ← 本物
```

そのため、`Process` は本物、`Calc` だけスタブにするテストができません。

---

## このテクニックの考え方

本手法では、テストビルド時だけ対象メソッドへ `virtual` を差し込みます。

```text
Process()
 └─ virtual Calc()
      ↓
   SUTStub::Calc()
```

これにより、SUT 内部の自己呼び出しもスタブを経由するようになります。例えば次のように設定します。

```cpp
using Method = SUT::Method;
SUT sut;
sut.SetUseReal(Method::Process, true);
sut.SetUseReal(Method::Calc, false);
sut.SetStubReturn(Method::Calc, 42);

sut.Process(5);
```

`SUT::Process()` が `Calc()` を仮想呼び出しし、`SUTStub::Calc()` が `42` を返します。その後 `Process()` が 1 を加えるため、結果は `43` です。つまり `Process` は本物、`Calc` はスタブという部分スタブが可能になります。

一般的な Mock フレームワークでは、仮想メソッドや依存性注入(DI)を用意することが多くあります。本手法は SUT のソースコードを変更せず、テストビルド時のみ `virtual` を差し込むことで、仮想呼び出しを差し替えます。

| 項目 | 一般的な Mock フレームワーク | 本手法 |
| :-- | :-- | :-- |
| 本番コードに virtual メソッドが必要 | 必要なことが多い | 不要 |
| DI やインターフェース抽出 | 必要になることが多い | 不要 |
| SUT のソースコード変更 | 必要になることがある | 不要 |
| SUT 内部の自己呼び出しの差し替え | 非仮想メソッドでは困難 | 対象を仮想化して可能 |

## テスト対象

**src/SUT.h**

```cpp
#pragma once

class SUT {
 public:
  // 2 * xを返す。xが負の場合、std::invalid_argumentを送出する。
  int Calc(int x);
  // 内部で Calc を呼び出し、Calc(x) + 1を返す。
  // Calcが std::invalid_argument を送出した場合は-1を返す。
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

> このテクニックのスタブは [CppStubGenerater](https://github.com/fangface-hub/CppStubGenerater) で自動生成できます。

`test/SUTStub.h` はスタブの宣言、`test/SUTStub.cpp` はそのメソッド本体、`test/SUTReal.cpp` は本物の SUT をコンパイルします。各手順はコード中のコメントに書いてあります。押さえるべき点は以下のとおりです。

**test/SUTStub.h**

```cpp
#pragma once

// テスト時に --include SUTStub.h で強制インクルードされる SUT スタブの宣言。
// 本番ビルドではこのヘッダは使用されない。
//
// - SUT.h を読み込む際に Calc / Process に virtual を注入する。
//   これにより、Process() 内から呼ばれる Calc() のような SUT 内部呼び出しも
//   仮想関数ディスパッチとなり、SUTStub でスタブ化できる。
//   test/SUTReal.cpp は同じ手法で無変更の SUT.cpp をコンパイルする。
//
// - SUTStub はこれらのメソッドをオーバーライドする。
//   useReal=true の場合は、SUT::Calc() をクラス名修飾で呼び出すため
//   仮想呼び出しにはならず、実装本体（本物のコード）が実行される。
//
// - スタブメソッドの実装は test/SUTStub.cpp に記述する。
//
// - SUTStub は SUT を継承し、元のメソッド名をそのまま定義する。
//
// - 最後の #define により、以降の "SUT" は "SUTStub" に置換される。
//   テストコード側は常に "SUT" を使用し、実クラス名を知る必要がない。

#include <cstdint>
#include <map>
#include <stdexcept>

// 下記マクロの影響を受けてはいけないヘッダは、
// ここより前でインクルードしておく。

// テストビルド時のみ SUT のメソッドを virtual 化する。
// Process() 内から Calc() を呼んだ場合も SUTStub にディスパッチされ、
// スタブ化できるようになる。
#define Calc virtual Calc
#define Process virtual Process

// protected / private メンバへテストコードおよび
// SUTStub からアクセスできるようにする。
#define protected public
#define private public

// 既存の "#define SUT SUTStub" を解除する。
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
  enum class Method {
    Calc,
    Process
  };

  // 戻り値型ごとの格納領域。
  // 新しい戻り値型を扱う場合はメンバと StubTag を追加する。
  union StubValue {
    int i;

    StubValue() {}
    ~StubValue() {}
  };

  enum class StubTag {
    None,
    Int
  };

  struct StubConfig {
    // true の場合は実装本体を呼び出す
    bool useReal = false;

    // value に格納されている値の型
    StubTag tag = StubTag::None;

    // スタブ戻り値
    StubValue value;
  };

  // メソッドごとのスタブ設定
  std::map<Method, StubConfig> configMap;

  // 指定メソッドで実装本体を使用するか設定
  void SetUseReal(Method m, bool use) {
    configMap[m].useReal = use;
  }

  // int 型の戻り値を設定
  void SetStubReturn(Method m, int v) {
    configMap[m].value.i = v;
    configMap[m].tag = StubTag::Int;
  }

  int Calc(int x) override;
  int Process(int x) override;
};

// 以降は "SUT" が "SUTStub" を意味する。
#define SUT SUTStub
```

**test/SUTStub.cpp**

```cpp
// スタブメソッドの実装。
// useReal=true の場合は、SUTReal.cpp 側で別途コンパイルされた
// 実装本体へ処理を委譲する。
#include "SUTStub.h"

// SUTStub.h の最後で "#define SUT SUTStub" が定義されている。
// このソースでは実クラス名 SUT を参照したいため解除する。
#undef SUT

int SUTStub::Calc(int x) {
  auto& c = configMap[Method::Calc];

  // useReal=true: 実装本体 SUT::Calc() を呼び出す
  // useReal=false: 設定済みのスタブ値を返す
  return c.useReal ? SUT::Calc(x) : c.value.i;
}

int SUTStub::Process(int x) {
  auto& c = configMap[Method::Process];

  // useReal=true: 実装本体 SUT::Process() を呼び出す
  // useReal=false: 設定済みのスタブ値を返す
  return c.useReal ? SUT::Process(x) : c.value.i;
}
```

**test/SUTReal.cpp**

```cpp
// テスト用の SUT 実装生成ファイル。
//
// src/SUT.cpp は一切変更せず、そのままビルドする。
// ただし SUT.h 読み込み時に Calc() / Process() を virtual 化することで、
// SUT 内部のメソッド呼び出しも仮想ディスパッチ経由となる。
//
// これにより、Process() 内から Calc() を呼び出した場合でも
// SUTStub のオーバーライド実装へ到達し、スタブ化できる。
//
// 本番コードは変更されず、このオブジェクトファイルのみが
// テスト向けに計測・スタブ化された SUT となる。

// テスト時のみ対象メソッドを virtual 化する。
#define Calc virtual Calc
#define Process virtual Process

// テストコードおよび SUTStub から内部状態へアクセスできるようにする。
#define protected public
#define private public

#include "SUT.h"

#undef private
#undef protected
#undef Calc
#undef Process

// 実装本体をそのままコンパイルする。
// SUT.h は上記マクロ適用済みのため、生成されるコードは
// 仮想ディスパッチ対応版となる。
#include "SUT.cpp"
```

- **`virtual` の差し込み**: `#include "SUT.h"` を `#define Calc virtual Calc` / `#define Process virtual Process` で挟み、テストビルドでだけ SUT のメソッドを仮想関数にします。影響させたくない標準ヘッダやライブラリのヘッダは、これらのマクロの**前**にインクルードします。`private` / `protected` のような C++ のキーワードをマクロ名にすることは規格で禁止されており、この例はコンパイラの拡張に依存します。
- **本物の SUT も同じ方法でコンパイル**: 実ビルドは `SUTStub.h` を一切使いません。`test/SUTReal.cpp` が `SUT.h` を読むときに同じマクロを適用し、そのあと無修正の `SUT.cpp` をインクルードします。`Process` 内の `Calc(x)` は仮想呼び出しになるため、**SUT 内部の自己呼び出しも `SUTStub` に届き、スタブ化できます**。
- **`SUTReal.cpp` を `SUTStub.cpp` と分ける理由**: `--coverage` を付けて `gcov` に渡すのは `SUTReal.o` だけなので、カバレッジの対象が SUT だけになります。両者を統合する(`SUTStub.cpp` で `SUT.cpp` をインクルードする)と、スタブ本体がレポートに混ざります。`--coverage` を外せば、今度は SUT のカバレッジが取れなくなります。
- **スタブクラス**: `SUTStub` は `SUT` を継承して `Calc` / `Process` をオーバーライドします(本体は `SUTStub.cpp`)。`useReal` が真なら修飾呼び出し `SUT::Calc(x)`(非仮想なので再帰しない)で本物を呼び、偽なら設定済みのスタブ値を返します。
- **戻り値の型**: 増やすときは `StubValue`(union)にメンバーを、`StubTag` に値を足し、設定処理と各スタブの読み出し処理も対応させます。メソッドごとに戻り値型が違っても、`configMap` 1 つで管理できます。例の `StubTag` は型を記録するだけで、読み出し時の型検証は行いません。
- ヘッダ末尾の **`#define SUT SUTStub`** により、テストコードは `SUT sut;` と書くだけで実体がスタブになります。`SUTStub.cpp` は `#undef SUT` でこれを解除し、本物のクラス名を使います。

## テストコード

**test/test_sut.cpp**(抜粋。`#include "SUTStub.h"` は書かない)

```cpp
int main(int argc, char** argv) {
  // テストケース(YAML)が格納されたディレクトリを取得する。
  // 引数未指定時は test/dataset を使用する。
  const std::string dir = argc > 1 ? argv[1] : "test/dataset";

  using Method = SUT::Method;

  // ディレクトリ内のすべてのテストケースを実行する。
  // path : テストケースファイル名
  // d    : パース済みデータ
  for (const auto& [path, d] : Dataset::LoadDirectory(dir)) {

    // ケースごとに新しい SUT を生成する。
    // 前のケースのスタブ設定が混入しないようにするため。
    SUT sut;

    // デフォルトではすべて実装本体を実行する。
    // 必要なケースのみ YAML の "stub" 設定で上書きする。
    sut.SetUseReal(Method::Calc, true);
    sut.SetUseReal(Method::Process, true);

    if (d.contains("stub")) {
      // スタブ指定を適用する。
      //
      // SetUseReal(method, false)
      // SetStubReturn(method, value)
      //
      // を対象メソッドごとに設定する。
    }

    const std::string target = Str(d, "target");
    const int x = Int(d, "x");

    // target に指定されたメソッドを実行する。
    //
    // ラムダにしているのは、
    //   - 通常実行
    //   - 例外発生チェック
    // の両方で同じ呼び出しコードを再利用するため。
    //
    // [&] は sut / target / x を参照キャプチャする。
    auto run = [&]() {
      if (target == "Calc")
        return sut.Calc(x);

      if (target == "Process")
        return sut.Process(x);

      // 本来は protected / private のメソッドだが、
      // テストビルドでは SUTStub.h のマクロにより
      // public としてアクセス可能になっている。
      if (target == "Double")
        return sut.Double(x);

      return sut.Increment(x);
    };

    if (d.contains("throws")) {

      // 例外発生を期待するケース。
      // run() が例外を送出することを確認する。
      //
      // 例:
      // target: Calc
      // x: -1
      // throws: true

    } else {

      // 通常ケース。
      // 実行結果と expected の値を比較する。
      //
      // 例:
      // target: Calc
      // x: 3
      // expected: 6
      CHECK(path, run() == Int(d, "expected"));
    }
  }
}
```

`test/dataset` 配下の各 YAML ファイルが 1 テストケースです。

例えば `process_calc_stubbed.yaml` は、内部で呼ばれる `Calc` を 42 にスタブ化し、`Process` の戻り値が 43 になることを確認します。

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

## まとめ

本手法ではテストビルド時のみ

- `virtual` の差し込み
- `private` / `protected` の公開
- `SUT` → `SUTStub` の置換

を行うことで、SUT を変更せずに内部呼び出しまでスタブ化できます。

特に `Process()` → `Calc()` のような自己呼び出しを `SUTStub::Calc()` へ誘導できる点が最大の特徴です。

既存コードを大きく改修できないプロジェクトや、高いカバレッジを維持しながら部分スタブを行いたい場合に有効です。

---

文書バージョン: 1.4.0
