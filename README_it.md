[English](README.md) | [日本語](README_ja.md) | [Deutsch](README_de.md) | [Français](README_fr.md) | Italiano | [한국어](README_ko.md) | [简体中文](README_zh.md)

# Tecniche di progettazione di stub in C++

Know-how sulla progettazione di stub per raggiungere il 100% di copertura dei test unitari in C++.
Questo repository è un esempio concreto della tecnica, applicata a un SUT che
usa [CppDatasetUtil](https://github.com/fangface-hub/CppDatasetUtil).

- Nessuna modifica al codice sotto test (SUT)
- `virtual` e `private`/`protected` sono gestiti solo nella build di test; i sorgenti del SUT restano intatti
- Il codice di test scrive sempre e solo il nome `SUT`; solo lo stub conosce la classe reale
- Ogni metodo può essere commutato singolarmente tra reale e stub

## Codice sotto test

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
`Calc` ha tre percorsi (chiave assente / intero / non intero) e `Process` ne
ha due (normale / eccezione). `Process` chiama `Calc` internamente.

## Stub di test

`test/SUTStub.h` dichiara lo stub, `test/SUTStub.cpp` contiene i corpi dei suoi metodi e `test/SUTReal.cpp` compila il vero SUT. I commenti nel codice spiegano ogni passo; i punti da ricordare sono qui sotto.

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

- **Iniettare `virtual`.** `#define Calc virtual Calc` / `#define Process virtual Process` attorno a `#include "SUT.h"` rendono virtuali i metodi del SUT solo nella build di test. Includi gli header che non devono essere toccati (standard e librerie) **prima** di queste macro. Le macro che imitano parole chiave sono formalmente non specificate; in pratica funziona con g++/clang++.
- **Compilare il vero SUT allo stesso modo.** La build di produzione non usa mai `SUTStub.h`. `test/SUTReal.cpp` applica le stesse macro leggendo `SUT.h` e poi include il `SUT.cpp` non modificato. La chiamata `Calc(data)` dentro `Process` diventa una chiamata virtuale, quindi **le auto-chiamate del SUT raggiungono `SUTStub` e possono essere sostituite da uno stub**.
- **Classe stub.** `SUTStub` deriva da `SUT` e sovrascrive `Calc` / `Process` (corpi in `SUTStub.cpp`). Se `useReal` è vero chiama il codice reale con la chiamata qualificata `SUT::Calc(data)` (non virtuale, nessuna ricorsione); altrimenti restituisce il valore di stub configurato.
- **Tipi di ritorno.** Per supportarne altri, aggiungi un membro a `StubValue` (l'union) e un valore a `StubTag`. Un solo `configMap` gestisce metodi con tipi di ritorno diversi.
- **`#define SUT SUTStub`** alla fine dell'header permette al codice di test di scrivere solo `SUT sut;` e ottenere lo stub. `SUTStub.cpp` lo annulla con `#undef SUT` per nominare la vera classe.

## Codice di test

**test/test_sut.cpp** (estratto; non contiene `#include "SUTStub.h"`)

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

  // Process reale con Calc reale all'interno.
  stub.SetUseReal(Method::Process, true);
  CHECK(stub.Process(five) == 11);
  CHECK(stub.Process(text) == -1);  // exception branch

  // Stubbed Calc is used when called from the test.
  stub.SetUseReal(Method::Calc, false);
  stub.SetStubReturn(Method::Calc, 42);
  CHECK(stub.Calc(five) == 42);
  CHECK(stub.Process(five) == 43);  // Anche Calc dentro Process è stubbato

  // protected / private members are reachable because SUTStub.h exposes them.
  CHECK(stub.Double(21) == 42);
  CHECK(stub.Increment(41) == 42);
}
```
## Build

```makefile
# SUT: SUTReal.cpp compila il vero SUT.cpp con virtual iniettato; solo questo oggetto è strumentato
$(CXX) -std=c++17 $(CPPFLAGS) --coverage -c test/SUTReal.cpp -o build/SUTReal.o
# Corpi dei metodi dello stub
$(CXX) -std=c++17 $(CPPFLAGS) -c test/SUTStub.cpp -o build/SUTStub.o

# Test: the test itself and the library are not measured
$(CXX) -std=c++17 $(CPPFLAGS) --include SUTStub.h -c test/test_sut.cpp -o build/test_sut.o
$(CXX) --coverage build/test_sut.o build/SUTStub.o build/SUTReal.o libcppdatasetutil.a -o build/test_sut
```
Per la build effettiva vedere il [Makefile](Makefile).

```sh
git submodule update --init
make test       # build and run
make coverage   # gcov; fails unless line coverage of SUT.cpp is 100%
```
Richiede g++ (C++17), make e gcov. CppDatasetUtil è un sottomodulo in
`third_party/CppDatasetUtil`.

## Comportamento delle chiamate interne

| Chiamata | Risultato |
| :-- | :-- |
| `stub.Calc(five)`, Calc impostato su reale | `SUT::Calc(five)` → 10 |
| `stub.Calc(five)`, Calc impostato su stub | il valore dello stub |
| `stub.Process(five)`, Process impostato su stub | il valore dello stub (100) |
| `stub.Process(five)`, Process reale, Calc reale | `SUT::Process` → `Calc` (virtuale → `SUTStub::Calc` → reale) → 11 |
| `stub.Process(five)`, Process reale, Calc stubbato (42) | `SUT::Process` → `Calc` (virtuale → `SUTStub::Calc` → stub) → 43 |

- Le auto-chiamate del SUT (`Process` → `Calc`) passano da `SUTStub`, quindi possono essere reali o stubbate
- `virtual` esiste solo nella build di test; `src/SUT.h` non cambia

## Consigli per raggiungere il 100% di copertura

- **Coprite ogni percorso con test che chiamano il metodo reale.** Uno stub
  sostituisce solo il punto di ingresso visto dal test. Coprite i rami interni
  del SUT chiamando il metodo reale con input diversi. Qui i tre percorsi di
  `Calc` sono coperti con tre `Dataset` e `Calc` reale, e il ramo di eccezione
  di `Process` con `Process` reale e una `x` non intera.
- **Misurate solo il SUT.** Aggiungete `--coverage` solo nella compilazione di
  `SUT.cpp` e nel link. Includere il codice di test o la libreria diluisce il
  valore (`make coverage` valuta solo `SUT.cpp`).
- **Giudicate in base alla copertura delle righe.** La copertura dei rami di
  gcov include parti interne generate dal compilatore (eccezioni, `std::string`)
  che i test non possono raggiungere. Qui la copertura dei rami è 68,75%
  sebbene ogni ramo di `Dataset` sia coperto; `make coverage` la stampa solo a
  titolo informativo.
- **Per testare direttamente membri `protected` / `private`**, definite `#define protected public` / `#define private public` prima di `#include "SUT.h"` e annullateli con `#undef` dopo (dopo aver incluso gli header standard e delle librerie). `SUTStub.h` e `SUTReal.cpp` lo fanno, quindi il test chiama direttamente `stub.Double(21)` e `stub.Increment(41)`.

## File

| File | Ruolo |
| :-- | :-- |
| `src/SUT.h`, `src/SUT.cpp` | Codice sotto test |
| `test/SUTStub.h` | Dichiarazione della classe stub, iniezione di `virtual` e `#define SUT SUTStub` |
| `test/SUTStub.cpp` | Corpi dei metodi dello stub (`SUTStub::Calc` / `Process`) |
| `test/SUTReal.cpp` | Compila il `SUT.cpp` non modificato con `virtual` iniettato |
| `test/test_sut.cpp` | Codice di test |
| `Makefile` | Build e controllo della copertura |
| `third_party/CppDatasetUtil` | Sottomodulo |

---

Versione del documento: 1.1.1
