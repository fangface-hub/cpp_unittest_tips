[English](README.md) | [日本語](README_ja.md) | [Deutsch](README_de.md) | [Français](README_fr.md) | Italiano | [한국어](README_ko.md) | [简体中文](README_zh.md)

# Sostituire le chiamate interne con stub in C++ senza modificare il SUT

Questo articolo mostra come sostituire le chiamate interne con stub senza modificare il **System Under Test (SUT)**.

- Nessuna modifica ai sorgenti del SUT o a `private` / `protected` in produzione
- Nessun `virtual` aggiunto al codice di produzione
- Le chiamate interne possono essere sostituite con stub
- Compatibile con la copertura gcov e i test guidati dai dati

[Esempio completo](https://github.com/fangface-hub/cpp_unittest_tips)

## Che cos'è il SUT?

SUT significa **System Under Test**, il sistema sotto test. Nell'esempio la classe si chiama `SUT`; in un progetto potrebbe chiamarsi `OrderService`, `PacketParser` o `UserManager`.

## Il problema

Supponiamo che `Process()` chiami il metodo non virtuale `Calc()` sullo stesso oggetto:

```cpp
class SUT {
 public:
  int Calc(int x);
  int Process(int x);
};
```

```text
Process()
 └─ Calc()  ← implementazione reale
```

Un mock tradizionale non può sostituire questa chiamata interna non virtuale durante `sut.Process(5)`. Non è quindi possibile testare il vero `Process` sostituendo solo `Calc` con uno stub.

## La tecnica

La build di test inserisce `virtual` nei metodi selezionati, così le chiamate interne vengono inoltrate a `SUTStub`:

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

Il vero `Process` chiama lo stub di `Calc`, che restituisce `42`; `Process` aggiunge uno e restituisce `43`.

| Aspetto | Framework di mock tradizionale | Questa tecnica |
| :-- | :-- | :-- |
| Metodi virtuali in produzione | Spesso necessari | Non necessari |
| Dependency injection o estrazione di interfacce | Spesso necessaria | Non necessaria |
| Modifica dei sorgenti del SUT | Talvolta necessaria | Non necessaria |
| Sostituzione delle chiamate interne | Difficile per metodi non virtuali | Possibile per i metodi resi virtuali nel test |

## Codice sotto test

**src/SUT.h**

```cpp
#pragma once

class SUT {
 public:
  // Restituisce 2 * x. Genera std::invalid_argument se x è negativo.
  int Calc(int x);
  // Chiama Calc internamente e restituisce Calc(x) + 1.
  // Restituisce -1 se Calc genera std::invalid_argument.
  int Process(int x);

 protected:
  // Restituisce 2 * v. È chiamato da Calc.
  int Double(int v);

 private:
  // Restituisce v + 1. È chiamato da Process.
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
    return Increment(Calc(x));  // Chiamata interna
  } catch (const std::invalid_argument&) {
    return -1;
  }
}

int SUT::Double(int v) { return v * 2; }

int SUT::Increment(int v) { return v + 1; }
```
`Calc` ha due percorsi (normale / input negativo) e `Process` ne
ha due (normale / eccezione). `Process` chiama `Calc` internamente.

## Stub di test

> Gli stub di questa tecnica possono essere generati automaticamente con [CppStubGenerater](https://github.com/fangface-hub/CppStubGenerater).

`test/SUTStub.h` dichiara lo stub, `test/SUTStub.cpp` contiene i corpi dei suoi metodi e `test/SUTReal.cpp` compila il vero SUT. I commenti nel codice spiegano ogni passo; i punti da ricordare sono qui sotto.

**test/SUTStub.h**

```cpp
#pragma once
// Dichiarazione dello stub del SUT, inclusa forzatamente nel test con --include SUTStub.h.
// La build di produzione non usa mai questo header.
//
// - SUT.h viene letto inserendo virtual in Calc / Process. Le chiamate interne
//   del SUT (Calc dentro Process) raggiungono così SUTStub e possono essere
//   sostituite. test/SUTReal.cpp compila allo stesso modo il SUT.cpp originale.
// - SUTStub esegue l'override; con useReal richiama il codice reale tramite
//   SUT::Calc (chiamata qualificata, quindi non virtuale).
// - I corpi dei metodi stub si trovano in test/SUTStub.cpp.
// - SUTStub deriva da SUT e definisce i nomi originali dei metodi.
// - L'ultimo #define sostituisce SUT con SUTStub: il test scrive sempre SUT e
//   solo lo stub deve conoscere la classe reale.
#include <cstdint>
#include <map>
#include <stdexcept>

// Includere prima delle macro gli header che non devono esserne influenzati.

// Rendere virtuali i metodi del SUT solo nella build di test, così le chiamate
// interne (come Calc(x) in Process) passano da SUTStub e possono essere stub.
#define Calc virtual Calc
#define Process virtual Process
// Rendere accessibili al test e a SUTStub i membri protected / private.
#define protected public
#define private public
// Annullare un eventuale "#define SUT SUTStub" se l'header viene incluso di nuovo.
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

  // Uno slot per tipo restituito; aggiungere membri e valori StubTag quando serve.
  union StubValue {
    int i;
    StubValue() {}
    ~StubValue() {}
  };

  enum class StubTag { None, Int };

  struct StubConfig {
    // Se true, chiama l'implementazione reale.
    bool useReal = false;

    // Tipo del valore memorizzato in value.
    StubTag tag = StubTag::None;

    // Valore restituito dallo stub.
    StubValue value;
  };

  // Configurazione dello stub per metodo.
  std::map<Method, StubConfig> configMap;

  // Scegliere se un metodo usa l'implementazione reale.
  void SetUseReal(Method m, bool use) { configMap[m].useReal = use; }

  // Impostare un valore di ritorno int.
  void SetStubReturn(Method m, int v) {
    configMap[m].value.i = v;
    configMap[m].tag = StubTag::Int;
  }

  int Calc(int x) override;
  int Process(int x) override;
};

// Da qui in avanti, "SUT" indica lo stub.
#define SUT SUTStub
```

**test/SUTStub.cpp**

```cpp
// Corpi dei metodi stub. useReal delega all'implementazione reale, compilata
// separatamente in SUTReal.cpp.
#include "SUTStub.h"

// L'header termina con "#define SUT SUTStub"; qui serve il nome della classe reale.
#undef SUT

int SUTStub::Calc(int x) {
  auto& c = configMap[Method::Calc];

  // Se useReal è vero, chiamare l'implementazione reale; altrimenti restituire il valore stub.
  return c.useReal ? SUT::Calc(x) : c.value.i;
}

int SUTStub::Process(int x) {
  auto& c = configMap[Method::Process];

  // Se useReal è vero, chiamare l'implementazione reale; altrimenti restituire il valore stub.
  return c.useReal ? SUT::Process(x) : c.value.i;
}
```

**test/SUTReal.cpp**

```cpp
// Compila src/SUT.cpp senza modificarlo. Come in SUTStub.h, virtual viene
// inserito durante la lettura di SUT.h affinché le chiamate interne passino
// da SUTStub. Solo questo oggetto viene strumentato.
#define Calc virtual Calc
#define Process virtual Process
// Rendere accessibili al test e a SUTStub i membri protected / private.
#define protected public
#define private public
#include "SUT.h"
#undef private
#undef protected
#undef Calc
#undef Process
#include "SUT.cpp"
```

- **Iniettare `virtual`.** `#define Calc virtual Calc` / `#define Process virtual Process` attorno a `#include "SUT.h"` rendono virtuali i metodi del SUT solo nella build di test. Includi gli header da non influenzare **prima** di queste macro. C++ vieta di usare parole chiave come `private` e `protected` come nomi di macro; l'esempio dipende da estensioni del compilatore.
- **Compilare il vero SUT allo stesso modo.** La build di produzione non usa mai `SUTStub.h`. `test/SUTReal.cpp` applica le stesse macro leggendo `SUT.h` e poi include il `SUT.cpp` non modificato. La chiamata `Calc(x)` dentro `Process` diventa una chiamata virtuale, quindi **le auto-chiamate del SUT raggiungono `SUTStub` e possono essere sostituite da uno stub**.
- **Perché separare `SUTReal.cpp`.** Solo `SUTReal.o` viene compilato con `--coverage` e passato a gcov. Unire stub e SUT in un oggetto includerebbe i metodi stub nel rapporto; senza strumentazione non si misurerebbe nemmeno il SUT.
- **Classe stub.** `SUTStub` deriva da `SUT` e sovrascrive `Calc` / `Process` (corpi in `SUTStub.cpp`). Se `useReal` è vero chiama il codice reale con la chiamata qualificata `SUT::Calc(x)` (non virtuale, nessuna ricorsione); altrimenti restituisce il valore di stub configurato.
- **Tipi di ritorno.** Per supportarne altri, aggiungi un membro a `StubValue` e un valore a `StubTag`, quindi aggiorna la configurazione e la lettura negli stub. Un solo `configMap` gestisce diversi tipi. Nell'esempio il tag è registrato ma non viene verificato alla lettura.
- **`#define SUT SUTStub`** alla fine dell'header permette al codice di test di scrivere solo `SUT sut;` e ottenere lo stub. `SUTStub.cpp` lo annulla con `#undef SUT` per nominare la vera classe.

## Codice di test

**test/test_sut.cpp** (estratto; non contiene `#include "SUTStub.h"`)

```cpp
int main(int argc, char** argv) {
  // Scegliere la directory dei casi YAML, per impostazione predefinita test/dataset.
  const std::string dir = argc > 1 ? argv[1] : "test/dataset";
  using Method = SUT::Method;

  // Legame strutturato: path = nome del file, d = contenuto analizzato.
  for (const auto& [path, d] : Dataset::LoadDirectory(dir)) {
    // Un nuovo SUT per ogni caso, per non riutilizzare le impostazioni degli stub.
    SUT sut;
    // Per impostazione predefinita si usa il codice reale; il caso può configurare stub.
    sut.SetUseReal(Method::Calc, true);
    sut.SetUseReal(Method::Process, true);
    if (d.contains("stub")) {
      // ... Per ogni metodo stub impostare SetUseReal(m, false) e SetStubReturn(m, ...)
    }

    const std::string target = Str(d, "target");
    const int x = Int(d, "x");
    // Chiama con l'argomento x il metodo indicato da "target".
    // [&] cattura sut, target e x per riferimento. Il lambda consente di
    // riutilizzare la chiamata normalmente o nel try/catch seguente.
    auto run = [&]() {
      if (target == "Calc") return sut.Calc(x);
      if (target == "Process") return sut.Process(x);
      // In produzione Double / Increment sono protected / private; nella build
      // di test sono accessibili (vedere SUTStub.h).
      if (target == "Double") return sut.Double(x);  // protected
      return sut.Increment(x);                       // private
    };

    if (d.contains("throws")) {
      // Caso con eccezione, esempio: target: Calc, x: -1, throws: true
      // Verificare con CHECK che run() generi un'eccezione.
    } else {
      // Caso normale, esempio: target: Calc, x: 3, expected: 6
      // Caso normale: confrontare il valore restituito con "expected".
      CHECK(path, run() == Int(d, "expected"));
    }
  }
}
```

Ogni file YAML in `test/dataset` contiene un caso di test. Per esempio, `process_calc_stubbed.yaml` sostituisce la chiamata interna a `Calc` con il valore 42 e verifica che `Process` restituisca 43:

```yaml
target: Process
x: 5
stub:
  Calc: 42
expected: 43
```
## Build

```makefile
# SUT: SUTReal.cpp compila il vero SUT.cpp con virtual iniettato; solo questo oggetto è strumentato.
$(CXX) -std=c++17 $(CPPFLAGS) --coverage -c test/SUTReal.cpp -o build/SUTReal.o
# Implementazioni dei metodi stub
$(CXX) -std=c++17 $(CPPFLAGS) -c test/SUTStub.cpp -o build/SUTStub.o

# Test: il codice di test e la libreria non vengono misurati.
$(CXX) -std=c++17 $(CPPFLAGS) --include SUTStub.h -c test/test_sut.cpp -o build/test_sut.o
$(CXX) --coverage build/test_sut.o build/SUTStub.o build/SUTReal.o libcppdatasetutil.a -o build/test_sut
```
Per la build effettiva vedere il [Makefile](Makefile).

```sh
git submodule update --init
make test       # compila ed esegue i test
make coverage   # esegue gcov; fallisce se la copertura delle righe di SUT.cpp è inferiore al 100%
```
Richiede g++ (C++17), make e gcov. CppDatasetUtil (sottomodulo in
`third_party/CppDatasetUtil`) è usato solo dai test.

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
  del SUT chiamando il metodo reale con input diversi. Qui i due percorsi di
`Calc` sono coperti con `Calc` reale e input non negativo / negativo, e il ramo di eccezione
di `Process` con `Process` reale e una `x` negativa.
- **Misurate solo il SUT.** Aggiungete `--coverage` solo nella compilazione di
  `SUT.cpp` e nel link. Includere il codice di test o la libreria diluisce il
  valore (`make coverage` valuta solo `SUT.cpp`).
- **Giudicate in base alla copertura delle righe.** La copertura dei rami di
  gcov include parti interne generate dal compilatore (eccezioni, `std::string`)
  che i test non possono raggiungere. Qui la copertura dei rami è 75,00%
sebbene ogni ramo del SUT sia coperto; `make coverage` la stampa solo a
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
| `test/dataset/*.yaml` | Casi di test (input, stub, risultato atteso), uno per file |
| `Makefile` | Build e controllo della copertura |
| `third_party/CppDatasetUtil` | Sottomodulo (solo test) |

---

## Riepilogo

Solo nella build di test, questa tecnica inserisce `virtual`, rende accessibili i membri `private` / `protected` e sostituisce `SUT` con `SUTStub`. Consente di inoltrare chiamate interne come `Process()` → `Calc()` a `SUTStub::Calc()` senza modificare il SUT. È utile quando il codice di produzione è difficile da modificare e servono stub parziali mantenendo un'alta copertura.

---

Versione del documento: 1.4.0
