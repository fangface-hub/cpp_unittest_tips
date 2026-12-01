[English](README.md) | [日本語](README_ja.md) | [Deutsch](README_de.md) | Français | [Italiano](README_it.md) | [한국어](README_ko.md) | [简体中文](README_zh.md)

# Techniques de conception de stubs en C++

Savoir-faire de conception de stubs pour atteindre 100 % de couverture de tests unitaires en C++.
Ce dépôt est un exemple concret de la technique, appliquée à un SUT qui utilise
[CppDatasetUtil](https://github.com/fangface-hub/CppDatasetUtil).

- Aucune modification du code testé (SUT)
- `virtual` et `private`/`protected` ne sont gérés que dans le build de test ; les sources du SUT restent intactes
- Le code de test n'écrit que le nom `SUT` ; seul le stub connaît la vraie classe
- Chaque méthode peut être basculée individuellement entre réelle et stubbée

## Code testé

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
`Calc` a trois chemins (clé absente / entier / non entier) et `Process` en a
deux (normal / exception). `Process` appelle `Calc` en interne.

## Stub de test

`test/SUTStub.h` déclare le stub, `test/SUTStub.cpp` contient ses corps de méthodes et `test/SUTReal.cpp` compile le vrai SUT. Les commentaires du code expliquent chaque étape ; les points à retenir sont ci-dessous.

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

- **Injecter `virtual`.** `#define Calc virtual Calc` / `#define Process virtual Process` autour de `#include "SUT.h"` rendent les méthodes du SUT virtuelles uniquement dans le build de test. Incluez les en-têtes à ne pas affecter (standard et bibliothèques) **avant** ces macros. Les macros imitant des mots-clés sont formellement non spécifiées ; cela fonctionne en pratique avec g++/clang++.
- **Compiler le vrai SUT de la même façon.** Le build de production n'utilise jamais `SUTStub.h`. `test/SUTReal.cpp` applique les mêmes macros en lisant `SUT.h`, puis inclut le `SUT.cpp` non modifié. L'appel `Calc(data)` dans `Process` devient un appel virtuel : **les auto-appels du SUT atteignent `SUTStub` et peuvent être remplacés par un stub**.
- **Classe stub.** `SUTStub` dérive de `SUT` et redéfinit `Calc` / `Process` (corps dans `SUTStub.cpp`). Si `useReal` est vrai, elle appelle le vrai code par un appel qualifié `SUT::Calc(data)` (non virtuel, pas de récursion) ; sinon elle renvoie la valeur de stub configurée.
- **Types de retour.** Pour en gérer d'autres, ajoutez un membre à `StubValue` (l'union) et une valeur à `StubTag`. Un seul `configMap` gère des méthodes de types de retour différents.
- **`#define SUT SUTStub`** à la fin de l'en-tête permet au code de test d'écrire simplement `SUT sut;` et d'obtenir le stub. `SUTStub.cpp` l'annule avec `#undef SUT` pour nommer la vraie classe.

## Code de test

**test/test_sut.cpp** (extrait ; il n'inclut pas `#include "SUTStub.h"`)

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

  // Process réel avec Calc réel à l'intérieur.
  stub.SetUseReal(Method::Process, true);
  CHECK(stub.Process(five) == 11);
  CHECK(stub.Process(text) == -1);  // exception branch

  // Stubbed Calc is used when called from the test.
  stub.SetUseReal(Method::Calc, false);
  stub.SetStubReturn(Method::Calc, 42);
  CHECK(stub.Calc(five) == 42);
  CHECK(stub.Process(five) == 43);  // Calc dans Process est aussi stubbé

  // protected / private members are reachable because SUTStub.h exposes them.
  CHECK(stub.Double(21) == 42);
  CHECK(stub.Increment(41) == 42);
}
```
## Compilation

```makefile
# SUT : SUTReal.cpp compile le vrai SUT.cpp avec virtual injecté ; seul cet objet est instrumenté
$(CXX) -std=c++17 $(CPPFLAGS) --coverage -c test/SUTReal.cpp -o build/SUTReal.o
# Corps des méthodes du stub
$(CXX) -std=c++17 $(CPPFLAGS) -c test/SUTStub.cpp -o build/SUTStub.o

# Test: the test itself and the library are not measured
$(CXX) -std=c++17 $(CPPFLAGS) --include SUTStub.h -c test/test_sut.cpp -o build/test_sut.o
$(CXX) --coverage build/test_sut.o build/SUTStub.o build/SUTReal.o libcppdatasetutil.a -o build/test_sut
```
Consultez le [Makefile](Makefile) pour la compilation réelle.

```sh
git submodule update --init
make test       # build and run
make coverage   # gcov; fails unless line coverage of SUT.cpp is 100%
```
Nécessite g++ (C++17), make et gcov. CppDatasetUtil est un sous-module dans
`third_party/CppDatasetUtil`.

## Comportement des appels internes

| Appel | Résultat |
| :-- | :-- |
| `stub.Calc(five)`, Calc réglé sur réel | `SUT::Calc(five)` → 10 |
| `stub.Calc(five)`, Calc réglé sur stub | la valeur du stub |
| `stub.Process(five)`, Process réglé sur stub | la valeur du stub (100) |
| `stub.Process(five)`, Process réel, Calc réel | `SUT::Process` → `Calc` (virtuel → `SUTStub::Calc` → réel) → 11 |
| `stub.Process(five)`, Process réel, Calc stubbé (42) | `SUT::Process` → `Calc` (virtuel → `SUTStub::Calc` → stub) → 43 |

- Les auto-appels du SUT (`Process` → `Calc`) passent par `SUTStub` ; ils peuvent donc être réels ou stubbés
- `virtual` n'existe que dans le build de test ; `src/SUT.h` est inchangé

## Conseils pour atteindre 100 % de couverture

- **Couvrez chaque chemin avec des tests qui appellent la vraie méthode.** Un
  stub ne remplace que le point d'entrée vu par le test. Couvrez les branches
  internes du SUT en appelant la vraie méthode avec des entrées différentes.
  Ici, les trois chemins de `Calc` sont couverts avec trois `Dataset` et le
  vrai `Calc`, et la branche d'exception de `Process` avec le vrai `Process` et
  un `x` non entier.
- **Ne mesurez que le SUT.** Ajoutez `--coverage` uniquement lors de la
  compilation de `SUT.cpp` et de l'édition de liens. Inclure le code de test ou
  la bibliothèque dilue le chiffre (`make coverage` ne juge que `SUT.cpp`).
- **Jugez sur la couverture de lignes.** La couverture de branches de gcov
  inclut des éléments internes générés par le compilateur (exceptions,
  `std::string`) que les tests ne peuvent pas atteindre. Ici la couverture de
  branches est de 68,75 % bien que chaque branche de `Dataset` soit couverte ;
  `make coverage` l'affiche à titre indicatif seulement.
- **Pour tester directement des membres `protected` / `private`**, définissez `#define protected public` / `#define private public` avant `#include "SUT.h"` puis annulez-les avec `#undef` (après l'inclusion des en-têtes standard et bibliothèque). `SUTStub.h` et `SUTReal.cpp` le font ; le test appelle donc directement `stub.Double(21)` et `stub.Increment(41)`.

## Fichiers

| Fichier | Rôle |
| :-- | :-- |
| `src/SUT.h`, `src/SUT.cpp` | Code testé |
| `test/SUTStub.h` | Déclaration de la classe stub, injection de `virtual` et `#define SUT SUTStub` |
| `test/SUTStub.cpp` | Corps des méthodes du stub (`SUTStub::Calc` / `Process`) |
| `test/SUTReal.cpp` | Compile le `SUT.cpp` non modifié avec `virtual` injecté |
| `test/test_sut.cpp` | Code de test |
| `Makefile` | Compilation et contrôle de la couverture |
| `third_party/CppDatasetUtil` | Sous-module |

---

Version du document: 1.1.0
