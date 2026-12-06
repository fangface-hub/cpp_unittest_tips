[English](README.md) | [日本語](README_ja.md) | [Deutsch](README_de.md) | Français | [Italiano](README_it.md) | [한국어](README_ko.md) | [简体中文](README_zh.md)

# Techniques de conception de stubs en C++

Savoir-faire de conception de stubs pour atteindre 100 % de couverture de tests unitaires en C++.
Ce dépôt est un exemple concret de la technique, appliquée à un SUT.
Les tests construisent leurs entrées avec [CppDatasetUtil](https://github.com/fangface-hub/CppDatasetUtil) ; le SUT lui-même n'en dépend pas.
Les stubs de cette technique peuvent être générés automatiquement avec [CppStubGenerater](https://github.com/fangface-hub/CppStubGenerater) (basé sur Clang LibTooling).

- Aucune modification du code testé (SUT)
- `virtual` et `private`/`protected` ne sont gérés que dans le build de test ; les sources du SUT restent intactes
- Le code de test n'écrit que le nom `SUT` ; seul le stub connaît la vraie classe
- Chaque méthode peut être basculée individuellement entre réelle et stubbée

## Fonctionnement

SUT signifie **System Under Test**, c'est-à-dire la classe testée. Un mock classique ne peut généralement pas remplacer l'appel d'une méthode à une autre sur le même objet. Cette technique ajoute donc `virtual` à certaines méthodes du SUT uniquement dans le build de test. Un appel interne comme `Process()` → `Calc()` est alors distribué à `SUTStub::Calc()`, où le test peut choisir l'implémentation réelle ou une valeur de stub configurée. Si le stub de `Calc()` renvoie `42`, un `Process()` réel renvoie `43`. Les sources du SUT utilisées en production restent inchangées.

## Code testé

**src/SUT.h**

```cpp
#pragma once

class SUT {
 public:
  // Renvoie 2 * x. Lance std::invalid_argument si x est négatif.
  int Calc(int x);
  // Renvoie Calc(x) + 1 ; renvoie -1 si Calc lance une exception.
  // Appelle Calc en interne.
  int Process(int x);

 protected:
  // Renvoie 2 * v. Appelé par Calc.
  int Double(int v);

 private:
  // Renvoie v + 1. Appelé par Process.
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
    return Increment(Calc(x));  // Appel interne
  } catch (const std::invalid_argument&) {
    return -1;
  }
}

int SUT::Double(int v) { return v * 2; }

int SUT::Increment(int v) { return v + 1; }
```
`Calc` a deux chemins (normal / entrée négative) et `Process` en a
deux (normal / exception). `Process` appelle `Calc` en interne.

## Stub de test

`test/SUTStub.h` déclare le stub, `test/SUTStub.cpp` contient ses corps de méthodes et `test/SUTReal.cpp` compile le vrai SUT. Les commentaires du code expliquent chaque étape ; les points à retenir sont ci-dessous.

**test/SUTStub.h**

```cpp
#pragma once
// Déclaration du stub du SUT, incluse de force dans le test avec --include SUTStub.h.
// Le build de production n'utilise jamais cet en-tête.
//
// - SUT.h est lu avec virtual ajouté à Calc / Process. Les appels internes du
//   SUT (Calc dans Process) sont ainsi distribués à SUTStub et peuvent être
//   remplacés par des stubs. test/SUTReal.cpp compile aussi le SUT.cpp inchangé.
// - SUTStub redéfinit ces méthodes ; avec useReal, il appelle SUT::Calc
//   (appel qualifié, donc non virtuel) pour exécuter le vrai code.
// - Les corps des méthodes stub se trouvent dans test/SUTStub.cpp.
// - SUTStub hérite de SUT et reprend les noms des méthodes d'origine.
// - Le dernier #define remplace SUT par SUTStub. Le test écrit donc toujours
//   SUT et seul le stub connaît la vraie classe.
#include <cstdint>
#include <map>
#include <stdexcept>

// Inclure avant les macros tout en-tête qui ne doit pas être affecté.

// Rendre les méthodes du SUT virtuelles uniquement dans le build de test afin
// que les appels internes (Calc(x) dans Process) passent par SUTStub.
#define Calc virtual Calc
#define Process virtual Process
// Rendre les membres protected / private accessibles au test et à SUTStub.
#define protected public
#define private public
// Annuler un éventuel "#define SUT SUTStub" si cet en-tête est relu.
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

  // Un emplacement par type de retour ; ajouter des membres et valeurs StubTag si besoin.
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

// À partir d'ici, "SUT" désigne le stub.
#define SUT SUTStub
```

**test/SUTStub.cpp**

```cpp
// Corps des méthodes stub. useReal délègue à l'implémentation réelle, compilée
// séparément dans SUTReal.cpp.
#include "SUTStub.h"

// L'en-tête se termine par "#define SUT SUTStub" ; ce fichier doit utiliser le vrai nom.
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
// Compile le src/SUT.cpp sans modification. Comme dans SUTStub.h, virtual est
// ajouté lors de la lecture de SUT.h pour rediriger les appels internes vers
// SUTStub. Seul cet objet est instrumenté.
#define Calc virtual Calc
#define Process virtual Process
// Rendre les membres protected / private accessibles au test et à SUTStub.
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
- **Compiler le vrai SUT de la même façon.** Le build de production n'utilise jamais `SUTStub.h`. `test/SUTReal.cpp` applique les mêmes macros en lisant `SUT.h`, puis inclut le `SUT.cpp` non modifié. L'appel `Calc(x)` dans `Process` devient un appel virtuel : **les auto-appels du SUT atteignent `SUTStub` et peuvent être remplacés par un stub**.
- **Classe stub.** `SUTStub` dérive de `SUT` et redéfinit `Calc` / `Process` (corps dans `SUTStub.cpp`). Si `useReal` est vrai, elle appelle le vrai code par un appel qualifié `SUT::Calc(x)` (non virtuel, pas de récursion) ; sinon elle renvoie la valeur de stub configurée.
- **Types de retour.** Pour en gérer d'autres, ajoutez un membre à `StubValue` (l'union) et une valeur à `StubTag`. Un seul `configMap` gère des méthodes de types de retour différents.
- **`#define SUT SUTStub`** à la fin de l'en-tête permet au code de test d'écrire simplement `SUT sut;` et d'obtenir le stub. `SUTStub.cpp` l'annule avec `#undef SUT` pour nommer la vraie classe.

## Code de test

**test/test_sut.cpp** (extrait ; il n'inclut pas `#include "SUTStub.h"`)

```cpp
int main(int argc, char** argv) {
  const std::string dir = argc > 1 ? argv[1] : "test/dataset";
  using Method = SUT::Method;

  // Liaison structurée : path = nom du fichier, d = contenu analysé.
  for (const auto& [path, d] : Dataset::LoadDirectory(dir)) {
    // Un nouveau SUT par cas pour éviter de réutiliser les réglages de stub.
    SUT sut;
    // Tout est réel par défaut ; le cas de test peut configurer des stubs.
    sut.SetUseReal(Method::Calc, true);
    sut.SetUseReal(Method::Process, true);
    if (d.contains("stub")) {
      // ... Pour chaque méthode stubée, définir SetUseReal(m, false) et SetStubReturn(m, ...)
    }

    const std::string target = Str(d, "target");
    const int x = Int(d, "x");
    // Appelle avec x la méthode indiquée par "target".
    // [&] capture sut, target et x par référence. Le lambda permet de réutiliser
    // le même appel normalement ou dans le try/catch ci-dessous.
    auto run = [&]() {
      if (target == "Calc") return sut.Calc(x);
      if (target == "Process") return sut.Process(x);
      // Double / Increment sont protected / private en production, mais
      // accessibles dans le build de test (voir SUTStub.h).
      if (target == "Double") return sut.Double(x);  // protected
      return sut.Increment(x);                       // private
    };

    if (d.contains("throws")) {
      // Vérifier avec CHECK que run() lance une exception.
    } else {
      // Cas normal : comparer la valeur renvoyée à "expected".
      CHECK(path, run() == Int(d, "expected"));
    }
  }
}
```

Chaque fichier de `test/dataset` correspond à un cas de test, par exemple `process_calc_stubbed.yaml` :

```yaml
target: Process
x: 5
stub:
  Calc: 42
expected: 43
```
## Compilation

```makefile
# SUT : SUTReal.cpp compile le vrai SUT.cpp avec virtual injecté ; seul cet objet est instrumenté.
$(CXX) -std=c++17 $(CPPFLAGS) --coverage -c test/SUTReal.cpp -o build/SUTReal.o
# Implémentations des méthodes stub
$(CXX) -std=c++17 $(CPPFLAGS) -c test/SUTStub.cpp -o build/SUTStub.o

# Test : le code de test et la bibliothèque ne sont pas mesurés.
$(CXX) -std=c++17 $(CPPFLAGS) --include SUTStub.h -c test/test_sut.cpp -o build/test_sut.o
$(CXX) --coverage build/test_sut.o build/SUTStub.o build/SUTReal.o libcppdatasetutil.a -o build/test_sut
```
Consultez le [Makefile](Makefile) pour la compilation réelle.

```sh
git submodule update --init
make test       # compiler et exécuter les tests
make coverage   # lancer gcov ; échoue si la couverture des lignes de SUT.cpp est inférieure à 100 %
```
Nécessite g++ (C++17), make et gcov. CppDatasetUtil (sous-module dans
`third_party/CppDatasetUtil`) n'est utilisé que par les tests.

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
  Ici, les deux chemins de `Calc` sont couverts avec le vrai `Calc` et des
entrées positive / négative, et la branche d'exception de `Process` avec le vrai `Process` et
un `x` négatif.
- **Ne mesurez que le SUT.** Ajoutez `--coverage` uniquement lors de la
  compilation de `SUT.cpp` et de l'édition de liens. Inclure le code de test ou
  la bibliothèque dilue le chiffre (`make coverage` ne juge que `SUT.cpp`).
- **Jugez sur la couverture de lignes.** La couverture de branches de gcov
  inclut des éléments internes générés par le compilateur (exceptions,
  `std::string`) que les tests ne peuvent pas atteindre. Ici la couverture de
  branches est de 75,00 % bien que chaque branche du SUT soit couverte ;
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
| `test/dataset/*.yaml` | Cas de test (entrée, stubs, résultat attendu), un par fichier |
| `Makefile` | Compilation et contrôle de la couverture |
| `third_party/CppDatasetUtil` | Sous-module (tests uniquement) |

---

Version du document: 1.4.0
