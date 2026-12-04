# Cartouche de validation CRO de 4 Mio

Ouvrir `Diagnostic-CRO-4Mio.cro` sur un CPC Plus ou une GX4000. Le diagnostic commence automatiquement. Ses résultats s’affichent sur l’écran du CPC pendant les lectures. Avec CPCSyntaxError, on peut aussi le lancer depuis la racine du dépôt.

```sh
./build/cpcse --load examples/cro-4mib/Diagnostic-CRO-4Mio.cro
```

Le fichier contient **4 194 304 octets de ROM**, répartis en huit groupes `GRRO` de 32 pages de 16 Kio. Les en-têtes et métadonnées RIFF portent sa taille sur disque à **4 211 708 octets**. Chaque groupe occupe la même fenêtre matérielle de 512 Kio. Le test utilise la commutation depuis le Z80 et fonctionne avec la carte virtuelle 256 pages désactivée.

## Lire l’écran

| Indication | Opération vérifiée sur le CPC |
|---|---|
| `SEL/ID` | Le Z80 sélectionne le groupe et interroge le contrôleur. Le numéro retourné doit correspondre au groupe demandé, avec un statut nul. |
| `ROM 00-0F` et `ROM 10-1F` | Le Z80 sélectionne chaque page via le port `&DFxx` et lit une signature de quatre octets à `&FFE0`. Elle identifie le groupe et la page. Les numéros affichés sont hexadécimaux. |
| `XOR 16K` | Pour chaque page, le Z80 lit les 16 384 octets de `&C000` à `&FFFF`. Leur XOR doit valoir zéro. Ce contrôle détecte toute modification d’un seul octet. Plusieurs modifications peuvent se compenser. |
| `GNUM ABSENT` | Une demande pour le groupe absent `&FE` doit conserver le groupe 0 et retourner le statut `&01`. Une nouvelle sélection valide doit rétablir le statut `&00`. |
| `CONTACT INTERROMPU` | Une lecture de cartouche supplémentaire à `&0038` entre les deux lectures d’armement doit annuler la tentative de sélection. |

Chaque case passe à `OK` quand le test réussit. Après 256 pages contrôlées et un retour confirmé du groupe 7 au groupe 0, l’écran affiche `PASS`. Le premier écart arrête le diagnostic avec `ECHEC`, le groupe et la page en cours.

## Correspondance avec le guide d’intégration

Chaque groupe a un numéro `GNUM` de 0 à 7, un libellé et un masque `GMSK` de `&7FFFF`. Ses pages ont toutes un `RPHY` compris entre 0 et 31 et un type `BANKABLE`. Le premier groupe du fichier est le groupe 0. Le champ facultatif et expérimental `GTGT=&70` indique les deux CPC Plus et la GX4000. Les données de chaque page ont une signature distincte, y compris les pages qui hébergent le programme ou le fond d’écran.

La routine se copie en RAM avant toute commutation. Elle garde les interruptions désactivées et effectue deux lectures de cartouche consécutives à `&133C` puis `&25C4`. La lecture suivante à `&0010` arme la sélection. L’octet bas de l’adresse de la lecture suivante porte le `GNUM`. Pour interroger le contrôleur, la routine lit `&0011` après l’armement, puis lit successivement l’identifiant actif et le statut. Ces numéros de commande correspondent à la **proposition** du §5.3 du guide. La structure RIFF et le regroupement des ROMs relèvent du format CRO.

## Vérification automatisée

Depuis la racine du dépôt, ces commandes produisent la capture et un relevé de RAM dans le dossier de compilation.

```sh
./build/cpcse --model cpc6128plus --cart examples/cro-4mib/Diagnostic-CRO-4Mio.cro \
    --frames 900 --shot build/cro-4mio.bmp --dumpram build/cro-4mio.ram
od -An -tx1 -j 36864 -N 6 build/cro-4mio.ram
```

Le résultat attendu est `a5 00 00 00 01 00`. À `&9000`, `&A5` signifie réussite et `&E0` échec. Suivent le groupe, la page, le compteur de pages entièrement contrôlées sur deux octets little-endian, puis la cause. Les codes 1 et 2 indiquent un identifiant ou un statut inattendu, 3 à 6 une erreur dans la signature, 7 une erreur de XOR, 8 et 9 un échec des tests de commande invalide ou interrompue.

## Reconstruction

`build.py` utilise Python 3 et RASM. Il assemble `diagnostic.asm` et `display.asm`, génère les écrans et remplit les pages de manière déterministe. Depuis ce dossier, exécuter `python3 build.py --rasm /chemin/vers/rasm`. L’exécutable RASM peut aussi être installé dans le PATH.
