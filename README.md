# XenonWeb

[![build](https://github.com/SancioPanza88/XenonWeb/actions/workflows/build.yml/badge.svg)](https://github.com/SancioPanza88/XenonWeb/actions/workflows/build.yml)

**Il browser moderno per Xbox 360.** Porting 1:1 di [OrbisWeb](https://github.com/iHaiDeeZ/OrbisWeb)
(WPE WebKit 2.54.2, lo stesso motore della famiglia di Safari) dalla PS4 alla Xbox 360.

> **Stato: in sviluppo, non ancora utilizzabile.** Non c'è ancora una versione da scaricare. La prima
> uscirà nella pagina *Releases* quando la build completa funzionerà. Le funzioni e i limiti attuali
> sono descritti qui sotto, senza promesse.

## A che punto è

| Parte | Stato |
|---|---|
| Strato di compatibilità PS4 → Xbox 360 (`port/compat`) | Scritto. La shell di OrbisWeb (schermo, tastiera a schermo) gira su PowerPC emulato con i colori giusti |
| Sistema minimo, kernel Free60 e init da chiavetta (`system/`) | Scritto, in prova sulla build automatica |
| WebKit 2.54.2 con tutte le 55 patch di OrbisWeb (`scripts/webkit-prepare.py`) | Le patch si applicano; la compilazione per PowerPC big-endian è in prova |
| Programmi di OrbisWeb per la 360 (`port/CMakeLists.txt`) | Scritto, si compila quando WebKit è pronto |
| Zip per la chiavetta | Prodotto dalla build quando tutti i passi riescono |
| Prova sulle console vere (RGH e BadUpdate) | Da fare |

## Cos'è

XenonWeb è lo stesso programma di OrbisWeb, con la stessa interfaccia, le schede, il menu, le impostazioni,
i segnalibri, la cronologia, i download (anche torrent), Files, il player, le estensioni e il blocco della
pubblicità. Cambia solo la parte che dialoga con la console. Il codice di OrbisWeb è incluso così com'è
(cartella `orbisweb/`), e uno strato di compatibilità (`port/compat/`) fornisce sulla 360 le funzioni di
sistema della PS4 che OrbisWeb usa: schermo, pad, tastiera, audio, processi e memoria.

Sulla console gira un **Linux minimo** fatto solo per XenonWeb: niente desktop, niente installazione.
Parte da una **chiavetta USB** tramite XeLL e lascia alle pagine quasi tutta la RAM.

## Console supportate

| Console | Come si avvia |
|---|---|
| **RGH / JTAG** | Avvia XeLL (per esempio accendendo la console con il tasto di espulsione): XeLL trova la chiavetta e parte XenonWeb. |
| **BadUpdate** (dashboard 17559, senza modifiche hardware) | Esegui BadUpdate con **FreeMyXe** e scegli *Launch XeLL*. Il resto è uguale. |

Non serve un hard disk e non si scrive niente nella memoria della console: togli la chiavetta e la 360 torna
com'era.

## Cosa serve

- Una chiavetta USB formattata in **FAT32** (può essere la stessa che usi per BadUpdate).
- Un **cavo di rete**. Il Wi-Fi interno è ancora da verificare.
- Un **pad 360 con il filo**, almeno per ora. I pad wireless sono ancora da verificare. Tastiera e mouse USB
  funzionano come su PS4.

## Controlli

Gli stessi di OrbisWeb, con i tasti del pad 360 al posto di quelli del DualShock 4:

| Pad 360 | DualShock 4 | Nel browser |
|---|---|---|
| Levetta sinistra | Levetta sinistra | Muove il puntatore |
| Levetta destra | Levetta destra | Scorre la pagina |
| **A** o RT | Croce o R2 | Clic |
| **X** | Quadrato | Apre un link in una nuova scheda |
| **B** | Cerchio | Indietro, o esce dallo schermo intero |
| **Y** | Triangolo | Scrive un indirizzo (tastiera a schermo) |
| **START** | OPTIONS | Menu |
| LB / RB | L1 / R1 | Scheda precedente / successiva |
| Croce direzionale ◀ ▶ | Croce direzionale | Indietro / avanti |
| Croce direzionale ▲ ▼ | Croce direzionale | Scorre di un terzo di schermo |
| Clic levetta sinistra | L3 | Elenco delle schede |
| Clic levetta destra | R3 | Zoom al 100% |
| **BACK** (tenuto 1 s) | Touchpad (tenuto 1 s) | Riprende il pad da una pagina che lo usa come gamepad |
| **Guida** + levetta destra ▲ ▼ | Pinch sul touchpad | Zoom avanti / indietro |
| **Guida** + levetta sinistra ◀ ▶ | Swipe sul touchpad | Indietro / avanti |
| LB + LT + RB + RT (tenuti) | L1 + L2 + R1 + R2 | Il pad diventa una tastiera per i giochi web |

La PS4 ha una tastiera di sistema, la 360 sotto Linux no: XenonWeb ha la sua **tastiera a schermo**, che si
usa con il pad (A scrive, B cancella, X spazio, Y maiuscole, START conferma, BACK annulla) oppure con una
tastiera USB.

## Limiti attuali

La 360 ha 512 MB di RAM e un processore PowerPC del 2005. Il porting attacca i limiti che si possono superare
via software, uno alla volta:

| | Oggi | Lavoro in corso |
|---|---|---|
| JavaScript | Interprete di WebKit (nessun JIT per PowerPC) | JIT PowerPC per JavaScriptCore |
| WebAssembly | Non disponibile su PowerPC | Backend PowerPC per gli interpreti LLInt e IPInt |
| Disegno delle pagine | Processore (Skia) | Driver 3D per la GPU Xenos in Mesa |
| WebGL / WebGPU | Non disponibili | WebGL via Mesa, poi WebGPU |
| Colori delle pagine | Skia non supporta ufficialmente i processori big-endian | Patch big-endian per Skia |
| Memoria | Memoria compressa (zram), un solo processo per le pagine | Swap opzionale sulla chiavetta |

## Come si compila

Non serve installare niente: la build gira su **GitHub Actions** (`.github/workflows/build.yml`), che compila
in ordine il sistema (Buildroot, kernel Free60), WebKit 2.54.2 con le modifiche di OrbisWeb e della 360, e
l'app. Lo zip pronto per la chiavetta compare tra gli *artifact* della build e, per le versioni, nella pagina
*Releases*. I dettagli sono in [docs/ARCHITETTURA.md](docs/ARCHITETTURA.md).

## Crediti

- **[OrbisWeb](https://github.com/iHaiDeeZ/OrbisWeb)** di iHaiDeeZ: il browser di cui questo è il porting
- **[WebKit](https://webkit.org)** e **[WPE](https://wpewebkit.org)**: il motore
- **[Free60](https://free60.org)**: Linux per Xbox 360 (kernel e driver Xenos), **XeLL Reloaded**
- **Grimdoomer** (BadUpdate) e **InvoxiPlayGames** (FreeMyXe)
- **[Buildroot](https://buildroot.org)**: il sistema minimo

## Licenza

GNU General Public License, versione 2 o successiva, come OrbisWeb ([LICENSE](LICENSE)). Ogni libreria
mantiene la propria licenza.

Progetto amatoriale senza legami con Microsoft o Sony. Xbox e Xbox 360 sono marchi di Microsoft; PlayStation
e PS4 sono marchi di Sony Interactive Entertainment.
