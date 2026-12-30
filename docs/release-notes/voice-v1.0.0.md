**Happy New Year! This is my gift to you: something to play with on your PS5 over the holidays.** Hold L2, say something, let go, and a 27B AI model answers on your TV. It all runs on the console, and your PS5 can stay offline.

PS5LM Voice is built on [PS5LM](https://github.com/cobanov/PS5LM) 0.13.0 by cobanov. Thank you!

## Why I made it

I've been using PS5LM for a while now. It gives my startup some cheap extra compute, though honestly it's mostly for fun. I'm happy with the app, and five of my PRs are part of it now. But I wanted to make sweeping changes that just wouldn't be right as a bunch of PRs, so I made PS5LM Voice: a version you can use just for fun, right on your PS5.

PS5LM was made to be used from a PC, so it wasn't really usable on the PS5 itself. You could type with the controller, but each message was sent on its own, so the model forgot what you said before. PS5LM Voice is made for the couch, and everything PS5LM does from a PC still works.

Voice is only one part of it. I also reworked the whole UI to make it much easier to use, and it can give the model over 1 GB more RAM than PS5LM. That closes a good part of the gap to running LLMs on Linux.

If you want to run LLMs seriously on a PS5, I'd still go with Linux. It has the most memory, and there's even a project, [AIEngine](https://github.com/LaRazaDelSol/AIEngineOnSmallUniMem), that runs Qwen3.8 Flash Next on it, a 125B model, at about 50 tokens a second. But if you want to stay on the normal PS5 system and just have fun with it, this is for you.

None of this would exist without cobanov's PS5LM. If you only want a server for your PC, the original is still great.

## What's different

| | PS5LM 0.13.0 | PS5LM Voice |
|---|---|---|
| Talking to it on the TV | type one message at a time | hold L2 and talk, or type |
| Remembers the conversation on the TV | no | yes |
| Home screen | the model and its requests | your chat, with the requests one tab away |
| First start | find and load a model yourself | a guide helps you pick a model, test your mic and load it |
| PS5 without internet | copy a model over yourself | the guide says which files to get and where to put them |
| Turning the screen off for more memory | a line in a file on the console | a button, a setting or a sleep timer |

## More RAM for the model

On an original PS5:

| | Memory for the app and its model |
|---|---|
| PS5LM 0.13.0 | 12.2 GB |
| PS5LM Voice, as installed | 12.3 GB |
| PS5LM Voice, borrowing 512 MB | 12.8 GB |
| PS5LM Voice, borrowing 1,024 MB | **13.3 GB** |

The app's screen uses about 350 MB of that. Turn it off and the model gets that too.

Borrowing is experimental and off by default. **Above 512 MB the PS5 can freeze when you open its menus, and a restart ends the jailbreak**, so the app warns you first. When memory runs short, it goes back to 512 MB by itself, but that can come too late.

## The settings I added

**Screen and memory**
- **Turn the screen off:** the model keeps running. Hold Triangle for 2 seconds to bring the screen back.
- **Turn off and reload the model:** for a model that needs all of the freed memory in one piece.
- **Sleep the screen after:** 5, 15 or 30 minutes, or 1 hour. Any button wakes it.
- **Borrow system memory:** 128, 256, 512, 768 or 1,024 MB.

**Voice**
- **Speech model:** Small or Large. Large makes about half as many mistakes and is quicker, but takes 400 to 600 MB of memory instead of about 200. It should also understand 24 other European languages. Small is English only.
- **Send when you let go of L2:** your words show for three seconds, then go to the model. Circle stops them, R2 sends at once. Turn it off and only R2 sends.

**Startup**
- **First-start guide:** run it again whenever you like.

## Install

1. Unzip, and copy the `PPSA99590` folder to `/data/homebrew`. The zip is about 470 MB because both speech models are in it.
2. Open PS5LM Voice and follow the guide.

You need the same jailbreak setup as for PS5LM: [what you need](https://github.com/Adon1s/PS5LM-Voice#what-you-need). To chat from your phone or PC, open `http://<your PS5's address>:8081` in a browser. The address is on the Home screen.

**Had an earlier 1.0 or 1.0.1? Please update.** Copy the new folder over the old one; your models and settings stay. In the first 1.0, a website could reach the console through your browser, and two Gemma 4 models closed the app.

## Good to know

- I've tested it on one console: an original PS5 on 12.40, kept offline. The guide's own download and models on a USB drive haven't been tried on a PS5 yet.
- An idle PS5 lent 1,024 MB without trouble, but no model has used more than 512 MB of it yet.
- I've only tested speech in English.
- Using a web client on another address, or a public domain name? Put it in `LLAMA_ARG_CORS_ORIGINS` in `/data/PS5LM/env.txt`. Programs that use the PS5's IP address need nothing.

Every change, measured: [FORK.md](https://github.com/Adon1s/PS5LM-Voice/blob/ci/lean/FORK.md)
