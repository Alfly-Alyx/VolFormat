# VolFormat

[English](README.md)

Formate un disque sous Windows avec n'importe quel système de fichiers installé.

La liste de la fenêtre de formatage de Windows est figée : un driver ne peut pas
y ajouter son système de fichiers. VolFormat est un programme séparé, dont la
liste est ouverte :

- **NTFS, exFAT, FAT32, FAT (FAT16) et UDF** sont inclus, avec toutes leurs
  tailles d'unité d'allocation et sans la limite de 32 Go pour le FAT32.
- **ReFS** est dans la liste si le Windows installé sait le créer.
- **Btrfs** est dans la liste si le driver
  [WinBtrfs](https://github.com/maharmstone/btrfs) est installé et actif.
- **Tout driver de système de fichiers** peut ajouter les siens. Il lui faut une
  clé de registre et une DLL avec une seule fonction, voir
  [Adding a filesystem](docs/adding-a-filesystem.md) (en anglais).

VolFormat ne contient pas de driver. Par exemple, ext2, ext3 et ext4
apparaissent dans la liste quand un driver compatible avec VolFormat est
installé.

| Ouverture | Systèmes de fichiers, avec un driver pour ext2, ext3 et ext4 | FAT32 sur 63 Go |
|---|---|---|
| ![La fenêtre de VolFormat](docs/images/window-fr.png) | ![La liste ouverte des systèmes de fichiers](docs/images/list-fr.png) | ![Un formatage terminé](docs/images/done-fr.png) |

## Utilisation

Clic droit sur un disque dans l'Explorateur, puis **Formater (autres systèmes de
fichiers)...** Sous Windows 11, l'entrée est dans « Afficher plus d'options ». Il
y a aussi une entrée dans le menu Démarrer, et `VolFormat X:` l'ouvre pour un
disque.

Dans la liste ouverte des systèmes de fichiers, laisser le curseur sur l'un d'eux
affiche une infobulle : systèmes et appareils visés, et limites. Le programme suit
la langue de Windows, en français ou en anglais, et reste en anglais pour toutes
les autres.

Avec WinBtrfs, `chkdsk X: /F` compare un volume Btrfs à ses sommes de contrôle et
répare ce qui a une seconde copie intacte, et `defrag X: /L` lance le TRIM.

**Le formatage efface tout le volume.** VolFormat demande confirmation avant de
commencer. Il refuse le volume de Windows et les partitions de démarrage, EFI,
réservées et de récupération.

### La commande defrag

VolFormat installe toujours `defrag.com` dans le dossier système (depuis la
version qui suit la 1.1). Windows le lance quand on tape `defrag` sans extension
dans l'invite de commandes ou dans PowerShell, ou quand un script l'écrit ainsi :

- Pour le disque d'un driver qui le permet, `defrag X:` lance le programme
  d'optimisation de ce driver. `/A`, `/D`, `/L` et `/O` marchent si le driver les
  propose.
- Pour tout le reste, comme NTFS, `/C`, `/E` et les options inconnues, il lance le
  `defrag.exe` de Windows avec les mêmes options. L'affichage et le code de retour
  sont ceux de `defrag.exe`.
- Avec des disques des deux sortes dans une même commande, seul `defrag.exe` est
  lancé, et un message indique le disque qui demande une commande à part.

Aucun fichier de Windows n'est modifié. `defrag.exe` avec son extension,
« Optimiser les lecteurs » et l'optimisation planifiée de Windows marchent comme
avant et refusent toujours les disques des drivers. Désinstaller VolFormat retire
aussi `defrag.com`. Le `defrag.com` d'un autre programme n'est jamais remplacé.

## Limites

### Tailles

Ce sont celles des systèmes de fichiers, VolFormat n'en ajoute aucune :

| Système de fichiers | Unité d'allocation | Volume maximal |
|---|---|---|
| NTFS | 512 octets à 2 Mo | 2^32 - 1 unités d'allocation |
| exFAT | 512 octets à 32 Mo | 2^32 - 11 unités d'allocation |
| FAT32 | 512 octets à 64 Ko | 2 To, ou 16 To avec des secteurs de 4096 octets |
| FAT | 512 octets à 64 Ko, ou 256 Ko avec des secteurs de 4096 octets | 4 Go, ou 16 Go avec des secteurs de 4096 octets |
| UDF | la taille d'un secteur | 2 To, ou 16 To avec des secteurs de 4096 octets |
| ReFS | 4 Ko ou 64 Ko | 35 Po |
| Btrfs | 4 Ko, ou la taille d'un secteur si elle est plus grande | 16 Eo |

- Le FAT32 demande au moins 65525 unités d'allocation, soit environ 33 Mo.
- FAT désigne le FAT16, ou le FAT12 sur un volume de moins de 16 Mo. Il n'est dans
  la liste que pour les volumes assez petits. Au-dessus de 2 Go, il lui faut des
  unités de 64 Ko, que certains anciens appareils ne savent pas lire.
- UDF n'est pas dans la liste pour les volumes plus grands : Windows n'en
  utiliserait qu'une partie.
- NTFS, exFAT, FAT et UDF sont créés par Windows lui-même (`fmifs.dll`). Pour NTFS, les
  unités de plus de 64 Ko demandent Windows 10 version 1709 ou plus récent.
- ReFS est créé par la commande `format` de Windows. Il demande environ 1,1 Go.
- Btrfs est créé par WinBtrfs. Il demande au moins 128 Mo.

### Ce que VolFormat ne fait pas

- Il formate des volumes existants. Il ne crée, ne supprime et ne redimensionne
  pas de partition : un disque neuf doit d'abord en recevoir une (« Gestion des
  disques » de Windows).
  Après un formatage réussi, il change seulement le type d'une partition venant
  d'un autre système, comme Mac ou Linux, s'il ne convient pas au nouveau système
  de fichiers. Sans cela, Windows ne lui donne pas de lettre. La lettre peut être
  différente au branchement suivant du disque.
- Il ne vérifie, ne répare et ne convertit pas lui-même un système de fichiers. Il
  installe une bibliothèque (`uraw.dll`, depuis la version 1.1) qui permet
  au `chkdsk` de Windows d'utiliser le vérificateur d'un driver, si celui-ci en a
  inscrit un.
- Il ne peut pas annuler un formatage terminé. Un formatage interrompu laisse un
  volume à reformater.
- ReFS n'apparaît que dans les éditions de Windows qui savent le créer : Windows
  Server, Entreprise et Pro pour les stations de travail. VolFormat le lit dans
  la licence de Windows et ne la contourne pas. Il ne crée pas de Dev Drive.
- ReFS n'est pas proposé pour les disques USB, les clés USB et les cartes
  mémoire. Windows ne le prend pas en charge sur ces supports et [refusera de le
  monter](https://support.microsoft.com/help/5130741).
- Un volume ReFS créé par un Windows récent peut être illisible sous un Windows
  plus ancien.
- WinBtrfs est un projet séparé. VolFormat ne le contient pas, ne l'installe pas et
  ne le modifie pas. Il ne propose pour Btrfs que ce que WinBtrfs sait faire :
  - WinBtrfs ne défragmente pas : `defrag` refuse `/D` et `/A` pour Btrfs.
  - Il ne sait pas vérifier sans écrire : `chkdsk` sans `/F` ne vérifie rien et le
    dit. Avec `/F`, un fichier abîmé sans seconde copie est seulement signalé.
  - Un volume que WinBtrfs utilise ne peut pas être reformaté : Windows peut
    s'arrêter sur un écran bleu pendant que WinBtrfs 1.10 démonte un volume, et
    son propre `format` a le même problème. Il faut d'abord désinstaller ou
    désactiver WinBtrfs, puis redémarrer Windows. VolFormat peut ensuite le
    formater dans un autre système de fichiers.
  - Seuls les volumes sur un seul disque peuvent être créés, pas de RAID.
- La liste ne montre que les disques locaux qui ont une lettre : pas de lecteur
  réseau, de CD, de DVD ni de lettre créée par `subst`. Un volume sans lettre
  peut être indiqué par `VolFormat \Device\HarddiskVolume3`, mais seulement
  pour le FAT32 et les systèmes de fichiers des drivers : Windows ne formate les
  autres que par leur lettre.
- Le système de fichiers et ses options se choisissent seulement dans la fenêtre,
  pas en ligne de commande.
- La fenêtre et l'installateur existent seulement en français et en anglais.
- Il demande les droits d'administrateur.
- « Formatage rapide » n'efface pas les anciens fichiers, qui restent récupérables.
  Le formatage complet en FAT32 réécrit tout le volume, mais ne recherche pas les
  secteurs défectueux.
- Windows Server 2025 et Windows 11 refusent le formatage complet d'un volume à
  allocation dynamique (« thinly provisioned »), comme un disque virtuel, en
  NTFS et en ReFS. Ce refus vient de Windows, sa commande `format` fait de même.
  Il faut alors utiliser « Formatage rapide ».
- Pendant un formatage, la veille automatique est bloquée, mais pas celle que
  l'utilisateur lance ou que déclenche la fermeture du capot.
- Si le disque a été échangé après la confirmation, VolFormat refuse de le
  formater. Pour NTFS, exFAT, FAT, UDF et ReFS, un très court instant n'est pas
  couvert, entre ce contrôle et le début de la fonction de Windows.

**Avant la version 1.1**, VolFormat n'a pas ces deux dernières protections : il ne
revérifie pas le disque après la confirmation, et l'ordinateur peut se mettre en
veille pendant un formatage. Mettez à jour les versions plus anciennes.

### Ce qui n'a pas été testé

Les essais automatiques tournent sous Windows Server 2022 (x64) avec des disques
virtuels. Ils ne couvrent pas :

- Windows 10, Windows 11 et les autres versions de Windows Server. ReFS a aussi
  été essayé sous Windows Server 2025 et Windows 11 Entreprise, mais pas sous les
  éditions qui ne savent pas le créer
- `defrag X:` avec le programme d'un vrai driver, un faux programme le remplace.
  Cet essai tourne aussi sous Windows Server 2025
- Btrfs, qui a son propre essai, lancé à la main. Il a été fait sous Windows Server
  2022 et 2025 avec WinBtrfs 1.10
- les vrais disques, les clés USB et les lecteurs de cartes
- les versions x86 et ARM64, qui sont seulement compilées
- l'installateur et le menu du clic droit sous un Windows en français
- sous Windows, les disques avec des secteurs de 4096 octets, et un formatage
  complet mené jusqu'au bout, sauf pour ReFS. Pour le FAT32, les deux sont
  testés sous Linux avec des fichiers image.

L'installateur n'est pas signé, Windows peut afficher un avertissement.

## Compiler

Ouvrir `VolFormat.sln` dans Visual Studio 2022, ou lancer

    msbuild VolFormat.sln /p:Configuration=Release /p:Platform=x64

pour `x86`, `x64` et `ARM64`. Les fichiers sont créés dans `build`. Lancer
ensuite `makensis setup\volformat.nsi` (NSIS 3) pour créer l'installateur.

| Dossier | |
|---|---|
| `src` | le programme, et le FAT32 ; un fichier par langue dans `src/lang` |
| `sdk` | ce qu'il faut à un driver pour ajouter son système de fichiers |
| `samples` | une petite bibliothèque comme point de départ |
| `setup` | l'installateur |
| `tests` | les essais, lancés sur GitHub à chaque envoi de code, sauf ceux de Btrfs, lancés à la main |

## Contribuer

Ce projet est open source. Vous pouvez le reprendre, le modifier et le partager.
Si possible, proposez vos changements ici, par une
[issue](https://github.com/Alfly-Alyx/VolFormat-windows/issues) ou une
[pull request](https://github.com/Alfly-Alyx/VolFormat-windows/pulls), pour que tout le
monde en profite.

## Licence

MIT, voir [LICENSE](LICENSE). Les fichiers de `sdk` et `samples` peuvent être
copiés dans un driver sous une autre licence, y compris la GPL.

La fenêtre est inspirée de celle de fat32format, de Ridgecrop Consultants. Aucun
code n'en est repris.
