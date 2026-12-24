# Nioh2SkillExt

[简体中文](README.md) · [Player guide](docs/player_en.txt) · [Skill list](docs/skills.md) · [Changes](CHANGELOG.md) · [License](LICENSE)

**v1.1.0 · Windows x64 · Nioh 2 – The Complete Edition on Steam 1.28.8.0**

Hold Guard and press Interact to use an extra **L1 + Circle** skill slot. Choose a different move in high, mid and low stance. Tap for ordinary skills or hold and release for charged and extended moves. Forced transitions and Fists chains are supported. Some follow-ups use the original move's controls.

For example, you can put Sword Kick in the extra high-stance slot while its original binding stays in mid and low stance. The default tables cover 223 skill IDs across 11 weapon types and 669 weapon/stance combinations. Learning, equipment, variants and action conditions still apply. [Skill notes](docs/skills.md) and a [filterable CSV](docs/skills.csv) include exclusions and uncertain cases. These counts come from data checks.

## Play

Download [**Nioh2SkillExt-v1.1.0-r2.zip**](https://github.com/678389/Nioh2SkillExt/releases/download/v1.1.0-r2/Nioh2SkillExt-v1.1.0-r2.zip). Revision r2 updates the distribution only. Existing v1.1.0 installations need no update. GitHub's automatic source archives are for development.

**Before running anything**, get [SHA256SUMS.txt](https://github.com/678389/Nioh2SkillExt/releases/download/v1.1.0-r2/SHA256SUMS.txt) directly from GitHub to check the ZIP and extracted builder. The builder is unsigned. If security software warns you, keep protection enabled and investigate.

No compilation is needed to play. To audit the builder, read the [source and instructions](src/Builder/verify/README.md) in the player ZIP's `BuilderSource` folder. With the specified MSVC and Windows SDK installed, double-click `Verify.cmd` to rebuild, hash and compare both files byte for byte. This launches neither EXE. It checks only builder identity and cannot certify safety or verify the plugins and loader.

1. Close the game. Back up your saves and the current mod files. Extract the whole ZIP into a new local folder outside the game.
2. Run `Nioh2SkillExt-Builder.exe` and select your own `nioh2.exe`. The builder reads your game files and reconstructs 13 files offline.
3. Follow the [installation guide](docs/player_en.txt). Copy the **contents** of `ReadyToInstall` beside the game executable. Use `OptionalLoader` only if you need an ASI loader. Preserve any existing loader.
4. Open Skill Customization and assign a move to each stance you want to use. Xbox defaults to LB + B. For other layouts, check your Guard and Interact bindings.

**Keep the game's original archive directory untouched.** All three generated data files belong together under `mods/Nioh2SkillExt/archive`. Do not mix versions or combine mods changing the same sites. Single-player use is recommended. [Test coverage](CHANGELOG.md) is limited for multiplayer, long sessions and the full move set.

## Develop

| Start here | Contents |
|---|---|
| [Input module](src/01_Hook23/README.md) | Action routing, presses, releases, thread-local state |
| [Skill pool](src/02_PoolPatch/README.md) | Weapon and stance filters, slot text, repeated installation |
| [Runtime modules](src/03_07_Runtime/README.md) | Menus, archive redirection, stance options, allocation and return |
| [Recipe format](docs/recipe.md) · [Derivation](tools/make_recipe.py) · [Verifier](tools/verify_archive.py) | Rebuild 11 weapon blocks locally and validate all 520 entries |
| [Builder](src/Builder/main.cpp) · [Integration tests](tests/player.py) | Read-only input checks, output generation and failure handling |
| [Build guide](docs/build.md) · [File manifest](data/files.csv) | Toolchain, checksums and packaging |

Use x64 Windows, PowerShell 7.2+, Python 3.11+, Visual Studio C++ tools with MASM and the Windows SDK. From the repository root, replace the example path and choose an output directory that does not exist yet.

```powershell
$game = 'D:\SteamLibrary\steamapps\common\Nioh2'
.\build.ps1 -GameDir $game -OutDir ..\local-v110 -Test
```

The default build checks all seven plugins, three configs and three locally generated files. Use `-Development` to experiment with code or toolchain changes. See the [build guide](docs/build.md) for the optional loader input and packaging. Keep local outputs, generated include files, saves and logs private.

## License and feedback

Source available under the [Free Use and Redistribution License](LICENSE). Free forks and free mod packs are welcome. No resale, paid access or paid integration. [Third-party terms](THIRD_PARTY_NOTICES.md) remain separate. This project is unofficial.

Generative AI was used to write and revise code, tests and documentation. A player made design decisions and performed in-game checks. When reporting a problem, include the version, weapon, stance, assigned move, relevant mods and exact steps. Share only necessary, redacted log excerpts.
