# Mod ZIP format

New to modding? The AI skill in `skills/ultraman-nexus-mod` checks a 3D model and makes the ZIP for you.

A mod is a `.zip` with `mod.toml` and the model files (GLB, glTF, VRM, FBX, OBJ, PMX or XPS, plus textures). The files can sit at the top of the ZIP or inside one folder.

To make one, put the model files and a `mod.toml` without `[files]` in a folder and run:

```
python tools/pack_mod.py "My Mod"
```

It adds the checksums and writes `My Mod.zip` next to the folder.

```toml
format = 1
game = "SLPS-20420"
name = "My Character"
author = "Author"
version = "1.0"
description = "Short description"
character = "aps"
model = "model.glb"
detail = "Full"
keep_parts = false

[files]
"model.glb" = "<SHA-256>"
```

| Key | Needed | Meaning |
|---|---|---|
| `character` | yes | Who it replaces: `aps` Anphans, `jns` Junis, `blu` Junis Blue, `nxj` The Next, `noa` Noa, `zag` Zagi, `fst` Faust, `mst` Mephisto, `twi` Mephisto Zwei |
| `model` | yes | The model file, relative to `mod.toml` |
| `detail` | no | `Low`, `Medium`, `High` or `Full` (default) |
| `keep_parts` | no | Keep the original eyes, core and arm armor |
| `format`, `game` | no | A newer format or another game's ID is refused |
| `name`, `author`, `version` | no | Shown in the Mods tab |
| `description` | no | A note for whoever opens the file |
| `[files]` | no | SHA-256 of every file except `mod.toml` |

With `[files]`, a changed, missing or extra file stops the install. Without it the mod installs but is not shown as verified. The checksums find damaged or edited files; they do not prove who made the mod.
