# Guide d'intégration du format CRO dans un émulateur Amstrad CPC / CPC+

Révision 1 — 16/11/2026

**Public** : auteurs d'émulateurs (et de matériel) qui veulent ouvrir, charger et exécuter des fichiers **CRO** (*Containers ROMs*).

**Documents de référence** : `README.md` (vue d'ensemble) et `GuideCRO_ENG.md` (détail) du format CRO.

**Convention d'étiquettes** :

| Étiquette | Sens |
|---|---|
| **[SPEC]** | Défini par la spécification du format CRO. |
| **[PROPOSITION]** | Proposé dans ce guide, non normatif. À ne pas présenter comme faisant partie du format. |
| **[INFO]** | Information matérielle ou contextuelle, avec sa source. À vérifier si votre émulation en dépend finement. |

Les extraits de code C++17 de ce guide ont été compilés et testés ensemble. Ce sont des **références d'implémentation**, pas une bibliothèque.

---

## 1. Vue d'ensemble : le parcours d'un fichier CRO

```
Fichier .cro
   │
   ├─ 1. Lire et valider le conteneur (RIFF / « CRO »)           → §2
   ├─ 2. Choisir la machine (automatique par défaut, désactivable) → §3
   ├─ 3. Vérifier que l'interface ROM émulée sait tout adresser    → §4
   ├─ 4. Placer les ROMs dans l'interface (RPHY / RLOG / RTYP)     → §4
   ├─ 5. Si plusieurs groupes : brancher la sélection de groupe    → §5
   └─ 6. Réinitialiser et démarrer
```

Principe directeur : **le fichier décrit, l'émulateur place**. Un CRO ne dit pas *comment* ses ROMs seront atteintes (port, registre, commande). Cette interprétation relève de la machine et du matériel d'accès émulés (README, §6 « Hardware Neutrality »).

---

## 2. Lire un fichier CRO

### 2.1 Chunks utiles à un émulateur

**[SPEC]**

| Chunk | Niveau | Rôle | Pour l'émulateur |
|---|---|---|---|
| `GRRO` | racine | Groupe de ROMs | Unité de sélection ; au moins un attendu. |
| `GNUM` | `GRRO` | Numéro du groupe | Paramètre de la commande de groupe (§5). Défaut : rang du groupe. |
| `GMSK` | `GRRO` | Masque d'adresse | `adresse effective = adresse & GMSK`. Défaut : aucun masque. |
| `GLBL` | `GRRO` | Libellé du groupe | Informatif (affichage, menus). |
| `ROM ` | `GRRO` | Une ROM | Contient les chunks ci-dessous. |
| `RPHY` | `ROM ` | Numéro physique | Position dans la cartouche (pages de 16 Ko). |
| `RLOG` | `ROM ` | Numéro logique | Numéro de sélection vu du CPC (0–255). |
| `RTYP` | `ROM ` | Type | 0 LOW, 1 HIGH, 2 BANKABLE, 3 MF2. |
| `RID ` | `ROM ` | Identifiant | Informatif. |
| `RDT ` | `ROM ` | Données | Contenu binaire de la ROM. |

Dans le contexte du CPC+ la plupart de ces chunks sont **optionnels**. Seules les données (`RDT `) et leur position (`RPHY`) sont indispensables pour une cartouche Plus.

### 2.2 Règles de robustesse (à respecter impérativement)

1. **Signature** : `RIFF` à l'offset 0, `CRO ` à l'offset 8. Sinon, ce n'est pas un CRO.
2. **Taille du conteneur** : le champ à l'offset 4 vaut *taille du fichier − 8*. La fin réelle est donc `valeur + 8`. (Erreur classique : comparer l'offset courant à la valeur brute.)
3. **Little-endian** pour tous les entiers.
4. **Padding** : tout chunk dont la taille est impaire est suivi d'un octet de remplissage, **non compté** dans sa taille.
5. **Chunk inconnu = on saute, sans erreur**, à tous les niveaux (racine, `GRRO`, `ROM `). C'est la garantie d'extensibilité de RIFF et du format : des chunks seront ajoutés.
6. **Ne pas supposer d'ordre** entre chunks frères (sauf contrainte vérifiée). Un `RDT ` peut précéder son `RPHY`.
7. **Valeurs numériques sur 4 octets** : un chunk `GNUM`, `GMSK`, `RTYP`, `RLOG`, `RPHY` dont la taille déclarée n'est pas 4 est ignoré, jamais lu au-delà de sa taille.
8. **Bornes** : une taille de chunk qui dépasse son conteneur est une erreur de fichier (fichier tronqué), pas un motif de lecture hors tampon.
9. **Chaînes** (`GLBL`, `RID `) : non terminées par zéro, longueur = taille du chunk ; ne jamais les copier dans un tampon de taille fixe sans borne.
10. **Aucun groupe** dans le fichier : traiter comme une erreur explicite (pas un chargement « réussi » qui ne contient rien).

### 2.3 Code de référence

Modèle de données :

```cpp
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

// Identifiant du chunk d'indication de machine (PROPOSITION, nom provisoire, non normatif).
static const char* kMachineHintId = "GTGT";

struct CroRom {
    std::string id;                    // RID  (facultatif)
    std::optional<uint32_t> type;      // RTYP (facultatif) 0 LOW, 1 HIGH, 2 BANKABLE, 3 MF2
    std::optional<uint32_t> logical;   // RLOG (facultatif)
    std::optional<uint32_t> physical;  // RPHY (facultatif)
    std::vector<uint8_t> data;         // RDT
};
struct CroGroup {
    uint32_t number = 0;               // GNUM (défaut : rang du groupe dans le fichier)
    std::string label;                 // GLBL (facultatif)
    uint32_t mask = 0xFFFFFFFF;        // GMSK (défaut : aucun masque)
    uint32_t machineHint = 0;          // indication de machine (PROPOSITION), 0 = non spécifié
    std::vector<CroRom> roms;
};
struct CroFile { std::vector<CroGroup> groups; };
```

Analyse du fichier (tampon en mémoire) :

```cpp
static uint32_t rd32(const uint8_t* p) {
    return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24);
}
struct Chunk { char id[5]; const uint8_t* data; uint32_t size; };

// Lit l'en-tête d'un chunk à 'pos' dans [buf, buf+end). 'next' = chunk suivant (padding inclus).
static bool nextChunk(const uint8_t* buf, size_t end, size_t pos, Chunk& c, size_t& next) {
    if (pos + 8 > end) return false;
    memcpy(c.id, buf + pos, 4); c.id[4] = 0;
    c.size = rd32(buf + pos + 4);
    if (c.size > end - pos - 8) return false;           // taille déclarée > conteneur
    c.data = buf + pos + 8;
    next = pos + 8 + c.size + (c.size & 1);              // padding RIFF
    return true;
}
// Valeur numérique : la spécification impose 4 octets (uint32 little-endian).
static bool value32(const Chunk& c, uint32_t& v) {
    if (c.size != 4) return false;                       // taille inattendue : chunk ignoré
    v = rd32(c.data); return true;
}

bool parseCro(const uint8_t* buf, size_t len, CroFile& out, std::string& err) {
    if (len < 12 || memcmp(buf, "RIFF", 4) || memcmp(buf + 8, "CRO ", 4)) { err = "pas un fichier CRO"; return false; }
    size_t end = std::min<size_t>(len, size_t(rd32(buf + 4)) + 8);   // le champ vaut « taille du fichier - 8 »
    Chunk c, s, r; size_t next, sn, rn;
    for (size_t pos = 12; pos < end; pos = next) {
        if (!nextChunk(buf, end, pos, c, next)) { err = "chunk de premier niveau tronqué"; return false; }
        if (strcmp(c.id, "GRRO")) continue;                          // chunk racine inconnu : ignoré
        CroGroup g; g.number = uint32_t(out.groups.size());
        for (size_t sp = 0; sp < c.size; sp = sn) {
            if (!nextChunk(c.data, c.size, sp, s, sn)) { err = "sous-chunk GRRO tronqué"; return false; }
            uint32_t v;
            if      (!strcmp(s.id, "GNUM")) { if (value32(s, v)) g.number = v; }
            else if (!strcmp(s.id, "GMSK")) { if (value32(s, v)) g.mask = v; }
            else if (!strcmp(s.id, "GLBL")) g.label.assign((const char*)s.data, s.size);
            else if (!strcmp(s.id, kMachineHintId)) { if (value32(s, v)) g.machineHint = v; }
            else if (!strcmp(s.id, "ROM ")) {
                CroRom rom;
                for (size_t rp = 0; rp < s.size; rp = rn) {
                    if (!nextChunk(s.data, s.size, rp, r, rn)) { err = "sous-chunk ROM tronqué"; return false; }
                    if      (!strcmp(r.id, "RID ")) rom.id.assign((const char*)r.data, r.size);
                    else if (!strcmp(r.id, "RTYP")) { if (value32(r, v)) rom.type = v; }
                    else if (!strcmp(r.id, "RLOG")) { if (value32(r, v)) rom.logical = v; }
                    else if (!strcmp(r.id, "RPHY")) { if (value32(r, v)) rom.physical = v; }
                    else if (!strcmp(r.id, "RDT ")) rom.data.assign(r.data, r.data + r.size);
                    // tout autre sous-chunk : ignoré
                }
                g.roms.push_back(std::move(rom));
            }
            // tout autre sous-chunk de GRRO : ignoré
        }
        out.groups.push_back(std::move(g));
    }
    if (out.groups.empty()) { err = "aucun groupe (GRRO) dans le fichier"; return false; }
    return true;
}
```

**Politique pour `RPHY` absent** — **[PROPOSITION]** : utiliser le rang de la ROM dans son groupe (0, 1, 2…). C'est ce que fait le code de placement du §4. Un matériel peut choisir de refuser la ROM, mais il ne doit alors **pas** réussir silencieusement : signaler à l'utilisateur qu'une ROM n'a pas été chargée.

---

## 3. Choisir la machine avant l'exécution

Un CRO est volontairement **neutre vis-à-vis du matériel**. Contrairement à un `.cpr` (qui implique un CPC+), l'extension `.cro` ne dit rien de la machine visée. L'émulateur doit donc décider, ou demander.

### 3.1 Pourquoi l'automatisme doit être actif par défaut

- **Les utilisateurs déposent un fichier sans regarder la configuration.** Si la machine courante ne convient pas, le résultat (ROM invisible, cartouche ignorée, plantage) est perçu comme une panne de l'émulateur ou du fichier.
- **L'extension ne peut pas servir d'indice.** Seuls le contenu et, s'il existe, le chunk d'indication de machine (§3.4) renseignent.
- **L'asymétrie des coûts** : une bascule automatique erronée se corrige d'un clic (et une notification l'explique) ; ne pas basculer sur un contenu qui exige une autre machine laisse l'utilisateur sans piste.
- **C'est l'usage existant** : les émulateurs basculent déjà sur un CPC+ quand on leur donne un `.cpr`.

L'automatisme est donc la valeur par défaut. Il doit toutefois rester **désactivable** (§3.2).

### 3.2 Options à exposer à l'utilisateur

| Option | Valeurs | Défaut |
|---|---|---|
| **Sélection de la machine au chargement d'un CRO** | **Auto** (bascule et informe) · **Demander** (propose, confirmation) · **Garder la machine courante** | **Auto** |
| **Ignorer l'indication de machine du fichier** | oui / non | non |

« Ignorer l'indication » est utile quand l'indication est fausse, périmée ou non fiable : l'émulateur retombe alors sur le comportement sans indice (§3.3, étapes 3 et 4).

### 3.3 Pourquoi on peut vouloir rester sur une machine donnée

Une machine imposée ne doit **jamais** être écrasée contre la volonté de l'utilisateur. Cas légitimes :

- **Tester sous contraintes réelles** : un 464+ ou une GX4000 n'a que 64 Ko de RAM, là où un 6128+ en a 128 Ko. Un développeur qui vise le 464+ veut voir son programme échouer ou se restreindre comme sur la vraie machine. Une GX4000 n'a de plus ni clavier ni lecteur.
- **Vérifier une compatibilité** : tester le même contenu sur plusieurs modèles, un à la fois.
- **Matériel d'extension configuré** : l'utilisateur a réglé son émulation (carte ROM, extension dédiée) ; basculer la détruirait.
- **Session en cours** : un changement de machine implique un **reset**. La bascule automatique efface l'état courant.
- **Conditions imposées** : démonstrations, tournois, enregistrements de référence.
- **Indication erronée** dans un fichier tiers.

### 3.4 Chunk d'indication de machine — **[PROPOSITION]**

> Ce chunk **n'existe pas encore** dans la spécification CRO. Le nom est provisoire. Il est décrit ici pour que les émulateurs puissent l'anticiper. Un lecteur qui l'ignore reste conforme.

| Propriété | Valeur proposée |
|---|---|
| Identifiant | `GTGT` (provisoire) |
| Emplacement | Dans `GRRO`, à côté de `GLBL` / `GMSK` |
| Taille | 4 octets, uint32 little-endian |
| Contenu | **Masque de bits** : « machines pour lesquelles ce groupe est prévu ou validé » |
| Numéros de bits | Ceux du champ « CPC type » des snapshots SNA : 0 = 464, 1 = 664, 2 = 6128, 4 = 6128+, 5 = 464+, 6 = GX4000 (bit 3 et bits ≥ 7 réservés) |
| Valeur 0 / chunk absent | Non spécifié |
| Bits inconnus | Ignorés |

**Règles** :

1. **Purement informatif.** Un lecteur ne doit **jamais refuser** un CRO à cause de ce chunk.
2. Il exprime une **préférence de l'auteur** (« prévu ou validé sur »), pas une exigence technique : un programme peut très bien détecter la machine et s'adapter.
3. Il décrit un **modèle de machine**, jamais le matériel d'accès (carte ROM, extension, cartouche). Le matériel d'accès relève de la configuration d'émulation (§4).
4. Si plusieurs groupes portent des indications différentes, l'émulateur suit celle du groupe qu'il active en premier (le premier du fichier).

### 3.5 Ordre de résolution

| Étape | Source | Comportement |
|---|---|---|
| 1 | Réglage « Garder la machine courante » | Rien ne change. |
| 2 | Indication de machine du fichier (sauf option « ignorer ») | Si la machine courante est dans le masque : rien ne change. Sinon, bascule (ou demande) vers le modèle **le plus capable** du masque. |
| 3 | Heuristique sur le contenu | **Suggestion avec confirmation**, jamais de bascule silencieuse. |
| 4 | Rien d'exploitable | Machine courante conservée. |

**Choix du modèle dans le masque : « qui peut le plus peut le moins ».** Ordre recommandé : 6128+, 6128, 464+, 664, 464, GX4000. Le 6128+ (128 Ko de RAM, lecteur, ASIC) fait tourner tout ce que font un 464+ ou une GX4000 : l'émulateur évite donc ces deux modèles quand le choix est libre. Cet ordre s'applique **à l'intérieur de ce que l'auteur a déclaré** : si le masque ne contient que le 464+, on prend le 464+.

**Heuristique (étape 3)** : groupes de 32 pages ou moins, `GMSK` ≤ `0x7FFFF`, `RPHY` ≤ 31 et au moins une ROM `BANKABLE` évoquent une cartouche Plus. Il s'agit d'un **indice faible** (le bankable fonctionne aussi sur CPC classique) ; elle ne doit déclencher qu'une proposition.

### 3.6 Code de référence

```cpp
enum Model { CPC464 = 0, CPC664 = 1, CPC6128 = 2, CPC6128Plus = 4, CPC464Plus = 5, GX4000 = 6 };  // numérotation du champ « CPC type » des SNA
constexpr uint32_t bit(Model m) { return 1u << m; }
constexpr uint32_t kKnownModels = bit(CPC464) | bit(CPC664) | bit(CPC6128) | bit(CPC6128Plus) | bit(CPC464Plus) | bit(GX4000);
constexpr bool isPlus(Model m) { return m == CPC6128Plus || m == CPC464Plus || m == GX4000; }

enum class AutoMode { Auto, Ask, Keep };           // Auto = défaut
struct MachineOptions {
    AutoMode mode = AutoMode::Auto;                // « Garder la machine » = Keep
    bool ignoreHint = false;                       // ignorer le chunk d'indication de machine
};
struct Decision { std::optional<Model> target; bool needConfirm = false; std::string why; };

// Indice FAIBLE : contenu typique d'une cartouche Plus (jamais de bascule silencieuse sur cette seule base).
static bool looksLikePlusCartridge(const CroFile& f) {
    bool bankable = false;
    for (const CroGroup& g : f.groups) {
        if (g.mask > 0x7FFFF) return false;
        for (size_t i = 0; i < g.roms.size(); ++i) {
            if (g.roms[i].physical.value_or(uint32_t(i)) > 31) return false;
            if (g.roms[i].type == 2u) bankable = true;
        }
    }
    return bankable;
}

Decision chooseMachine(const CroFile& f, Model cur, const MachineOptions& o) {
    Decision d;
    if (o.mode == AutoMode::Keep) { d.why = "mode « garder la machine »"; return d; }
    uint32_t hint = (!o.ignoreHint && !f.groups.empty()) ? (f.groups.front().machineHint & kKnownModels) : 0;
    if (hint == 0) {
        if (!isPlus(cur) && looksLikePlusCartridge(f)) {
            d.target = CPC6128Plus; d.needConfirm = true; d.why = "contenu typique d'une cartouche Plus (heuristique)";
        } else d.why = "aucune indication exploitable : machine inchangée";
        return d;
    }
    if (hint & bit(cur)) { d.why = "la machine courante figure parmi les machines visées"; return d; }
    static const Model preference[] = { CPC6128Plus, CPC6128, CPC464Plus, CPC664, CPC464, GX4000 };  // « qui peut le plus peut le moins »
    for (Model m : preference) if (hint & bit(m)) { d.target = m; break; }
    d.needConfirm = (o.mode == AutoMode::Ask);
    d.why = "machine visée par l'indication du fichier";
    return d;
}
```

### 3.7 Expérience utilisateur

- En mode **Auto** : basculer, puis afficher une notification non bloquante (« Machine changée : CPC 6128+ — indiquée par le fichier. Annuler ? »).
- Rendre le **reset** explicite : changer de machine redémarre l'émulation.
- Mémoriser le choix de l'utilisateur au niveau du réglage, pas du fichier.
- Ne jamais modifier le fichier.

---

## 4. Intégrer les ROMs : interfaces ROM, limites matérielles, extension dédiée

### 4.1 Le modèle : une « interface ROM » émulée

Une machine réelle atteint ses ROMs par un **mécanisme** (registre de sélection, pages de cartouche, carte d'extension). Pour rester neutre, ne codez pas « le CPC+ » en dur : modélisez l'**interface ROM** et ses capacités. Le CRO fournit les numéros ; l'interface dit ce qu'elle sait en faire.

### 4.2 Interfaces ROM à connaître

| Interface | Capacité | Remarques |
|---|---|---|
| ROM internes de la machine | ROM basse (système) et ROM haute(s) intégrées | Le CRO peut les remplacer ou les compléter. |
| **Cartouche CPC+ / GX4000** | **32 pages de 16 Ko (512 Ko)** : adresse sur 19 bits = 14 bits de page + 5 bits de sélection | Au-delà : groupes (§5). **[INFO]** Guide CRO. |
| **Carte ROM d'extension classique** | Jusqu'à 256 numéros (port de sélection `&DFxx`) | Le décodage dépend de la carte (§4.4). |
| **Extension dédiée (hypothèse)** | Choisie par le concepteur : par exemple 256 ROMs ou plus, port de sélection redéfini | Peut **court-circuiter** le système de cartouche et rendre RLOG et RPHY équivalents. |

Un émulateur capable de toutes les générations porte plusieurs interfaces ; **la machine émulée en active une ou plusieurs**.

### 4.3 Interprétation de RTYP / RLOG / RPHY selon l'interface

| Champ | Cartouche CPC+ | Carte ROM classique | Extension dédiée |
|---|---|---|---|
| **RPHY** | Page dans la fenêtre de 32 (0–31). **Champ de placement décisif.** | Ignoré. | Selon le concepteur (souvent confondu avec RLOG). |
| **RLOG** | Numéro logique soumis à la conversion de l'ASIC (§4.4) | Numéro de ROM sur le port de sélection (0–255) | Numéro de ROM sur le port redéfini |
| **RTYP** | LOW / BANKABLE : candidates à la ROM basse (via RMR2) ; HIGH : zone haute | LOW : ROM basse ; HIGH : ROM haute | Selon le concepteur |

L'interprétation exacte des types est affaire d'émulation. Les champs sont **faits pour être interprétés par le matériel** (README §6). Un même fichier doit pouvoir servir plusieurs interfaces.

À titre d'exemple, l'import d'un CPR par CROMANAGER produit : les 8 premières pages en `BANKABLE`, les suivantes en `HIGH`, `RPHY` = numéro de page, et `RLOG` = 7 pour la page 3 (équivalent AMSDOS).

### 4.4 Limitations de l'intégration à modéliser

- **Conversion du bit 7 sur CPC+** — **[INFO]** *Guide CRO ; à confirmer dans les spécifications Arnold V* : bit 7 du numéro de ROM à 1 → adresse directement la page de cartouche (bits 0–4) ; bit 7 à 0 → conversion de compatibilité : ROM logique 7 → page 3, autres valeurs → page 1. Un programme « ancienne génération » ne voit donc que deux pages via les numéros logiques.
- **Positions de la ROM basse** — **[INFO]** : RMR2 permet de placer la ROM basse à `&0000`, `&4000` ou `&8000` ; la zone `&C000` est celle de la ROM haute. Les 8 premières pages sont celles qui peuvent servir de ROM basse.
- **Initialisation par le firmware** — **[INFO]** *Guide CRO* : le système n'initialise qu'un petit nombre de ROMs au démarrage (par exemple jusqu'à 15 sur 6128, quand 256 numéros sont adressables). Une ROM de numéro élevé n'est pas initialisée par le système : le programme doit l'appeler explicitement.
- **Décodage du port de sélection** — **[INFO]** *CPCWiki, SYMBiFACE II* : certaines extensions ne décodent que les 5 bits de poids faible et/ou une adresse partielle ; les numéros se « replient » (n ≡ n mod 32) et peuvent masquer les pages de cartouche. L'émulation doit donc **porter le masque de décodage du matériel émulé**, pas supposer un décodage complet.
- **ROM absente (« norom »)** : lecture à `0` sur toutes les adresses. Les « trous » laissés par des `RPHY` manquants se comportent ainsi.
- **Doublons de RLOG** : deux ROMs de même numéro logique dans des groupes différents ne coexistent pas. Un seul groupe est actif à la fois (§5) ; dans un même groupe, signaler le conflit.
- **Capacité** : si le CRO dépasse ce que l'interface sait contenir, ne jamais tronquer en silence.

### 4.5 Hypothèse : matériel d'extension dédié

En émulation, l'utilisateur ne sait pas toujours s'il possède (virtuellement) le matériel qu'il faut. Un CRO de 256 ROMs lancé sur un CPC+ standard exige une extension qui redéfinit la sélection. Deux principes :

1. **Le fichier n'embarque pas cette information.** Le CRO reste neutre.
2. **L'émulateur fait un contrôle mécanique** : il compare les numéros du fichier aux capacités de l'interface émulée. Si ça ne rentre pas, il le dit et propose d'activer une interface adaptée.

Déclarer les capacités de chaque interface :

```cpp
// Ce que l'interface ROM émulée sait adresser (voir §5 du guide).
struct RomInterface {
    const char* name;
    uint32_t romNumbers;     // numéros de ROM sélectionnables (32 : cartouche Plus ; 256 : extension dédiée...)
    uint32_t windowPages;    // pages de 16 Ko visibles simultanément (32 = fenêtre de 512 Ko)
    bool     groupSwitch;    // commande de changement de groupe disponible ?
};
struct FitReport { bool ok = true; std::vector<std::string> problems; };

// Contrôle MÉCANIQUE : les numéros du fichier sont-ils adressables par l'interface émulée ?
FitReport checkFit(const CroFile& f, const RomInterface& hw) {
    FitReport rep;
    if (f.groups.size() > 1 && !hw.groupSwitch)
        rep.problems.push_back("plusieurs groupes, mais l'interface n'a pas de commande de groupe : seul le premier est accessible");
    for (const CroGroup& g : f.groups)
        for (size_t i = 0; i < g.roms.size(); ++i) {
            const CroRom& r = g.roms[i];
            uint32_t phys = r.physical.value_or(uint32_t(i));
            if (phys >= hw.windowPages)
                rep.problems.push_back("groupe " + std::to_string(g.number) + " : RPHY " + std::to_string(phys) + " hors fenêtre de " + std::to_string(hw.windowPages) + " pages");
            if (r.logical && *r.logical >= hw.romNumbers)
                rep.problems.push_back("groupe " + std::to_string(g.number) + " : RLOG " + std::to_string(*r.logical) + " non adressable (" + hw.name + " : " + std::to_string(hw.romNumbers) + " numéros)");
        }
    rep.ok = rep.problems.empty();
    return rep;
}
```

Conduite à tenir quand `checkFit` signale des problèmes :

| Situation | Proposition à l'utilisateur |
|---|---|
| Numéros hors capacité (`RLOG` 200 sur une interface à 32 numéros) | « Ce fichier demande une extension de 256 ROMs. L'activer ? » |
| Plusieurs groupes sans commande de groupe | « Seul le premier groupe est accessible. Choisir un groupe dans le menu, ou activer la sélection de groupe ? » |
| Refus de l'utilisateur | Charger ce qui rentre **en l'indiquant**, ou annuler. Jamais de troncature silencieuse. |

Ce contrôle ne détecte pas un programme qui attendrait une interface particulière tout en restant dans les limites (par exemple 32 ROMs). C'est une limite assumée.

---

## 5. Plusieurs groupes : sélection de groupe

### 5.1 Le modèle : fenêtre de 32 ROMs (512 Ko)

Un groupe `GRRO` se présente au CPC+ comme une **fenêtre de 32 ROMs** (512 Ko, 19 bits d'adresse). La sélection de groupe **déplace cette fenêtre** dans la mémoire des ROMs, à la manière d'une segmentation. « Qui peut le plus peut le moins » : un groupe de moins de 32 ROMs est le même objet, avec une partie utile plus courte ; le masque `GMSK` limite ou répète le contenu.

Pour chaque groupe, l'émulateur retient trois valeurs :

- `Id` = `GNUM` ;
- `Base` = adresse (dans l'espace des ROMs) de la page 0 du groupe ;
- `Mask` = `GMSK`.

**Adresse effective = `(adresse & Mask) + Base`.**

Le **groupe actif au démarrage** est le premier groupe du fichier (pas forcément `GNUM` = 0).

Intérêt des groupes de 8 ROMs plutôt qu'un seul de 32 : seules les 8 premières pages peuvent servir de ROM basse ; plusieurs petits groupes permettent d'exploiter cette souplesse **[INFO]** *Guide CRO*.

### 5.2 Calcul des bases (exemple chiffré)

Fichier de l'exemple du Guide CRO, plus un troisième groupe avec masque :

| Groupe | `GNUM` | `RPHY` présents | `GMSK` | Pages occupées | `Base` |
|---|---|---|---|---|---|
| 1er | 0 | 0, 1, 4, 6 | `0x7FFFF` | 7 (jusqu'à `RPHY` 6) | `0x00000` |
| 2e | 1 | 0, 2, 4 | `0x7FFFF` | 5 (jusqu'à `RPHY` 4) | `0x1C000` |
| 3e | 5 | 0, 1 | `0x07FFF` | 2 | `0x30000` |

Règle : `Base` du groupe suivant = `Base` + (`RPHY` max + 1) × 16 Ko. Les `RPHY` manquants laissent des trous qui se lisent à 0.

Lectures dans ce fichier (adresses cartouche) :

| Groupe actif | Lecture à | Résultat |
|---|---|---|
| 0 | `0x04000` | ROM `RPHY` 1 du groupe 0 |
| 0 | `0x08000` | Trou (`RPHY` 2 absent) → `0` |
| 1 | `0x08000` | ROM `RPHY` 2 du groupe 1 (flash `0x1C000 + 0x8000`) |
| 5 | `0x08000` | `0x08000 & 0x7FFF = 0` → **repliement** sur la ROM `RPHY` 0 du groupe 5 |

Le code de placement :

```cpp
constexpr uint32_t kPage = 16384;

struct PlacedGroup { uint32_t number, base, mask; };
struct Layout { std::vector<PlacedGroup> groups; std::vector<uint8_t> flash; };

// Place chaque ROM à : base du groupe + RPHY * 16 Ko.
// Base du groupe suivant : base + (RPHY max + 1) * 16 Ko  (les RPHY absents laissent des « trous » de 16 Ko).
// RPHY absent : on prend le rang de la ROM dans le groupe (RECOMMANDATION, à valider par l'auteur du format).
bool layoutCro(const CroFile& f, uint32_t capacityBytes, Layout& L, std::string& err) {
    uint32_t base = 0;
    for (const CroGroup& g : f.groups) {
        uint32_t maxPhys = 0; bool any = false;
        for (size_t i = 0; i < g.roms.size(); ++i) {
            const CroRom& r = g.roms[i];
            if (r.data.empty()) continue;
            uint32_t phys = r.physical.value_or(uint32_t(i));
            uint64_t end = uint64_t(base) + uint64_t(phys) * kPage + r.data.size();
            if (end > capacityBytes) { err = "le CRO dépasse la capacité de l'interface ROM émulée"; return false; }
            if (L.flash.size() < end) L.flash.resize(end, 0x00);   // trou = « norom » = 0 partout
            std::copy(r.data.begin(), r.data.end(), L.flash.begin() + base + phys * kPage);
            maxPhys = std::max(maxPhys, phys); any = true;
        }
        L.groups.push_back({g.number, base, g.mask});
        if (any) base += (maxPhys + 1) * kPage;
    }
    return true;
}
```

### 5.3 Protocole de commutation (système PicoGX) — **[PROPOSITION]**

> Le sélecteur de bloc de 512 Ko de la PicoGX, déjà documenté, ne propose que 3 positions fixes. Les commandes ci-dessous généralisent ce principe aux groupes d'un CRO. Au moment de la rédaction, elles sont **proposées** au concepteur de la carte et **ne font pas partie** de sa documentation publique. Elles servent ici de **protocole de référence** pour une émulation.

**Principe de communication (documenté)** : une cartouche n'a pas de ligne d'écriture. Tout passe par des **lectures d'adresses** :

1. lecture de `&133C`, puis de `&25C4`, **consécutives, sans aucune autre lecture de cartouche entre elles** ;
2. l'adresse lue **ensuite** est le **numéro de commande** ;
3. le code qui émet la séquence doit s'exécuter **en RAM**, sinon les lectures d'instructions s'intercalent.

Si la bank 0 de la cartouche est mappée à `&4000` ou `&8000`, ajouter ce décalage à **toutes** les adresses (par exemple `&533C` et `&65C4` pour `&4000`).

**Commandes proposées** :

| Commande | N° | Paramètre | Effet |
|---|---|---|---|
| `CMD_GROUPSELECT` | `0x10` | Lecture suivante : **octet de poids faible de l'adresse = `GNUM`** (0–255) | Active le groupe de ce `GNUM`. Commutation immédiate. |
| `CMD_GROUPQUERY` | `0x11` | aucun | Les **2 lectures cartouche suivantes** renvoient : le `GNUM` actif, puis le statut. Ensuite, lectures normales. |

**Statuts** (dernière commande de groupe) :

| Code | Nom | Sens |
|---|---|---|
| `0x00` | OK | Exécutée (valeur initiale). |
| `0x01` | UNKNOWN_ID | `GNUM` absent du fichier ; **le groupe actif ne change pas**. |
| `0x02` | NO_CRO | Aucun groupe chargé. |

**Propriétés** :

- Aucune commutation sur **lecture isolée** : il faut l'armement complet, la commande, puis le paramètre.
- Un `GNUM` inconnu n'altère jamais l'état.
- Limite : `GNUM` de 0 à 255.
- Les numéros `0x10` et `0x11` doivent être confirmés avec le concepteur de la carte (largeur de décodage du numéro de commande, numéros réellement libres).

**Interactions à traiter** :

- **Sélecteur de bloc 512 Ko de la PicoGX** (lectures de `&3FFC..&3FFF` dans la bank 0, cartouches > 512 Ko) : sur un CRO, le **désactiver**. Sinon les 4 derniers octets de la ROM 0 deviennent illisibles comme données.
- **Sessions de sauvegarde** (commandes 5/6/7 : la bank 0 est remplacée par la sauvegarde) : ignorer `0x10` et `0x11` tant qu'une session est ouverte.
- **États sauvegardés** (*save states*) : inclure le groupe actif, le statut, l'état de la machine d'armement et le compteur de réponse.

**Pour l'émulateur**, deux points d'attention :

- Compter comme « lecture de cartouche » **toute** lecture qui atteint la cartouche, y compris la lecture d'instruction à `&0038` lors d'une interruption quand la bank 0 est mappée en `&0000`. Reproduisez fidèlement, ne filtrez pas.
- Pas d'interface de groupe ? Offrez un **sélecteur de groupe dans l'interface de l'émulateur** (équivalent de `select(i)` ci-dessous).

### 5.4 Code de référence côté émulateur

```cpp
constexpr uint32_t kArm1 = 0x133C, kArm2 = 0x25C4;          // séquence d'armement (adresses cartouche)
constexpr uint8_t  kCmdGroupSelect = 0x10, kCmdGroupQuery = 0x11;   // PROPOSITION
enum GroupStatus : uint8_t { StOk = 0x00, StUnknownId = 0x01, StNoCro = 0x02 };

class CroCartridge {
public:
    explicit CroCartridge(Layout l) : L(std::move(l)) { if (!L.groups.empty()) select(0); else status = StNoCro; }

    // 'a' = adresse CARTOUCHE : adresse CPU moins l'offset où la bank 0 est mappée (0, &4000 ou &8000).
    uint8_t read(uint32_t a) {
        switch (st) {
        case WaitGroup: st = Idle; onGroup(uint8_t(a)); return data(a);   // paramètre : octet bas = GNUM
        case WaitCmd:   onCommand(uint8_t(a));          return data(a);   // commande : adresse = numéro
        case Got1:      st = (a == kArm2) ? WaitCmd : (a == kArm1 ? Got1 : Idle); return data(a);
        case Idle:      if (a == kArm1) st = Got1; break;
        }
        if (queryPending) { --queryPending; return queryPending ? curId : status; }   // réponse GROUPQUERY
        return data(a);
    }
private:
    enum State { Idle, Got1, WaitCmd, WaitGroup } st = Idle;
    Layout L; uint32_t curBase = 0, curMask = 0xFFFFFFFF; uint8_t curId = 0, status = StOk, queryPending = 0;

    uint8_t data(uint32_t a) const {                          // adresse effective = (a & GMSK) + base
        uint64_t off = uint64_t(a & curMask) + curBase;
        return off < L.flash.size() ? L.flash[off] : 0x00;    // « norom » : 0 sur toutes les adresses
    }
    void select(size_t i) { curBase = L.groups[i].base; curMask = L.groups[i].mask; curId = uint8_t(L.groups[i].number); }
    void onCommand(uint8_t cmd) {
        switch (cmd) {
        case kCmdGroupSelect: st = WaitGroup; break;
        case kCmdGroupQuery:  queryPending = 2; st = Idle; break;
        default:              st = Idle; break;               // autre commande : hors de ce module
        }
    }
    void onGroup(uint8_t n) {
        if (L.groups.empty()) { status = StNoCro; return; }
        for (size_t i = 0; i < L.groups.size(); ++i)
            if (L.groups[i].number == n) { select(i); status = StOk; return; }
        status = StUnknownId;                                 // GNUM inconnu : état inchangé
    }
};
```

### 5.5 Exemple côté programme Z80

Code exécuté **depuis la RAM**, bank 0 mappée en `&0000` dans cet exemple. Si elle est mappée en `&4000` ou `&8000`, ajouter ce décalage à toutes les adresses (`&533C`, `&65C4`, `&4010`, et `B` = `&40` pour le paramètre).

```z80
Contact_Addr1  equ &133C
Contact_Addr2  equ &25C4
CmdGroupSelect equ &10
CmdGroupQuery  equ &11

; Bascule vers un groupe.  Entrée : A = GNUM (0..255)
SelectGroup:
        di
        ld   e,a                 ; sauvegarde du GNUM
        ld   bc,CmdGroupSelect
        ld   a,(Contact_Addr1)
        ld   a,(Contact_Addr2)
        ld   a,(bc)              ; commande GROUPSELECT
        ld   b,0                 ; B = 0 : bank 0 en &0000
        ld   c,e                 ; C = GNUM
        ld   a,(bc)              ; paramètre : la commutation est immédiate
        ei
        ret

; Interroge le groupe actif.  Sortie : D = GNUM actif, E = statut
QueryGroup:
        di
        ld   bc,CmdGroupQuery
        ld   a,(Contact_Addr1)
        ld   a,(Contact_Addr2)
        ld   a,(bc)              ; commande GROUPQUERY
        ld   hl,&0000            ; n'importe quelle adresse de la bank 0
        ld   d,(hl)              ; 1re lecture : GNUM actif
        ld   e,(hl)              ; 2e lecture : statut
        ei
        ret
```

Utilisation : passer du groupe 0 au groupe 1, puis vérifier.

```z80
        ld   a,1
        call SelectGroup
        call QueryGroup          ; D = 1 attendu
        ld   a,e
        or   a
        jr   nz,GroupeInconnu    ; statut ≠ 0 : le groupe demandé n'existe pas
```

Le `di` / `ei` protège la séquence d'une interruption qui insèrerait une lecture de cartouche entre les deux adresses d'armement ; restaurez l'état précédent des interruptions si votre programme les avait déjà coupées.

---

## 6. Cas pratiques au glisser-déposer

| Situation | Mode Auto (défaut) | Mode Demander | Mode Garder |
|---|---|---|---|
| CRO avec indication « Plus », machine courante 464 | Bascule sur 6128+, notification | Propose la bascule | Charge, avertit si problème de capacité |
| CRO avec indication « 464+ » seul, machine courante 6128+ | Bascule sur 464+ (choix dans le masque) | Propose | Charge |
| CRO avec indication contenant la machine courante | Rien ne change | Rien ne change | Rien ne change |
| CRO sans indication, contenu typique d'une cartouche Plus, machine classique | Propose le 6128+ (confirmation) | Propose | Charge |
| CRO sans indication ni indice | Machine courante | Machine courante | Machine courante |
| Option « ignorer l'indication » activée | Retombe sur l'heuristique (confirmation) | Idem | Rien |
| CRO dont les numéros dépassent l'interface | Propose d'activer l'extension ou de charger partiellement, **sans silence** | Idem | Idem |
| CRO de plusieurs groupes sur interface sans commande de groupe | Premier groupe actif, sélecteur de groupe proposé | Idem | Idem |

---

## 7. Liste de contrôle de conformité

Votre implémentation doit, au minimum :

- [ ] Refuser un fichier sans `RIFF` + `CRO ` ; refuser un fichier sans aucun `GRRO`.
- [ ] Utiliser `taille + 8` comme fin de fichier.
- [ ] Gérer le padding des chunks de taille impaire.
- [ ] Sauter les chunks inconnus à la racine, dans `GRRO` et dans `ROM `, y compris de taille impaire.
- [ ] Charger un CRO dont les chunks facultatifs (`GNUM`, `GMSK`, `GLBL`, `RID `, `RTYP`, `RLOG`) sont absents.
- [ ] Charger un CRO dont `RDT ` précède `RPHY`.
- [ ] Ignorer une valeur de taille ≠ 4 sans désynchroniser la lecture.
- [ ] Échouer proprement sur un fichier tronqué.
- [ ] Ne jamais perdre silencieusement une ROM (signaler tout rejet ou toute troncature).
- [ ] Appliquer `(adresse & GMSK) + Base` à chaque lecture de cartouche.
- [ ] Lire à `0` les trous et les ROMs absentes.
- [ ] Exposer les options du §3.2 ; ne jamais changer de machine sans en informer l'utilisateur.
- [ ] Si la sélection de groupe est implémentée : armement strict (`&133C` puis `&25C4` consécutives), `GNUM` inconnu sans effet sur l'état, statut cohérent.

---

## 8. Statut des éléments et points ouverts

| Élément | Statut |
|---|---|
| Format CRO, chunks, règles de lecture | **[SPEC]** |
| Chunk d'indication de machine (`GTGT`, bits SNA) | **[PROPOSITION]**, nom provisoire, à valider par l'auteur du format |
| Politique `RPHY` absent → rang dans le groupe | **[PROPOSITION]** |
| Commandes `0x10` / `0x11`, statuts | **[PROPOSITION]**, numéros à confirmer avec le concepteur de la PicoGX |
| Interfaces ROM, conversion bit 7, RMR2, décodage | **[INFO]**, à confirmer dans les spécifications matérielles |

Points ouverts :

1. Largeur de décodage du numéro de commande côté PicoGX (risque de repliement de `0x10` sur `0x00`).
2. Règle de calcul de `Base` : `RPHY` max + 1 (ce guide) ou nombre de ROMs du groupe. Les deux coïncident quand les `RPHY` sont contigus depuis 0.
3. `GNUM` limité à 0–255 par le paramètre d'un octet.
4. Nom et valeur définitifs du chunk d'indication de machine.

---

## 9. Références

- Format CRO : `README.md` et `GuideCRO_ENG.md` (auteur du format).
- PicoGX, protocole de communication et sélecteur de bloc : `https://github.com/Neo2003/PicoGX` (`Programming.md`).
- Snapshots (champ « CPC type ») : `https://www.cpcwiki.eu/index.php/Snapshot`.
- ROMs et sélection : `https://www.cpcwiki.eu/index.php/ROM`.
- Spécifications ASIC / Arnold V : `https://www.cpcwiki.eu/index.php/Arnold_V_Specs_Revised`.
- Décodage partiel du port de sélection (exemple) : `https://oldwiki.cpcwiki.eu/index.php/SYMBiFACE_II:Rewriteable_roms`.
