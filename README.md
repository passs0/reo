<h1 align="center">RE: Outbreak — macOS Native App Compiler</h1>

<p align="center">
  <img src="media/icons/file1-icon.jpg" width="140" alt="Resident Evil Outbreak" style="border-radius: 24px;" />
  &nbsp;&nbsp;&nbsp;&nbsp;
  <img src="media/icons/file2-icon.jpg" width="140" alt="Resident Evil Outbreak File #2" style="border-radius: 24px;" />
</p>

<p align="center">
  Turn <em>Resident Evil Outbreak</em> PS2 ISOs into standalone Apple Silicon macOS apps via static ARM64-to-Metal recompilation, with no emulators or Wine.
</p>

<p align="center">
  <img src="https://img.shields.io/badge/macOS-Apple%20Silicon%20(ARM64)-black?logo=apple" alt="macOS Apple Silicon" />
  <img src="https://img.shields.io/badge/engine-C%2B%2B%20%7C%20Vulkan%20%7C%20MoltenVK%20%7C%20Metal-blue" alt="Engine" />
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-green" alt="GPL-3.0 License" /></a>
</p>

---

## What it does

- **Native Swift macOS compiler:** Open `MakeOutbreakApp.command` to launch the SwiftUI compiler app, pick your File #1 ISO, File #2 ISO, or both (or drop an existing `.app` to update without the ISO), and install directly to `/Applications`.
- **4K supersampling & SMAA:** Renders at `4×` internal resolution by default with hardware SMAA, smooth bilinear filtering, and automatic cursor hiding.
- **macOS Game Mode:** Launches in native fullscreen so macOS 14+ automatically enables Game Mode and low-latency controller scheduling.
- **ISO-independent output (~4.1 GB):** Uses `REO_GAME_PAK=1` so the `.iso` is not duplicated inside the `.app` and can be deleted after building. Shaders, MoltenVK, and cover-art icons are bundled inside, while saves live in `~/Library/Application Support/OutbreakRecomp/`.

## Supported ISOs

Provide your own legally dumped NTSC-U disc image:

- **Resident Evil Outbreak (File #1):** NTSC-U v2.00 (`SLUS-20765`)
- **Resident Evil Outbreak File #2:** NTSC-U v1.05 (`SLUS-20984`)

## Install & Build

Requires an Apple Silicon Mac (macOS 14+ for the compiler GUI; macOS 12+ for the generated game app), Xcode Command Line Tools (`xcode-select --install`), and Homebrew build tools:

```zsh
brew install cmake ninja glslang spirv-tools molten-vk vulkan-headers
git clone https://github.com/passs0/reo.git && cd reo
./MakeOutbreakApp.command
```

Or build / update from the command line:

```zsh
./MakeOutbreakApp.command "/path/to/Resident Evil Outbreak.iso"
# Or update an existing app without needing the ISO:
./MakeOutbreakApp.command "/Applications/Resident Evil Outbreak.app"
# Optional flags: --modern-controls | --resolution 2 | --cover "/path/to/art.jpg" | -o ~/Desktop
```

*(Pass `--install-deps` if you want the compiler script to install Homebrew dependencies automatically.)*

## Controls & Shortcuts

- **`F1`:** Open/close native macOS Overlay (Settings & Live Cheats)
- **`F2`:** Toggle bilinear smoothing
- **`F3`:** Switch between original PS2 controls and Modern Controls (`L2` aim, `L2+R2` shoot, `L3` run)
- **`F4`:** Toggle SMAA anti-aliasing
- **`F11` / `Ctrl+Cmd+F`:** Toggle native fullscreen / Apple Game Mode

Connected PS4, PS5, Xbox, and Switch Pro controllers work out of the box. Keyboard defaults: `WASD` move, `Q` run, `Space` action/confirm, `2` aim, `E` back, `R` inventory, `4` tackle, `1`/`3` switch target, Arrow keys callouts, `Return` pause, `Delete` map.

## Cheats

Create a plain text file (for example `~/Library/Application Support/OutbreakRecomp/cheats.txt`) starting with `REO-CHEATS-2` and any built-ins you want (`health`, `infection`, `ammo`, `unlock`, `points`, `escape`):

```text
REO-CHEATS-2
builtin health
builtin infection
builtin ammo
builtin unlock
```

Then launch the app with `REO_CHEATS_FILE`:

```zsh
REO_CHEATS_FILE="$HOME/Library/Application Support/OutbreakRecomp/cheats.txt" open "/Applications/Resident Evil Outbreak.app"
```

## Credits

Built on [Ninjacornix/reo](https://github.com/Ninjacornix/reo), [PS2Recomp](https://github.com/sp00nznet/PS2Recomp), [paraLLEl-GS](https://github.com/Arntzen-Software/parallel-gs), [Granite](https://github.com/Themaister/Granite), and [MoltenVK](https://github.com/KhronosGroup/MoltenVK). No copyrighted game files or ISOs are included.

Built with [Google Antigravity](https://antigravity.google) — macOS native port, Metal integration, and packaging on top of upstream `reo`, steered and playtested by hand.
