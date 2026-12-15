<div align="center">

<img src="docs/cover.png" alt="War of the Monsters — Official PS2 Cover" width="360" />

# War of the Monsters — Port Nativo para Android (ARM64)

[English](README.md) • **Español** • [Português (BR)](README.pt-BR.md)

**Recompilación estática nativa (AOT) de *War of the Monsters* (PS2) para Android `arm64-v8a`, con renderizado OpenGL ES acelerado, cinemáticas MPEG-2 nativas, soporte NTSC-U y PAL, HUD táctil temático Kaiju con botón unificado `ULTI` y soporte completo de mandos.**

[![Platform](https://img.shields.io/badge/Platform-Android%207.0%2B%20(ARM64)-3DDC84?style=for-the-badge&logo=android&logoColor=white)](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/releases)
[![Release](https://img.shields.io/badge/Release-v1.3.0-E84435?style=for-the-badge&logo=github)](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/moralesrenzo31-dot/WarOfTheMonsters-Android/total?style=for-the-badge&color=2EA043)](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/releases)
[![Architecture](https://img.shields.io/badge/ABI-arm64--v8a%20%2B%20NEON-E5A93C?style=for-the-badge)](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android)
[![Discussions](https://img.shields.io/badge/Comunidad-Discussions-7B61FF?style=for-the-badge&logo=github)](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/discussions)

[**Descargar APK (Releases)**](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/releases/latest) • [Capturas](#capturas-en-android) • [Dispositivos Probados](#dispositivos-probados-y-compatibilidad) • [Características](#características-principales) • [Instalación](#instalación-rápida) • [FAQ](#preguntas-frecuentes-faq) • [Compilar desde cero](#compilar-desde-el-código-fuente)

</div>

---

> **Aviso Legal:** Este repositorio **NO contiene** archivos protegidos por derechos de autor de Sony Computer Entertainment ni de Incognito Entertainment (no incluye ISOs, BIOS, ejecutables ELF `SCUS_971.97` ni assets del juego). Debes proporcionar tu propia copia legal en formato `.iso` de *War of the Monsters* (PS2).

---

## Capturas en Android

Capturas reales ejecutándose en un **POCO F5 Pro** (Snapdragon 8+ Gen 1) a 60 FPS nativos:

| Menú Principal (Autocine con FMV) | Selección de Monstruos |
| :---: | :---: |
| ![Menú Principal](docs/screenshots/01_main_menu_drivein.jpg) | ![Selección de Monstruos](docs/screenshots/02_character_select_congar.jpg) |

| Partidas Guardadas (Modo Aventura) | Desbloqueables y Fichas de Combate |
| :---: | :---: |
| ![Partidas Guardadas](docs/screenshots/03_save_files_adventure.jpg) | ![Desbloqueables](docs/screenshots/04_monster_unlocks.jpg) |

| Combate en Tsunopolis (Escalando edificios) | Combate en el Muelle (Efectos de humo NEON) |
| :---: | :---: |
| ![Combate en Tsunopolis](docs/screenshots/05_gameplay_tsunopolis_climb.jpg) | ![Combate en el Muelle](docs/screenshots/06_gameplay_ocean_pier.jpg) |

| Vista Aérea sobre la Ciudad |
| :---: |
| ![Vista Aérea](docs/screenshots/07_gameplay_rooftop_view.jpg) |

---

## Dispositivos Probados y Compatibilidad

¡Ayúdanos a ampliar esta lista! Buscamos pruebas reales en **MediaTek Dimensity / Helio**, **Samsung Exynos (Mali / Xclipse)**, **Google Tensor**, equipos de gama baja/media y **consolas portátiles Android** (Retroid, Odin, Anbernic, etc.).

| Dispositivo | SoC / GPU | Android | Ajustes Probados | Rendimiento Reportado | Estado |
| :--- | :--- | :---: | :--- | :--- | :---: |
| **POCO F5 Pro** | Snapdragon 8+ Gen 1 (Adreno 730) | Android 15 (HyperOS) | 540p–720p, 60 FPS, Sombras activas, FX Optimizado | **60 FPS estables** (~38 °C, ~32% uso GPU); fluido en peleas de 4 monstruos con ultis | Verificado |
| **Xiaomi Redmi Note 13 Pro 5G** | Snapdragon 7s Gen 2 (Adreno 710) | Android 14/15 | 360p / 540p (Sombras) / 1080p | **60 FPS constantes** en Aventura y combates normales (sesión >2h en `v1.2.0`; `v1.3.0` añade optimizaciones de CPU para caos de 4–7 CPUs) | Verificado |

> **¿Lo probaste en tu celular o consola portátil?**
> 👉 [**Enviar reporte de tu dispositivo (30 seg)**](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/issues/new?template=device-report.yml) — o participa en [**GitHub Discussions**](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/discussions) para compartir capturas, diseños de HUD o sugerencias. ¡Si te gustó el port, dejar una **estrella (Star)** ayuda a que más jugadores lo descubran!

---

## Características Principales

- **Compilación Estática Nativa (`arm64-v8a` Release `-O3`):** No es un emulador de PS2. El código MIPS del Emotion Engine está recompilado a C++20 nativo con motor dedicado sin emulación de GS/VU1/VIF1 (`PS2X_HW_EMU=0`), planificador ligero (`EeSchedulerGame`) y microcódigo VU0 nativo en C++.
- **Optimizado para Combates de 4 Monstruos, Ultis y Destrucción (v1.3.0):**
  - **Hilo EE sin sobrecarga PS2 VU1 muerta:** Se omiten los recorridos redundantes de sombras y lens flares destinados al hardware PS2 (`hierShadow`, `psObjectCull`), sumado a regulación adaptativa de partículas redundantes en origen (`Optimizado`) y copia quirúrgica de memoria FX.
  - **Renderizado GPU / CPU acelerado (`VtxStream` + `JobPool`):** Skinning con matrices de huesos precompuestas, luces direccionales pretransformadas, presupuesto de 1 silueta de sombra por fotograma con desenfoque separable, recorte de overdraw cercano en ultis/rayos/escombros y shader opaco sin `discard` (Early-Z/LRZ).
  - **Sincronización a 60 Hz reales** en paneles de 90/120 Hz (incluyendo refuerzo para HyperOS/MIUI en `GameActivity` + `eglSwapInterval`), vectorización **ARM64 NEON (`sse2neon`)** y selector **Partículas / Explosiones (`Optimizado` vs `Completo PS2`)**.
- **Launcher Panorámico, Mods Opcionales y Control de Cámara (v1.3.0):**
  - Dashboard de 2 columnas con pausa/reanudación en vivo (**`▶ REANUDAR PARTIDA`** sin perder progreso), botón **✕ SALIR**, **3 Perfiles de 1 Toque** (`Gama Media`, `Equilibrado`, `Ultra Calidad`), contador **FPS + ms** en tiempo real y soporte **Español / English / Português-BR**.
  - **Sección `MODS Y DESBLOQUEOS`:** Interruptor opcional y 100% reversible **`Desbloquear Todo (100%)`** (todos los monstruos, trajes, escenarios y minijuegos disponibles al instante en memoria sin sobrescribir ni alterar tu `save.json` real).
  - **Slider continuo de Sensibilidad de Cámara Táctil (`0.3x – 4.0x`, paso `0.1x`)** con movimiento 1:1 directo en pantalla.
- **Compatibilidad NTSC-U (`SCUS_971.97`) y PAL (`SCES_512.24`):**
  - Descompresor multicapa `IE\x03\x04` (soporta archivos almacenados + deflate anidados de ediciones PAL para cargas entre niveles, portadas de cómic y texturas).
  - Mapeo automático de cinemáticas `.PSS` para discos europeos/PAL.
- **Cinemáticas Completas (.PSS):** Decodificador MPEG-2 nativo integrado (`libmpeg2`) para intros, historia y la pantalla del autocine.
- **HUD Táctil Temático Kaiju Atómico + Selector Unificado `ULTI` + Mandos (v1.3.0):**
  - **Selector unificado `ULTI`:** Un solo botón hexagonal radiactivo despliega **`ESPECIAL` (`□+✕`)** a la izquierda y **`RUGIDO` (`△+○`)** a la derecha (funciona deslizando el dedo o tocando para abrir), dejando la pantalla más limpia.
  - **Diseño minimalista temático Kaiju / años 50:** Siluetas diferenciadas por acción, íconos vectoriales de PlayStation, stick radar estilizado y botones de fijado (**R1**) y escudo (**L1**).
  - Modo **AJUSTAR HUD** en tiempo real para mover, escalar cada botón (incluido el dock superior `MENU`/`OCULTAR`/`AJUSTAR`) y cambiar opacidad (guardado persistente en `hud_layout.ini`).
  - Soporte nativo para mandos Bluetooth / USB (con opción de ocultar el HUD táctil).
- **Guardado Completo de Modo Aventura y Desbloqueables:** Persistencia nativa de partidas, progreso de historia, trajes y minijuegos desbloqueados.

---

## Instalación Rápida

1. Descarga **`WarOfTheMonsters-Native.apk`** desde la sección [**Releases**](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/releases/latest).
2. Instala el APK en tu dispositivo Android (**Android 7.0+**, arquitectura **ARM64 / 64-bit**).
3. Abre la app y toca **SELECCIONAR ISO** para elegir tu copia legal de *War of the Monsters* (`.iso`, `.zip`, `.bin` o `.cso`, versiones **NTSC-U** o **PAL**).
4. *(Opcional)* Entra a la pestaña **AJUSTES** o usa uno de los **3 Perfiles de 1 Toque**:
   - **Gama Alta (Snapdragon 8 Gen 1 / 8+ Gen 1 / 8 Gen 2+):** `720p (HD)`, `60 FPS`, Partículas `Optimizado` (o `Completo PS2`), Interpolación `Desactivada (Sin Lag)`.
   - **Gama Media:** `540p (Equilibrio)`, `60 FPS`, Partículas `Optimizado`, Filtro `Bilinear (Rápido)`.
   - **Gama Baja / Ahorro de Batería:** `360p (Baja)` o `448p (PS2)`, `30 FPS` o `60 FPS`, Partículas `Optimizado`, Sombras `Desactivadas`.
5. Pulsa **JUGAR** y disfruta.

---

## Preguntas Frecuentes (FAQ)

- **¿Es un emulador de PS2 (como AetherSX2 / NetherSX2)?**
  No. Es una **recompilación estática nativa ARM64 (`PS2Recomp`)**: el código del juego corre directamente en C++20 nativo con renderizado OpenGL ES dedicado, **sin necesidad de BIOS de PS2** y con menor consumo y temperatura que la emulación tradicional.
- **¿Qué formatos y regiones de disco soporta?**
  Imágenes `.iso`, `.bin`, `.cso` y `.zip` tanto de **NTSC-U (`SCUS_971.97`)** como **PAL (`SCES_512.24`)**, incluyendo cinemáticas `.PSS` nativas.
- **¿Funciona en MediaTek Dimensity, Samsung Exynos, Google Tensor o consolas portátiles Android (Retroid, Odin, Anbernic)?**
  Sí, en cualquier dispositivo Android 7.0+ de 64 bits (`arm64-v8a`). Si lo pruebas en uno, [envía tu reporte en 30 seg](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/issues/new?template=device-report.yml) para sumarlo a la tabla y afinar compatibilidad.
- **¿Cómo mantener FPS altos en peleas de 4 monstruos con ultis y destrucción?**
  Usa **Partículas / Explosiones** en **`Optimizado`** junto con **`540p`** (gama media) o **`720p`** (gama alta).
- **¿`Desbloquear Todo (100%)` borra mi partida del Modo Aventura?**
  No: funciona solo en memoria y es 100% reversible; al desactivarlo vuelves a tu `save.json` real intacto.

---

## Estructura del Repositorio

```text
WarOfTheMonsters-Android/
├── PS2Recomp/                        # Runtime nativo Android, Gradle, HUD táctil, OpenGL ES y libmpeg2
│   ├── android/                      # Proyecto Android Studio / Gradle (LauncherActivity, GameActivity)
│   ├── ps2xRuntime/                  # Motor recompilado ligero (PS2X_HW_EMU=0, EeSchedulerGame, HUD Android)
│   ├── ps2xIOP/                      # Capa IOP mínima en host (ps2_iop_game)
│   └── thirdparty/libmpeg2/          # Decodificador MPEG-2 nativo para FMVs .PSS
├── War_of_the_Monsters_recomp/       # Capa nativa de War of the Monsters (renderizado, audio, PAL, mods)
│   ├── native/                       # Renderizador OpenGL ES, NEON dustTexture, FMV, descompresión PAL
│   └── tools/                        # Herramientas de extracción/recompilación del ELF del usuario
└── docs/                             # Portada y capturas reales en Android
```

---

## Compilar desde el Código Fuente

### Requisitos
- **Android NDK `28.2.13676358`** y **Android SDK 34** (CMake `3.22.1`, Ninja).
- **JDK 17** y **Gradle 8.9+**.
- Tu copia legal de `SCUS_971.97` (NTSC-U, SHA-1 en `War_of_the_Monsters_recomp/SCUS_971.97.sha1`) para generar los fuentes recompilados localmente:
  1. Genera el código recompilado en `War_of_the_Monsters_recomp/recomp/retail/` usando `PS2Recomp` con `War_of_the_Monsters_recomp/config/` y `War_of_the_Monsters_recomp/tools/vu0native.py` para `native/wotm_vu0_native.gen.inc`.
  2. Configura `PS2Recomp/android/local.properties` apuntando a tu `sdk.dir`.
  3. Compila el APK en modo `Release -O3`:
     ```bash
     cd PS2Recomp/android
     gradle :app:assembleRelease
     ```
  4. Alinea y firma el APK resultante con `zipalign` y `apksigner`.

---

## Créditos y Licencias

Este port nativo para Android se construye sobre el increíble trabajo de la comunidad de recompilación de PS2:

- [**PS2Recomp**](https://github.com/ran-j/PS2Recomp) por `ran-j` y colaboradores (recompilador estático y runtime base de PS2).
- [**War_of_the_Monsters_recomp**](https://github.com/yanm1103/War_of_the_Monsters_recomp) por `yanm1103` (ingeniería inversa, renderizador nativo, audio 989snd y herramientas del juego).
- [**raylib**](https://github.com/raysan5/raylib), [**sse2neon**](https://github.com/DLTcollab/sse2neon) y [**libmpeg2**](https://libmpeg2.sourceforge.io/).
- **Port Android, HUD táctil personalizable, soporte PAL multicapa, FMVs nativas y optimizaciones ARM64/térmicas:** [@moralesrenzo31-dot](https://github.com/moralesrenzo31-dot).
