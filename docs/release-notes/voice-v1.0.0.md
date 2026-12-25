PS5LM Voice now has a version of its own. 1.0 is built on [PS5LM](https://github.com/cobanov/PS5LM) 0.12.0.

**New**
- **Let go of L2 to send.** Your words show on the screen for three seconds, then go to the model. Circle keeps them, R2 sends at once. You can turn this off in Settings > Chat.
- **A guide on the first start.** Pick one of three models, try your microphone, and the model loads by itself. You only see it on a console without models; Settings > Startup runs it again.
- **Offline is fine.** If your PS5 has no internet, the guide says which file to get on a PC and where to put it, by USB or FTP, and goes on when it is there.
- A model file that is still being copied, or was cut short, is no longer offered for loading.
- The memory total counts what the model may borrow from the PS5: 12.8 GB with 512 MB on (Settings > Borrow system memory, off by default). The app offers to reload the model, so it counts right away.
- You can borrow up to 1,024 MB (13.3 GB in all). Above 512 MB the app warns you first: opening the PS5's menus or Remote Play can then freeze the console.

**Good to know**
- Tested on one console: an original PS5 on 12.40, kept offline. The guide's own download and models on a USB drive have not been tried on a PS5 yet.
- English only.

**Install:** unzip, copy the `PPSA99590` folder to `/data/homebrew`. To update, copy it over the old one; your models and settings stay. Check the zip against its `.sha256` first.

Every change, measured: [FORK.md](https://github.com/Adon1s/PS5LM-Voice/blob/ci/lean/FORK.md)
