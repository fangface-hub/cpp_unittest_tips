[English](README.md) | [日本語](README_ja.md) | Deutsch | [Français](README_fr.md) | [Italiano](README_it.md) | [한국어](README_ko.md) | [简体中文](README_zh.md)

# Techniken für den Entwurf von C++-Stubs

Know-how zum Stub-Entwurf, um in C++ eine Unit-Test-Abdeckung von 100 % zu erreichen.
Dieses Repository ist ein konkretes Beispiel der Technik, angewandt auf ein SUT,
das [CppDatasetUtil](https://github.com/fangface-hub/CppDatasetUtil) verwendet.

- Keine Änderungen am zu testenden Code (SUT)
- `virtual` und `private`/`protected` werden nur im Test-Build behandelt; die SUT-Quellen bleiben unberührt
- Der Testcode schreibt immer nur den Namen `SUT`; nur der Stub kennt die echte Klasse
- Jede Methode lässt sich einzeln zwischen echt und gestubbt umschalten

## Zu testender Code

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
`Calc` hat drei Pfade (Schlüssel fehlt / Ganzzahl / keine Ganzzahl) und `Process`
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

- **`virtual` einschleusen.** `#define Calc virtual Calc` / `#define Process virtual Process` um `#include "SUT.h"` machen die Methoden des SUT nur im Test-Build virtuell. Header, die nicht betroffen sein dürfen (Standard- und Bibliotheks-Header), werden **vor** diesen Makros eingebunden. Schlüsselwort-ähnliche Makros sind formal unspezifiziert; mit g++/clang++ funktioniert es in der Praxis.
- **Das echte SUT genauso kompilieren.** Der Produktions-Build nutzt `SUTStub.h` nie. `test/SUTReal.cpp` wendet beim Lesen von `SUT.h` dieselben Makros an und bindet dann das unveränderte `SUT.cpp` ein. Der Aufruf `Calc(data)` in `Process` ist nun ein virtueller Aufruf, **die Selbstaufrufe des SUT erreichen also `SUTStub` und können gestubbt werden**.
- **Stub-Klasse.** `SUTStub` erbt von `SUT` und überschreibt `Calc` / `Process` (Rümpfe in `SUTStub.cpp`). Ist `useReal` wahr, ruft sie den echten Code mit qualifiziertem Aufruf `SUT::Calc(data)` auf (nicht virtuell, keine Rekursion); sonst liefert sie den konfigurierten Stub-Wert.
- **Rückgabetypen.** Für weitere Typen ein Mitglied zu `StubValue` (der Union) und einen Wert zu `StubTag` hinzufügen. Eine `configMap` verwaltet Methoden mit unterschiedlichen Rückgabetypen.
- **`#define SUT SUTStub`** am Ende des Headers sorgt dafür, dass der Testcode nur `SUT sut;` schreibt und den Stub erhält. `SUTStub.cpp` hebt es mit `#undef SUT` auf, um die echte Klasse zu benennen.

## Testcode

**test/test_sut.cpp** (Auszug; er enthält kein `#include "SUTStub.h"`)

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

  // Echtes Process mit echtem Calc darin.
  stub.SetUseReal(Method::Process, true);
  CHECK(stub.Process(five) == 11);
  CHECK(stub.Process(text) == -1);  // exception branch

  // Stubbed Calc is used when called from the test.
  stub.SetUseReal(Method::Calc, false);
  stub.SetStubReturn(Method::Calc, 42);
  CHECK(stub.Calc(five) == 42);
  CHECK(stub.Process(five) == 43);  // Calc in Process ist ebenfalls gestubbt

  // protected / private members are reachable because SUTStub.h exposes them.
  CHECK(stub.Double(21) == 42);
  CHECK(stub.Increment(41) == 42);
}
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
Benötigt werden g++ (C++17), make und gcov. CppDatasetUtil liegt als Submodul
in `third_party/CppDatasetUtil`.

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
  Eingaben aufrufen. Hier werden die drei Pfade von `Calc` mit drei `Dataset`s
  und echtem `Calc` abgedeckt, der Ausnahmezweig von `Process` mit echtem
  `Process` und einem nicht ganzzahligen `x`.
- **Messen Sie nur das SUT.** Fügen Sie `--coverage` nur beim Kompilieren von
  `SUT.cpp` und beim Linken hinzu. Testcode oder Bibliothek verwässern die Zahl
  (`make coverage` beurteilt nur `SUT.cpp`).
- **Bewerten Sie die Zeilenabdeckung.** Die Zweigabdeckung von gcov enthält vom
  Compiler erzeugte Ausnahme- und `std::string`-Interna, die Tests nicht
  erreichen können. Hier beträgt die Zweigabdeckung 68,75 %, obwohl jeder
  `Dataset`-Zweig abgedeckt ist; `make coverage` gibt sie nur zur Information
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
| `Makefile` | Build und Abdeckungsprüfung |
| `third_party/CppDatasetUtil` | Submodul |

---

Dokumentversion: 1.1.0
