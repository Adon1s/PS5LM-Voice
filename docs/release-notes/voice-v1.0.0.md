PS5LM Voice 1.0 is built on [PS5LM](https://github.com/cobanov/PS5LM) 0.13.0. Thanks, cobanov!

**New**
- **Let go of L2 to send.** Your words show on the screen for three seconds, then go to the model. Circle keeps them, R2 sends at once. You can turn this off in Settings > Voice.
- **A choice of speech model.** Settings > Voice: Large makes about half as many mistakes, is quicker, and also understands 24 other European languages, for 400 to 600 MB of memory instead of about 200. Both come with the app, so the zip is bigger now, about 470 MB.
- **A guide on the first start.** Pick Qwen 3.8 27B, Gemma 4 12B or the small Gemma 4 E2B, try your microphone, and the model loads by itself. You only see it on a console without models; Settings > Startup runs it again.
- **Offline is fine.** If your PS5 has no internet, the guide says which files to get on a PC and where to put them, by USB or FTP, and goes on when they are there.
- **Chat from your phone or PC too.** Open `http://<your PS5's address>:8081` in a browser on the same network. The address is on the Home screen. Earlier releases were missing this page.
- **More memory for bigger models.** Settings > Borrow system memory lends the model up to 1,024 MB of the PS5's own memory, 13.3 GB in all. It is off by default. Above 512 MB the PS5 can freeze when you open its menus, so the app warns you first. When memory runs short, it goes back to 512 MB by itself.
- The memory total counts what the model may borrow, and the app offers to reload the model, so it counts right away.
- A model file that is still being copied, or was cut short, is no longer offered for loading.
- From PS5LM 0.13.0: an optional API key (Settings > Chat), and websites open in your browser can't use the console.

**If you have an earlier 1.0 or 1.0.1, please update.** This 1.0 replaces both. In the first 1.0, Gemma 4 E4B and E2B closed the app, and a website could reach the console through your browser.

The console answers only under its IP address or a local name (`ps5`, `ps5.local`, `.lan`, `.ts.net` and similar). If you use a web client on another address, or a public domain name, put it in `LLAMA_ARG_CORS_ORIGINS` in `/data/PS5LM/env.txt`. Programs that use the IP address are not affected.

**Good to know**
- Tested on one console: an original PS5 on 12.40, kept offline. The guide's own download and models on a USB drive have not been tried on a PS5 yet.
- An idle PS5 lent 1,024 MB without trouble, but no model has used more than 512 MB of it yet.
- The small speech model is English only. We have only tested the large one in English.

**Install:** unzip, copy the `PPSA99590` folder to `/data/homebrew`. To update, copy it over the old one; your models and settings stay. Check the zip against its `.sha256` first.

Every change, measured: [FORK.md](https://github.com/Adon1s/PS5LM-Voice/blob/ci/lean/FORK.md)
