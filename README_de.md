[English](README.md) | [日本語](README_ja.md) | Deutsch | [Français](README_fr.md) | [Italiano](README_it.md) | [한국어](README_ko.md) | [简体中文](README_zh.md)

# Interne Aufrufe in C++ stubben, ohne das Testobjekt zu ändern

Dieser Artikel zeigt, wie interne Methodenaufrufe gestubbt werden, ohne das **System Under Test (SUT)** zu ändern.

- Keine Änderung am SUT-Quellcode oder an `private` / `protected` in der Produktion
- Kein `virtual` im Produktionscode erforderlich
- Interne Selbstaufrufe lassen sich stubben
- Mit gcov-Abdeckungsmessung und datengesteuerten Tests kombinierbar

[Vollständiges Beispiel](https://github.com/fangface-hub/cpp_unittest_tips)

## Was ist das SUT?

SUT bedeutet **System Under Test**, also das Testobjekt. Im Beispiel heißt die Klasse `SUT`; in einem Projekt könnte sie `OrderService`, `PacketParser` oder `UserManager` heißen.

## Das Problem

Angenommen, `Process()` ruft auf demselben Objekt die nicht virtuelle Methode `Calc()` auf:

```cpp
class SUT {
 public:
  int Calc(int x);
  int Process(int x);
};
```

```text
Process()
 └─ Calc()  ← echte Implementierung
```

Ein herkömmliches Mock kann diesen nicht virtuellen internen Aufruf bei `sut.Process(5)` nicht ersetzen. So lässt sich `Process` nicht mit ausschließlich gestubbtem `Calc` testen.

## Die Technik

Der Test-Build fügt ausgewählten Methoden `virtual` hinzu. Interne Aufrufe können dadurch an `SUTStub` weitergeleitet werden:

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

Das echte `Process` ruft das gestubbte `Calc` auf, das `42` liefert. `Process` addiert eins und gibt `43` zurück.

| Merkmal | Herkömmliches Mock-Framework | Diese Technik |
| :-- | :-- | :-- |
| Virtuelle Methoden im Produktionscode | Häufig erforderlich | Nicht erforderlich |
| Dependency Injection oder Interface-Extraktion | Häufig erforderlich | Nicht erforderlich |
| Änderung am SUT-Quellcode | Manchmal erforderlich | Nicht erforderlich |
| Interne Selbstaufrufe ersetzen | Bei nicht virtuellen Methoden schwierig | Für im Test virtualisierte Methoden möglich |

## Zu testender Code

**src/SUT.h**

```cpp
#pragma once

class SUT {
 public:
  // Gibt 2 * x zurück. Wirft std::invalid_argument, wenn x negativ ist.
  int Calc(int x);
  // Ruft Calc intern auf und gibt Calc(x) + 1 zurück.
  // Gibt -1 zurück, wenn Calc std::invalid_argument auslöst.
  int Process(int x);

 protected:
  // Gibt 2 * v zurück. Wird von Calc aufgerufen.
  int Double(int v);

 private:
  // Gibt v + 1 zurück. Wird von Process aufgerufen.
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
    return Increment(Calc(x));  // Interner Aufruf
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

> Stubs für diese Technik können mit [CppStubGenerater](https://github.com/fangface-hub/CppStubGenerater) automatisch erzeugt werden.

`test/SUTStub.h` deklariert den Stub, `test/SUTStub.cpp` enthält dessen Methodenrümpfe und `test/SUTReal.cpp` kompiliert das echte SUT. Die Kommentare im Code erklären jeden Schritt; die wichtigsten Punkte stehen unten.

**test/SUTStub.h**

```cpp
#pragma once
// Deklaration des SUT-Stubs; wird mit --include SUTStub.h in den Test eingebunden.
// Im Produktions-Build wird dieser Header nie verwendet.
//
// - Beim Einlesen von SUT.h wird Calc / Process virtual gemacht. Dadurch werden
//   interne SUT-Aufrufe (Calc in Process) an SUTStub weitergeleitet und können
//   gestubbt werden. test/SUTReal.cpp kompiliert das unveränderte SUT.cpp ebenso.
// - SUTStub überschreibt diese Methoden. Bei useReal ruft es mit SUT::Calc
//   (qualifiziert, also nicht virtuell) den echten Code auf.
// - Die Stub-Methoden stehen in test/SUTStub.cpp.
// - SUTStub erbt von SUT und definiert die ursprünglichen Methodennamen.
// - Das abschließende #define ersetzt SUT durch SUTStub. Der Test verwendet
//   daher immer nur SUT; nur der Stub muss die echte Klasse kennen.
#include <cstdint>
#include <map>
#include <stdexcept>

// Header, die von den Makros nicht betroffen sein dürfen, vorher einbinden.

// SUT-Methoden nur im Test-Build virtual machen, damit interne Aufrufe wie
// Calc(x) in Process an SUTStub weitergeleitet und gestubbt werden können.
#define Calc virtual Calc
#define Process virtual Process
// protected- / private-Member für den Test und SUTStub zugänglich machen.
#define protected public
#define private public
// Ein vorhandenes "#define SUT SUTStub" aufheben, falls dieser Header erneut gelesen wird.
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

  // Ein Speicherplatz je Rückgabetyp; bei Bedarf Member und StubTag-Werte ergänzen.
  union StubValue {
    int i;
    StubValue() {}
    ~StubValue() {}
  };

  enum class StubTag { None, Int };

  struct StubConfig {
    // Bei true die echte Implementierung aufrufen.
    bool useReal = false;

    // Typ des in value gespeicherten Werts.
    StubTag tag = StubTag::None;

    // Rückgabewert des Stubs.
    StubValue value;
  };

  // Stub-Konfiguration pro Methode.
  std::map<Method, StubConfig> configMap;

  // Festlegen, ob eine Methode ihre echte Implementierung verwendet.
  void SetUseReal(Method m, bool use) { configMap[m].useReal = use; }

  // Einen int-Rückgabewert festlegen.
  void SetStubReturn(Method m, int v) {
    configMap[m].value.i = v;
    configMap[m].tag = StubTag::Int;
  }

  int Calc(int x) override;
  int Process(int x) override;
};

// Ab hier bezeichnet "SUT" den Stub.
#define SUT SUTStub
```

**test/SUTStub.cpp**

```cpp
// Implementierungen der Stub-Methoden. useReal leitet an die echte Implementierung
// weiter, die separat in SUTReal.cpp kompiliert wird.
#include "SUTStub.h"

// Der Header definiert am Ende "#define SUT SUTStub"; hier wird der echte Name benötigt.
#undef SUT

int SUTStub::Calc(int x) {
  auto& c = configMap[Method::Calc];

  // Bei useReal die echte Implementierung aufrufen, sonst den Stub-Wert zurückgeben.
  return c.useReal ? SUT::Calc(x) : c.value.i;
}

int SUTStub::Process(int x) {
  auto& c = configMap[Method::Process];

  // Bei useReal die echte Implementierung aufrufen, sonst den Stub-Wert zurückgeben.
  return c.useReal ? SUT::Process(x) : c.value.i;
}
```

**test/SUTReal.cpp**

```cpp
// Kompiliert das unveränderte src/SUT.cpp. Wie in SUTStub.h wird beim Einlesen
// von SUT.h virtual eingefügt, sodass interne SUT-Aufrufe über SUTStub laufen.
// Nur dieses Objekt wird instrumentiert.
#define Calc virtual Calc
#define Process virtual Process
// protected- / private-Member für den Test und SUTStub zugänglich machen.
#define protected public
#define private public
#include "SUT.h"
#undef private
#undef protected
#undef Calc
#undef Process
#include "SUT.cpp"
```

- **`virtual` einschleusen.** `#define Calc virtual Calc` / `#define Process virtual Process` um `#include "SUT.h"` machen die Methoden des SUT nur im Test-Build virtuell. Nicht betroffene Header werden **vor** diesen Makros eingebunden. C++ verbietet Schlüsselwörter wie `private` und `protected` als Makronamen; das Beispiel hängt von Compiler-Erweiterungen ab.
- **Das echte SUT genauso kompilieren.** Der Produktions-Build nutzt `SUTStub.h` nie. `test/SUTReal.cpp` wendet beim Lesen von `SUT.h` dieselben Makros an und bindet dann das unveränderte `SUT.cpp` ein. Der Aufruf `Calc(x)` in `Process` ist nun ein virtueller Aufruf, **die Selbstaufrufe des SUT erreichen also `SUTStub` und können gestubbt werden**.
- **Warum `SUTReal.cpp` getrennt ist.** Nur `SUTReal.o` wird mit `--coverage` gebaut und an gcov übergeben. Wären Stub und SUT in einem Objekt, würden Stub-Methoden im Bericht erscheinen; ohne Instrumentierung wäre auch das SUT nicht messbar.
- **Stub-Klasse.** `SUTStub` erbt von `SUT` und überschreibt `Calc` / `Process` (Rümpfe in `SUTStub.cpp`). Ist `useReal` wahr, ruft sie den echten Code mit qualifiziertem Aufruf `SUT::Calc(x)` auf (nicht virtuell, keine Rekursion); sonst liefert sie den konfigurierten Stub-Wert.
- **Rückgabetypen.** Für weitere Typen ein Mitglied zu `StubValue` und einen Wert zu `StubTag` hinzufügen sowie Konfiguration und Lesezugriffe der Stubs anpassen. Eine `configMap` verwaltet verschiedene Rückgabetypen. Der Tag wird im Beispiel gespeichert, beim Lesen aber nicht geprüft.
- **`#define SUT SUTStub`** am Ende des Headers sorgt dafür, dass der Testcode nur `SUT sut;` schreibt und den Stub erhält. `SUTStub.cpp` hebt es mit `#undef SUT` auf, um die echte Klasse zu benennen.

## Testcode

**test/test_sut.cpp** (Auszug; er enthält kein `#include "SUTStub.h"`)

```cpp
int main(int argc, char** argv) {
  // Verzeichnis der YAML-Testfälle bestimmen; Standard ist test/dataset.
  const std::string dir = argc > 1 ? argv[1] : "test/dataset";
  using Method = SUT::Method;

  // Strukturierte Bindung: path = Dateiname, d = eingelesene Dateiinhalte.
  for (const auto& [path, d] : Dataset::LoadDirectory(dir)) {
    // Für jeden Fall ein neues SUT anlegen, damit Stub-Einstellungen nicht übergreifen.
    SUT sut;
    // Standardmäßig wird echter Code ausgeführt; der Testfall kann einzelne Methoden stubben.
    sut.SetUseReal(Method::Calc, true);
    sut.SetUseReal(Method::Process, true);
    if (d.contains("stub")) {
      // ... Für jede gestubbte Methode SetUseReal(m, false) und SetStubReturn(m, ...) setzen
    }

    const std::string target = Str(d, "target");
    const int x = Int(d, "x");
    // Ruft die in "target" angegebene Methode mit dem Argument x auf.
    // [&] erfasst sut, target und x per Referenz. Als Lambda lässt sich derselbe
    // Aufruf normal oder im folgenden try/catch ausführen.
    auto run = [&]() {
      if (target == "Calc") return sut.Calc(x);
      if (target == "Process") return sut.Process(x);
      // Double / Increment sind in der Produktion protected / private, im
      // Test-Build jedoch zugänglich (siehe SUTStub.h).
      if (target == "Double") return sut.Double(x);  // protected
      return sut.Increment(x);                       // private
    };

    if (d.contains("throws")) {
      // Ausnahmefall, Beispiel: target: Calc, x: -1, throws: true
      // Mit CHECK prüfen, dass run() eine Ausnahme auslöst.
    } else {
      // Normalfall, Beispiel: target: Calc, x: 3, expected: 6
      // Normalfall: Rückgabewert mit "expected" vergleichen.
      CHECK(path, run() == Int(d, "expected"));
    }
  }
}
```

Jede YAML-Datei in `test/dataset` enthält einen Testfall. Beispielsweise stubbt `process_calc_stubbed.yaml` den internen Aufruf von `Calc` auf 42 und prüft, dass `Process` 43 zurückgibt:

```yaml
target: Process
x: 5
stub:
  Calc: 42
expected: 43
```
## Build

```makefile
# SUT: SUTReal.cpp kompiliert das echte SUT.cpp mit eingeschleustem virtual; nur dieses Objekt wird instrumentiert.
$(CXX) -std=c++17 $(CPPFLAGS) --coverage -c test/SUTReal.cpp -o build/SUTReal.o
# Implementierungen der Stub-Methoden
$(CXX) -std=c++17 $(CPPFLAGS) -c test/SUTStub.cpp -o build/SUTStub.o

# Test: Testcode und Bibliothek werden nicht gemessen.
$(CXX) -std=c++17 $(CPPFLAGS) --include SUTStub.h -c test/test_sut.cpp -o build/test_sut.o
$(CXX) --coverage build/test_sut.o build/SUTStub.o build/SUTReal.o libcppdatasetutil.a -o build/test_sut
```
Den tatsächlichen Build finden Sie im [Makefile](Makefile).

```sh
git submodule update --init
make test       # erstellen und Tests ausführen
make coverage   # gcov ausführen; schlägt fehl, wenn die Zeilenabdeckung von SUT.cpp unter 100 % liegt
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

## Zusammenfassung

Nur im Test-Build fügt die Technik `virtual` hinzu, macht `private`- / `protected`-Member zugänglich und ersetzt `SUT` durch `SUTStub`. Selbstaufrufe wie `Process()` → `Calc()` können so ohne Änderung des SUT an `SUTStub::Calc()` weitergeleitet werden. Das hilft bei schwer änderbarem Produktionscode und partiellen Stubs mit hoher Abdeckung.

---

Dokumentversion: 1.4.0
