# Architettura di XenonWeb

## L'idea: il codice di OrbisWeb non si tocca

OrbisWeb è scritto per la PS4: chiama le librerie di sistema della console (`sceVideoOut`, `scePad`,
`sceImeDialog`, `sceAudioOut`, `sceSystemService`, `sceKernel*`) e il runtime di ps4-kit. Il resto, cioè
interfaccia, schede, Files, download, player ed estensioni, è C++ portabile sopra WPE WebKit.

XenonWeb compila **gli stessi sorgenti** (`orbisweb/`, sottomodulo bloccato su OrbisWeb v1.10) contro
`port/compat/`, una libreria che implementa quelle funzioni su Linux per Xbox 360:

| API PS4 usata da OrbisWeb | Sulla 360 (`port/compat/src/`) |
|---|---|
| `sceVideoOut*` (due buffer 1920x1080 BGRA, flip al vblank) | DRM/KMS del driver `xenos` di Free60: buffer "dumb", ridimensionamento alla risoluzione scelta in XeLL, solo le righe cambiate (`video_out.cpp`) |
| `scePad*`, `sceMouse*` | evdev: pad 360 (`xpad`) mappato sui tasti del DualShock 4, mouse USB (`input.cpp`) |
| `sceKeyboard*`, `sceImeKeyboard*`, `sceImeUpdate` | evdev + tastiera USB, con caratteri per layout italiano o statunitense (`input.cpp`) |
| `sceImeDialog*` | Tastiera a schermo disegnata sopra il fotogramma, guidata dal pad (`ime_dialog.cpp`) |
| `sceAudioOut*` | ALSA, con mixaggio dmix (`audio_out.cpp`) |
| `sceSystemServiceAddLocalProcess` / `GetParentSocket` | `fork` + `exec` dei processi di WebKit con il socket di controllo (`system.cpp`) |
| `sceKernel*` (memoria diretta e flessibile, code di eventi, query) | `mmap`, `/proc/meminfo`, thread (`kernel.cpp`) |
| ps4-kit (heap, priorità dei thread, crash log) | Equivalenti Linux o nessuna operazione (`kit.cpp`) |

I percorsi restano quelli della PS4: `/app0` è la cartella dell'app nel sistema, `/data` è la chiavetta.
`/data/Wisp/` sulla console corrisponde quindi a `Wisp/` sulla chiavetta, con impostazioni, segnalibri,
download e log come su PS4.

Le rare modifiche ai sorgenti di OrbisWeb sono patch piccole e motivate in `port/patches/orbisweb/`.

## WebKit

WPE WebKit **2.54.2**, la stessa versione di OrbisWeb, con:

1. tutte le patch di OrbisWeb (`orbisweb/patches/webkit/`). Quelle solo PS4 sono condizionate a `__ORBIS__` e
   sulla 360 restano spente; quelle generiche (un solo processo web, rilascio della memoria, log dei
   caricamenti falliti, Web Audio, ...) valgono anche qui;
2. le patch della 360 (`port/patches/webkit/`): avvio dei processi tramite l'app come su PS4, Skia su
   processore big-endian, valori adatti a 512 MB.

## Il sistema sulla console

```
chiavetta USB (FAT32)
├── kboot.conf             menu di XeLL con la voce XenonWeb
├── xenonweb/
│   ├── kernel.elf         Linux 7.3 + patch Free60, con un init minimo incorporato
│   ├── system.img         squashfs: librerie, WebKit, XenonWeb (sola lettura)
│   └── xenonweb.conf      opzioni (lingua, fuso orario, swap)
└── Wisp/                  dati di XenonWeb, creata al primo avvio (= /data/Wisp)
```

1. **XeLL** legge `kboot.conf` e carica `xenonweb/kernel.elf`.
2. L'**init** incorporato nel kernel (`system/initramfs/init.c`) cerca la chiavetta, monta `system.img`
   in sola lettura e ci passa il controllo.
3. Il sistema attiva la memoria compressa (zram), la rete (DHCP) e l'ora (NTP), poi avvia XenonWeb a
   schermo intero e lo riavvia se si chiude.

## La build (GitHub Actions)

| Job | Cosa fa | Durata indicativa |
|---|---|---|
| `system` | Buildroot 2026.11 (`system/`): compilatore PowerPC, librerie, kernel Free60, SDK | 1–2 ore |
| `webkit-1`, `webkit-2`, `webkit-3` | WPE WebKit 2.54.2 con l'SDK. Ogni job riprende la compilazione dal precedente tramite la cache, perché un job dura al massimo 6 ore | 4–8 ore in tutto |
| `image` | XenonWeb (`port/CMakeLists.txt`), `system.img` e lo zip per la chiavetta | 15 minuti |

`port/compat` si prova anche senza console, compilandolo per PowerPC ed eseguendolo con qemu
(`tests/`).
