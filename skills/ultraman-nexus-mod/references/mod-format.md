# Mod ZIP by hand

Put `mod.toml`, the model and its textures at the top of a ZIP. Only `character` and `model` are required, and `[files]` may be left out: the mod then installs but is not shown as verified.

```toml
format = 1
game = "SLPS-20420"
name = "My Character"
author = "Author"
version = "1.0"
character = "aps"
model = "model.glb"
detail = "Full"
keep_parts = false

[files]
"model.glb" = "<SHA-256 of the file>"
```

- `model` is the path inside the ZIP, with forward slashes.
- `detail` is `Low`, `Medium`, `High` or `Full`.
- When `[files]` is present it must list every file except `mod.toml`. A missing, extra or changed file stops the install.
- The ZIP must be a normal `.zip`. 7Z and RAR are refused.
