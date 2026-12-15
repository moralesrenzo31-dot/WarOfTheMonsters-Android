<div align="center">

<img src="docs/cover.png" alt="War of the Monsters — Official PS2 Cover" width="360" />

# War of the Monsters — Port Nativo para Android (ARM64)

[English](README.md) • [Español](README.es.md) • **Português (BR)**

**Recompilação estática nativa (AOT) de *War of the Monsters* (PS2) para Android `arm64-v8a`, com renderização OpenGL ES acelerada, cutscenes MPEG-2 nativas, suporte a discos NTSC-U e PAL, HUD tátil temático Kaiju com seletor unificado `ULTI` e suporte completo a controles.**

[![Platform](https://img.shields.io/badge/Platform-Android%207.0%2B%20(ARM64)-3DDC84?style=for-the-badge&logo=android&logoColor=white)](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/releases)
[![Release](https://img.shields.io/badge/Release-v1.3.0-E84435?style=for-the-badge&logo=github)](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/moralesrenzo31-dot/WarOfTheMonsters-Android/total?style=for-the-badge&color=2EA043)](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/releases)
[![Architecture](https://img.shields.io/badge/ABI-arm64--v8a%20%2B%20NEON-E5A93C?style=for-the-badge)](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android)
[![Discussions](https://img.shields.io/badge/Comunidade-Discussions-7B61FF?style=for-the-badge&logo=github)](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/discussions)

[**Baixar APK (Releases)**](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/releases/latest) • [Capturas](#capturas-no-android) • [Dispositivos Testados](#dispositivos-testados-e-compatibilidade) • [Recursos](#principais-recursos) • [Instalação](#instalação-rápida) • [FAQ](#perguntas-frequentes-faq) • [Compilar do Zero](#compilar-a-partir-do-código-fonte)

</div>

---

> **Aviso Legal:** Este repositório **NÃO contém** arquivos protegidos por direitos autorais da Sony Computer Entertainment ou da Incognito Entertainment (não inclui ISOs, BIOS, executáveis ELF `SCUS_971.97` nem assets do jogo). Você deve fornecer sua própria cópia legal em `.iso` de *War of the Monsters* (PS2).

---

## Capturas no Android

Capturas reais rodando em um **POCO F5 Pro** (Snapdragon 8+ Gen 1) a 60 FPS nativos:

| Menu Principal (Drive-In com FMV) | Seleção de Monstros |
| :---: | :---: |
| ![Menu Principal](docs/screenshots/01_main_menu_drivein.jpg) | ![Seleção de Monstros](docs/screenshots/02_character_select_congar.jpg) |

| Saves (Modo Aventura) | Desbloqueáveis e Fichas |
| :---: | :---: |
| ![Saves](docs/screenshots/03_save_files_adventure.jpg) | ![Desbloqueáveis](docs/screenshots/04_monster_unlocks.jpg) |

| Combate em Tsunopolis (Escalando prédios) | Combate no Píer (Fumaça NEON) |
| :---: | :---: |
| ![Combate em Tsunopolis](docs/screenshots/05_gameplay_tsunopolis_climb.jpg) | ![Combate no Píer](docs/screenshots/06_gameplay_ocean_pier.jpg) |

| Vista Aérea da Cidade |
| :---: |
| ![Vista Aérea](docs/screenshots/07_gameplay_rooftop_view.jpg) |

---

## Dispositivos Testados e Compatibilidade

Ajude a expandir esta lista! Estamos buscando testes reais em **MediaTek Dimensity / Helio**, **Samsung Exynos (Mali / Xclipse)**, **Google Tensor**, celulares intermediários/básicos e **portáteis Android** (Retroid, Odin, Anbernic, etc.).

| Dispositivo | SoC / GPU | Android | Configurações Testadas | Desempenho Relatado | Status |
| :--- | :--- | :---: | :--- | :--- | :---: |
| **POCO F5 Pro** | Snapdragon 8+ Gen 1 (Adreno 730) | Android 15 (HyperOS) | 540p–720p, 60 FPS, Sombras ativas, FX Otimizado | **60 FPS estáveis** (~38 °C, ~32% GPU); fluido em lutas com 4 monstros e ultimates | Verificado |
| **Xiaomi Redmi Note 13 Pro 5G** | Snapdragon 7s Gen 2 (Adreno 710) | Android 14/15 | 360p / 540p (Sombras) / 1080p | **60 FPS constantes** no Modo Aventura e lutas normais (teste de 2h+ na `v1.2.0`; `v1.3.0` traz otimizações de CPU para caos com 4–7 CPUs) | Verificado |

> **Testou no seu celular ou portátil?**
> 👉 [**Enviar relatório do seu dispositivo (30 seg)**](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/issues/new?template=device-report.yml) — ou participe das [**GitHub Discussions**](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/discussions). Se curtiu o port, deixar uma **estrela (Star)** ajuda muito o projeto a chegar a mais jogadores!

---

## Principais Recursos

- **Recompilação Estática Nativa (`arm64-v8a` Release `-O3`):** Não é um emulador de PS2. O código MIPS do Emotion Engine é recompilado para C++20 nativo rodando em um runtime dedicado sem emulação de GS/VU1/VIF1 (`PS2X_HW_EMU=0`), com `EeSchedulerGame` e microcódigo VU0 nativo em C++.
- **Otimizado para Combates com 4 Monstros, Ultimates e Destruição (v1.3.0):**
  - **Thread EE livre de sobrecarga PS2 VU1 morta:** Pula travessias redundantes de sombra e lens flares exclusivas do hardware de PS2 (`hierShadow`, `psObjectCull`), além de controle adaptativo de partículas na origem (no modo `Otimizado`) e cópias cirúrgicas de memória FX.
  - **Renderização GPU/CPU acelerada (`VtxStream` + `JobPool`):** Skinning com matrizes pré-compostas, luzes direcionais pré-transformadas, limite de 1 silhueta de sombra por quadro com blur separável, controle de overdraw em ultimates/raios/escombros e shader opaco sem `discard` (Early-Z/LRZ).
  - **Ritmo real de 60 Hz** em telas de 90/120 Hz (com reforço para HyperOS/MIUI em `GameActivity` + `eglSwapInterval`), vetorização **ARM64 NEON (`sse2neon`)** e seletor **Partículas / Explosões (`Otimizado` vs `PS2 Completo`)**.
- **Launcher Widescreen, Pausa ao Vivo e Mods Opcionais (v1.3.0):**
  - Painel em 2 colunas com pausa/retomada ao vivo (**`▶ CONTINUAR JOGO`** sem reiniciar), botão **✕ SAIR**, **3 Perfis de 1 Toque** (*Intermediário*, *Equilibrado*, *Ultra Qualidade*), contador **`FPS | ms`** em tempo real e interface completa em **Português-BR / Español / English**.
  - **Seção `MODS E DESBLOQUEIOS`:** Opção reversível **`Desbloquear Tudo (100%)`** em memória (todos os monstros, roupas, arenas e minigames sem sobrescrever nem afetar seu progresso real em `save.json`).
  - **Controle deslizante contínuo de Sensibilidade da Câmera Tátil (`0.3x – 4.0x`, passo `0.1x`)** com movimento 1:1 direto na tela.
- **Suporte a NTSC-U (`SCUS_971.97`) e PAL (`SCES_512.24`):**
  - Descompressor multicamadas `IE\x03\x04` para edições europeias PAL e mapeamento automático de cutscenes `.PSS`.
- **Cutscenes Completas (.PSS):** Decodificador MPEG-2 nativo integrado (`libmpeg2`) para intros, história e a tela do Drive-In.
- **HUD Tátil Temático Kaiju + Botão Unificado `ULTI` + Controles (v1.3.0):**
  - **Seletor unificado `ULTI`:** Um único botão hexagonal radioativo abre **`ESPECIAL` (`□+✕`)** à esquerda e **`RUGIDO` (`△+○`)** à direita (funciona deslizando ou tocando para abrir), mantendo a tela limpa.
  - **Visual minimalista Kaiju / anos 50:** Ícones distintos por ação, símbolos vetoriais do PlayStation, analógico radar estilizado, trava de alvo (**R1**) e defesa (**L1**).
  - Modo **`AJUSTAR HUD`** em tempo real para mover, redimensionar cada botão individualmente (inclusive o dock superior) e ajustar opacidade (`hud_layout.ini`).
  - Suporte nativo a **controles Bluetooth / USB** com opção de ocultar o HUD tátil.

---

## Instalação Rápida

1. Baixe **`WarOfTheMonsters-Native.apk`** em [**Releases**](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/releases/latest).
2. Instale o APK no seu Android (**Android 7.0+**, **64-bit `arm64-v8a`**).
3. Abra o app e toque em **SELECIONAR ISO** para escolher sua cópia legal de *War of the Monsters* (`.iso`, `.zip`, `.bin` ou `.cso`, **NTSC-U** ou **PAL**).
4. *(Opcional)* Escolha um dos **3 Perfis de 1 Toque** ou ajuste em **CONFIGURAÇÕES**.
5. Toque em **JOGAR** e divirta-se.

---

## Perguntas Frequentes (FAQ)

- **Isso é um emulador de PS2 (como AetherSX2 / NetherSX2)?**
  Não. É uma **recompilação estática nativa ARM64 (`PS2Recomp`)**: o código roda direto em C++20 nativo com renderizador OpenGL ES dedicado, **sem precisar de BIOS de PS2** e com bem menos consumo e aquecimento.
- **Quais formatos e regiões funcionam?**
  `.iso`, `.bin`, `.cso` e `.zip` de **NTSC-U (`SCUS_971.97`)** e **PAL (`SCES_512.24`)**, incluindo cutscenes `.PSS` nativas.
- **Funciona em MediaTek Dimensity, Exynos, Tensor ou portáteis Android (Retroid, Odin, Anbernic)?**
  Sim, em qualquer Android 7.0+ 64-bit (`arm64-v8a`). Se testar, [envie seu relatório em 30 seg](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/issues/new?template=device-report.yml).
- **O modo `Desbloquear Tudo (100%)` apaga meu save do Modo Aventura?**
  Não: atua apenas em memória e é 100% reversível, preservando seu `save.json` original intacto.

---

## Compilar a partir do Código-Fonte

Veja as instruções completas em [README.md](README.md#build-from-source) (requer **Android NDK `28.2.13676358`**, **SDK 34**, **JDK 17** e seu próprio executável `SCUS_971.97`).

---

## Créditos

- [**PS2Recomp**](https://github.com/ran-j/PS2Recomp) por `ran-j` e colaboradores.
- [**War_of_the_Monsters_recomp**](https://github.com/yanm1103/War_of_the_Monsters_recomp) por `yanm1103`.
- [**raylib**](https://github.com/raysan5/raylib), [**sse2neon**](https://github.com/DLTcollab/sse2neon) e [**libmpeg2**](https://libmpeg2.sourceforge.io/).
- **Port Android, HUD Kaiju personalizável, suporte PAL, FMVs nativas e otimizações ARM64:** [@moralesrenzo31-dot](https://github.com/moralesrenzo31-dot).
