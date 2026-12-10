# port/compat: le funzioni di sistema della PS4 sulla Xbox 360

OrbisWeb chiama le librerie di sistema della PS4 e il runtime di ps4-kit. Questa libreria fornisce le
stesse funzioni (stessi nomi, stessi parametri) su Linux per Xbox 360, così i sorgenti di OrbisWeb si
compilano senza modifiche.

| File | Cosa sostituisce |
|---|---|
| `src/video_out.cpp` | `sceVideoOut*`: DRM del driver xenos di Free60 (o `/dev/fb0`), con ridimensionamento alla risoluzione del TV e conversione dei byte (la 360 è big-endian) |
| `src/input.cpp` | `scePad*`, `sceMouse*`, `sceKeyboard*`, `sceImeKeyboard*`: evdev (pad 360 via xpad, mouse e tastiere USB) |
| `src/ime_dialog.cpp` | `sceImeDialog*`: la tastiera a schermo, disegnata sopra il fotogramma |
| `src/audio_out.cpp` | `sceAudioOut*`: ALSA |
| `src/system.cpp` | `sceSystemService*`, `sceUserService*`, `sceSysmodule*`: processi (fork/exec), fuso orario, riavvio |
| `src/kernel.cpp` | `sceKernel*`: memoria, code di eventi, informazioni sul sistema |
| `src/kit.cpp` | ps4-kit: priorità dei thread, crash log, report dello heap |
| `src/config.cpp` | opzioni da `xenonweb/xenonweb.conf` sulla chiavetta e dalla riga di comando del kernel |
| `include/` | le intestazioni `orbis/*.h`, `ps4_kit.h`, `ps4_kit_diag.h` usate da OrbisWeb |

`tests/compat/run.sh` compila questa libreria con la shell di OrbisWeb (`screen.cpp`, `keyboard.cpp`,
`input.cpp`, `hwkeyboard.cpp`) per PowerPC big-endian e la prova con l'emulatore qemu: colori dopo il
ridimensionamento a 1280x720 e tastiera a schermo.
