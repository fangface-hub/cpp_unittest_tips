[English](README.md) | [日本語](README_ja.md) | Deutsch | [Français](README_fr.md) | [Italiano](README_it.md) | [한국어](README_ko.md) | [简体中文](README_zh.md)

# Techniken für den Entwurf von C++-Stubs

Know-how zum Stub-Entwurf, um in C++ eine Unit-Test-Abdeckung von 100 % zu erreichen.
Dieses Repository ist ein konkretes Beispiel der Technik, angewandt auf ein SUT.
Die Tests erzeugen ihre Eingaben mit [CppDatasetUtil](https://github.com/fangface-hub/CppDatasetUtil); das SUT selbst hängt nicht davon ab.
Stubs für diese Technik lassen sich mit [CppStubGenerater](https://github.com/fangface-hub/CppStubGenerater) (auf Clang LibTooling basierend) automatisch erzeugen.

- Keine Änderungen am zu testenden Code (SUT)
- `virtual` und `private`/`protected` werden nur im Test-Build behandelt; die SUT-Quellen bleiben unberührt
- Der Testcode schreibt immer nur den Namen `SUT`; nur der Stub kennt die echte Klasse
- Jede Methode lässt sich einzeln zwischen echt und gestubbt umschalten

## Zu testender Code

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
`Calc` hat zwei Pfade (normal / negative Eingabe) und `Process`
zwei (normal / Ausnahme). `Process` ruft intern `Calc` auf.

## Test-Stub

`test/SUTStub.h` deklariert den Stub, `test/SUTStub.cpp` enthält dessen Methodenrümpfe und `test/SUTReal.cpp` kompiliert das echte SUT. Die Kommentare im Code erklären jeden Schritt; die wichtigsten Punkte stehen unten.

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

- **`virtual` einschleusen.** `#define Calc virtual Calc` / `#define Process virtual Process` um `#include "SUT.h"` machen die Methoden des SUT nur im Test-Build virtuell. Header, die nicht betroffen sein dürfen (Standard- und Bibliotheks-Header), werden **vor** diesen Makros eingebunden. Schlüsselwort-ähnliche Makros sind formal unspezifiziert; mit g++/clang++ funktioniert es in der Praxis.
- **Das echte SUT genauso kompilieren.** Der Produktions-Build nutzt `SUTStub.h` nie. `test/SUTReal.cpp` wendet beim Lesen von `SUT.h` dieselben Makros an und bindet dann das unveränderte `SUT.cpp` ein. Der Aufruf `Calc(x)` in `Process` ist nun ein virtueller Aufruf, **die Selbstaufrufe des SUT erreichen also `SUTStub` und können gestubbt werden**.
- **Stub-Klasse.** `SUTStub` erbt von `SUT` und überschreibt `Calc` / `Process` (Rümpfe in `SUTStub.cpp`). Ist `useReal` wahr, ruft sie den echten Code mit qualifiziertem Aufruf `SUT::Calc(x)` auf (nicht virtuell, keine Rekursion); sonst liefert sie den konfigurierten Stub-Wert.
- **Rückgabetypen.** Für weitere Typen ein Mitglied zu `StubValue` (der Union) und einen Wert zu `StubTag` hinzufügen. Eine `configMap` verwaltet Methoden mit unterschiedlichen Rückgabetypen.
- **`#define SUT SUTStub`** am Ende des Headers sorgt dafür, dass der Testcode nur `SUT sut;` schreibt und den Stub erhält. `SUTStub.cpp` hebt es mit `#undef SUT` auf, um die echte Klasse zu benennen.

## Testcode

**test/test_sut.cpp** (Auszug; er enthält kein `#include "SUTStub.h"`)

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
## Build

```makefile
# SUT: SUTReal.cpp kompiliert das echte SUT.cpp mit eingeschleustem virtual; nur dieses Objekt wird instrumentiert
$(CXX) -std=c++17 $(CPPFLAGS) --coverage -c test/SUTReal.cpp -o build/SUTReal.o
# Methodenrümpfe des Stubs
$(CXX) -std=c++17 $(CPPFLAGS) -c test/SUTStub.cpp -o build/SUTStub.o

# Test: the test itself and the library are not measured
$(CXX) -std=c++17 $(CPPFLAGS) --include SUTStub.h -c test/test_sut.cpp -o build/test_sut.o
$(CXX) --coverage build/test_sut.o build/SUTStub.o build/SUTReal.o libcppdatasetutil.a -o build/test_sut
```
Den tatsächlichen Build finden Sie im [Makefile](Makefile).

```sh
git submodule update --init
make test       # build and run
make coverage   # gcov; fails unless line coverage of SUT.cpp is 100%
```
Benötigt werden g++ (C++17), make und gcov. CppDatasetUtil (Submodul in
`third_party/CppDatasetUtil`) wird nur von den Tests verwendet.

## Verhalten interner Aufrufe

| Aufruf | Ergebnis |
| :-- | :-- |
| `stub.Calc(five)`, Calc auf echt gesetzt | `SUT::Calc(five)` → 10 |
| `stub.Calc(five)`, Calc auf Stub gesetzt | der Stub-Wert |
| `stub.Process(five)`, Process auf Stub gesetzt | der Stub-Wert (100) |
| `stub.Process(five)`, Process echt, Calc echt | `SUT::Process` → `Calc` (virtuell → `SUTStub::Calc` → echt) → 11 |
| `stub.Process(five)`, Process echt, Calc als Stub (42) | `SUT::Process` → `Calc` (virtuell → `SUTStub::Calc` → Stub) → 43 |

- Die Selbstaufrufe des SUT (`Process` → `Calc`) laufen über `SUTStub` und können echt oder gestubbt sein
- `virtual` existiert nur im Test-Build; `src/SUT.h` bleibt unverändert

## Tipps für 100 % Abdeckung

- **Decken Sie jeden Pfad mit Tests ab, die die echte Methode aufrufen.** Ein
  Stub ersetzt nur den Einstiegspunkt, den der Test sieht. Die internen Zweige
  des SUT decken Sie ab, indem Sie die echte Methode mit unterschiedlichen
  Eingaben aufrufen. Hier werden die zwei Pfade von `Calc` mit echtem `Calc`
und nicht negativer / negativer Eingabe abgedeckt, der Ausnahmezweig von `Process` mit echtem
`Process` und einem negativen `x`.
- **Messen Sie nur das SUT.** Fügen Sie `--coverage` nur beim Kompilieren von
  `SUT.cpp` und beim Linken hinzu. Testcode oder Bibliothek verwässern die Zahl
  (`make coverage` beurteilt nur `SUT.cpp`).
- **Bewerten Sie die Zeilenabdeckung.** Die Zweigabdeckung von gcov enthält vom
  Compiler erzeugte Ausnahme- und `std::string`-Interna, die Tests nicht
  erreichen können. Hier beträgt die Zweigabdeckung 75,00 %, obwohl jeder
Zweig des SUT abgedeckt ist; `make coverage` gibt sie nur zur Information
  aus.
- **Um `protected`-/`private`-Member direkt zu testen**, definieren Sie vor `#include "SUT.h"` `#define protected public` / `#define private public` und heben Sie sie danach mit `#undef` auf (nachdem Standard- und Bibliotheks-Header eingebunden wurden). `SUTStub.h` und `SUTReal.cpp` tun das, sodass der Test `stub.Double(21)` und `stub.Increment(41)` direkt aufruft.

## Dateien

| Datei | Rolle |
| :-- | :-- |
| `src/SUT.h`, `src/SUT.cpp` | Zu testender Code |
| `test/SUTStub.h` | Deklaration der Stub-Klasse, `virtual`-Einschleusung und `#define SUT SUTStub` |
| `test/SUTStub.cpp` | Methodenrümpfe des Stubs (`SUTStub::Calc` / `Process`) |
| `test/SUTReal.cpp` | Kompiliert das unveränderte `SUT.cpp` mit eingeschleustem `virtual` |
| `test/test_sut.cpp` | Testcode |
| `test/dataset/*.yaml` | Testfälle (Eingabe, Stubs, erwartetes Ergebnis), einer pro Datei |
| `Makefile` | Build und Abdeckungsprüfung |
| `third_party/CppDatasetUtil` | Submodul (nur für Tests) |

---

Dokumentversion: 1.3.0
