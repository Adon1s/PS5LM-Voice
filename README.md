<p align="center">
  <img src="ps5/app/sce_sys/icon0.png" width="128" alt="PS5LM Voice">
</p>

<h1 align="center">PS5LM Voice</h1>

<p align="center">
  <b>Talk to a 27B language model running on your PS5, from the couch.</b><br>
  A fork of <a href="https://github.com/cobanov/PS5LM">PS5LM</a> with push-to-talk on the controller, a chat-first
  Home screen, and a screen that steps aside for the model.
</p>

<p align="center">
  <b><a href="https://github.com/Adon1s/PS5LM-Voice/releases/latest">Get the app</a></b> ·
  <a href="#install">Install</a> ·
  <a href="#using-it">Using it</a> ·
  <a href="FORK.md">Every change, measured</a> ·
  <a href="https://github.com/Adon1s/PS5LM-Voice/issues">Issues</a>
</p>

<p align="center">
  <img src="docs/media/voice/01-home-chat.png" width="100%" alt="Home: a chat with Qwen 3.8 27B on the TV, with the model, speed, memory and the console's readings on the left">
  <br><sub>Qwen 3.8 27B on an original PS5, sure that a PS5 can't run it. Hold L2 to talk, let go to send.</sub>
</p>

<p align="center">
  <img src="docs/media/voice/02-home-other-devices.png" width="49%" alt="Home, Other devices: a request from a PC on the network and its answer">
  <img src="docs/media/voice/03-models.png" width="49%" alt="Models: what fits, with images or text only">
  <img src="docs/media/voice/04-settings.png" width="49%" alt="Settings, Screen and memory: turn the screen off, sleep timer, borrow system memory, memory bar">
  <img src="docs/media/voice/05-guide-microphone.png" width="49%" alt="The first-start guide, step 2: hold L2, say something, let go">
  <br><sub>Requests from other devices, the Models page, Settings > Screen and memory, and the first-start guide.</sub>
</p>

PS5LM Voice is [cobanov/PS5LM](https://github.com/cobanov/PS5LM) (GPL-3.0) with changes aimed at using the model on
the console itself, not only from other devices. Hold L2 on the DualSense, speak, and let go: the console turns
your speech into text on its own CPU, sends it to the model, and keeps the conversation on the TV.
Everything PS5LM does still works: the OpenAI and Anthropic APIs on port 8081, the planner, downloads, decision
models and the Console page.

## What it adds

- **A guide on the first start.** It gets you from an empty console to talking: pick one of three models, try the
  microphone while it downloads, and the model loads by itself. If your PS5 is offline, it says which file to get on a
  PC and where to put it, and goes on when the file is there.
- **Voice chat on the TV.** Hold L2, talk, let go. Your words show on the screen and are sent three seconds later,
  time enough to stop them with Circle. Speech-to-text runs on the console with
  [whisper.cpp](https://github.com/ggml-org/whisper.cpp): a 12-second sentence came back word for word in 1.6 s,
  or 0.9 s with the large speech model, while the language model kept generating at its full speed. The conversation is
  kept, so follow-up questions work ("How many people live there?" after asking about Paris).
- **A chat-first Home.** The conversation fills two thirds of the screen; the model, its speed, memory, context and
  the console's temperature, power and load sit in a rail on the left. Requests from your other devices are one
  tab away.
- **The screen can step aside.** Turning the screen off frees about 350 MB for the model, in place and without a
  reload; one button brings it back in about 0.2 s. A sleep timer (5 minutes to 1 hour) does it by itself.
- **Qwen 3.8 27B with vision at an 8k context**, as UD-Q2_K_XL (9.2 GB) with its F16 projector, screen on: about
  20-23 tokens a second, about 12 s a photo. An 8.4 GB model loads in about 20 s, against
  1 min 40 s before the fork's larger file reads (measured on v0.11.0).
- **A planner that knows about the screen.** The Models page says when a model fits only with the screen off, or only
  text only, and offers to load it that way.

Some of the fork's work is now in PS5LM itself, since v0.12.0: the log that no longer stalls the app
([#72](https://github.com/cobanov/PS5LM/pull/72)), and the narrower batch that leaves Qwen vision models about 0.57 GB
more ([#71](https://github.com/cobanov/PS5LM/pull/71)). Stock PS5LM v0.12.0 also has the heap that hands memory back,
the larger memory pool and its own limit on llama.cpp's scheduler memory.

[FORK.md](FORK.md) lists every change, newest last, with what was measured on the console.

## What you need

The same console and payloads as PS5LM: a PS5 on firmware 7.00 to 13.60, jailbroken, with these payloads loaded.

| Payload | For | |
|---|---|---|
| [kstuff-lite](https://github.com/EchoStretch/kstuff-lite) | the kernel patches homebrew runs on | required |
| [etaHEN](https://github.com/etaHEN/etaHEN) | homebrew support | required |
| [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) | puts the app on the home screen from `/data/homebrew` | required |
| [elfldr](https://github.com/ps5-payload-dev/elfldr) (port 9021) | temperature, power and real free space, through ps5-exporter; full-speed downloads | recommended |
| [ftpsrv](https://github.com/ps5-payload-dev/ftpsrv) (port 2121) | installing the app, copying models from a PC | recommended |

For voice: a DualSense, for its built-in microphone. The speech models come with the app.

## Install

1. Download `ps5lm-voice-<version>.zip` from the
   [latest release](https://github.com/Adon1s/PS5LM-Voice/releases/latest) and check it against the `.sha256` file
   beside it. Unzip it.
2. Copy the `PPSA99590` folder to `/data/homebrew` over FTP. ShadowMountPlus adds **PS5LM Voice** to the home
   screen.
3. Open PS5LM Voice. With no model on the console yet, a short guide helps you pick one, tries your microphone while
   it downloads, and loads it. Then hold L2 and talk.

Rather do it yourself? Skip the guide with Square, and get a model from **Models > Suggested** or copy a `.gguf` to
`/data/PS5LM/models`. The guide stays in Settings > Startup.

**Your PS5 can stay offline.** Talking to the model needs no internet, and the model can come from a PC over FTP or on a
USB drive. The only website the app itself contacts is huggingface.co, for models. If you do let the PS5 online to
download one there, keep Sony's servers and updates blocked, as you would for anything else on a jailbroken console.

To update, copy the new `PPSA99590` folder over the old one. Settings, models and downloads stay in `/data/PS5LM`.

If the app cannot write to `/data/PS5LM`:

- **OnionHEN:** add `PPSA99590` to `exact_title_ids` in the `[app_jailbreak]` section of
  `/data/OnionHEN/config.ini`, then start the app again.
- **etaHEN:** over FTP, create `/data/PS5LM/models` and give `/data/PS5LM` and everything in it mode 777.

## Using it

| Where | Button | Does |
|---|---|---|
| Home, Chat | hold L2 | talk; let go and your words go into the box, and to the model 3 seconds later |
| Home, Chat | Circle | don't send: the words stay in the box |
| Home, Chat | R2 | send now |
| Home, Chat | Triangle | type instead |
| Home, Chat | Square twice | start a new chat |
| Everywhere | Options | turn the screen off (asks first) |
| Screen off | hold Triangle 2 s | bring the screen back |
| Screen asleep | any button | wake it |
| Everywhere | L1 / R1 | Home, Models, API, Console, Settings |
| Home | Cross | change the model |

- **Speech model** (Settings > Voice): Small or Large. Large hears you better, with about half as many mistakes, and is
  quicker, but takes 400 to 600 MB of memory instead of about 200. It also understands 24 other European languages;
  Small is English only. If too little memory is free for it, Small listens instead and the row says so.
- **Send when you let go of L2** is in Settings > Voice, on by default. Off, your words wait in the box until you press
  R2. Only what you say sends itself, never what you type.
- **Screen and memory** is the first category in Settings: turn the screen off in place, turn it off and reload the
  model (the memory in one piece), and "Sleep the screen after" (never, 5, 15 or 30 minutes, or 1 hour).
- Anyone on your network can use the model. To ask for a key, turn on **Settings > Chat > API key**: it makes one and shows it.
- **Borrow system memory** (Settings > Screen and memory, experimental, off by default) lets a model use up to 512 MB
  of the PS5's own memory, and the app offers to reload the model so it counts. Close the app before rest mode to be
  safe: rest mode with that memory in use has only had one short test, which passed. 768 and 1,024 MB are there too, after
  a warning: **the PS5 can freeze** when its menus or Remote Play need that memory, and a restart ends the jailbreak. When
  memory runs short the app goes back to 512 MB by itself, but that can come too late.
- The speech model loads on the first L2 press and unloads after 10 idle minutes or when the screen goes. A
  `ggml-base.en-q5_1.bin` or `ggml-parakeet-ultra-q4_k.bin` in `/data/PS5LM/whisper/` is used instead of the one in the app.
- **From a phone or PC**, open `http://<console>:8081` in a browser for a chat page. The address is on Home.
- Other devices use the console exactly as with PS5LM: point an OpenAI or Anthropic client at
  `http://<console>:8081`. Coding tools are in [docs/CLI.md](docs/CLI.md), request files from a PC in
  [docs/CONSOLE.md](docs/CONSOLE.md).

## The rest of PS5LM

Everything from PS5LM v0.13.0 is here: USB keyboard, mouse and HDMI-CEC TV remote input, decision models through
`/v1/systemone`, Ternary Bonsai 2, the opt-in
`/v1/introspect` endpoint ([docs/INTROSPECTION.md](docs/INTROSPECTION.md)), the experimental multi-console
[fleet](docs/FLEET.md) and the Console page. PS5LM's [README](https://github.com/cobanov/PS5LM#readme) describes them.

[Building](docs/BUILDING.md) · [Console notes](docs/CONSOLE.md) · [CI](docs/CI.md) ·
[Models that fit](docs/MODELS.md) · [Changelog](CHANGELOG.md)

## Thanks

- [cobanov](https://github.com/cobanov) for PS5LM, which this is built on, and everyone credited in
  [its README](https://github.com/cobanov/PS5LM#thanks).
- [llama.cpp, ggml](https://github.com/ggml-org/llama.cpp) and [whisper.cpp](https://github.com/ggml-org/whisper.cpp),
  which do the actual work.
- [Moondream](https://huggingface.co/moondream/parakeet-ultra) for Parakeet Ultra, the large speech model, made from
  NVIDIA's [Parakeet TDT 0.6B v3](https://huggingface.co/nvidia/parakeet-tdt-0.6b-v3), and
  [AshBuk](https://huggingface.co/AshBuk/dabri-models) for the 4-bit file.
- [ntindle](https://github.com/ntindle) for the memory pool and faster model reads
  ([cobanov/PS5LM#73](https://github.com/cobanov/PS5LM/pull/73), [#74](https://github.com/cobanov/PS5LM/pull/74)).
- [Mihawk-99](https://github.com/mihawk-99) for PS5_Vulkan and the payload SDK whose heap fixes this app carries.
- [Marice](https://github.com/Marice/ps5-exporter) for ps5-exporter, which the app carries.

---

GPL-3.0-or-later, see [LICENSE](LICENSE). llama.cpp, whisper.cpp and OpenAI's Whisper model keep their MIT licence,
Manrope its OFL. No Sony SDK files, keys or firmware are in this repository or its releases, and no language models;
releases carry two speech models, OpenAI's Whisper base.en (MIT) and Moondream's Parakeet Ultra
([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)).

PS5LM Voice is not affiliated with Sony Interactive Entertainment or with the PS5LM project. "PlayStation" and "PS5"
are trademarks of Sony Interactive Entertainment.
