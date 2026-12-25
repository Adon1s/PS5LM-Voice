PS5LM Voice 1.0.1 fixes two problems in 1.0. **Please update.** The fixes come from [PS5LM](https://github.com/cobanov/PS5LM) 0.13.0. Thanks, cobanov!

**Fixed**
- **Gemma 4 E4B and E2B load again.** In 1.0 the app closed while loading them, and E4B is one of the suggested models. Gemma 4 12B was fine.
- **Other websites can't use your console any more.** A web page open in a browser on your network could send chats to the PS5 and read the answers if you had turned the file tools off. With the tools on, which is the default, a page made for it could still get in, and use the file tools in the app's scratch folder.

The console now answers only under its IP address or a local name (`ps5`, `ps5.local`, `.lan`, `.ts.net` and similar). If you use a web client on another address, or a public domain name, put it in `LLAMA_ARG_CORS_ORIGINS` in `/data/PS5LM/env.txt`. Programs that use the IP address are not affected.

**Good to know**
- 1.0.1 is still built on PS5LM 0.12.0. The rest of 0.13.0 comes in a later version.
- What's new in 1.0: [voice-v1.0.0](https://github.com/Adon1s/PS5LM-Voice/releases/tag/voice-v1.0.0)

**Install:** unzip, copy the `PPSA99590` folder to `/data/homebrew`. To update, copy it over the old one; your models and settings stay. Check the zip against its `.sha256` first.

Every change, measured: [FORK.md](https://github.com/Adon1s/PS5LM-Voice/blob/ci/lean/FORK.md)
