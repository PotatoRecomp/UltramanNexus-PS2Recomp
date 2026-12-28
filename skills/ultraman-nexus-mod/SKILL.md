---
name: ultraman-nexus-mod
description: Make a character model mod for Ultraman Nexus (the PS2 game's PC and Android port, UltramanNexus-PS2Recomp) from any 3D model, or from a photo, drawing or text idea using an AI 3D generator. Checks the model, fixes common problems and builds a ready-to-install mod ZIP. Use this whenever someone wants to put their own character into Ultraman Nexus, replace an Ultraman or Dark Ultra model, turn a GLB, VRM, FBX, OBJ, PMX (MMD) or XPS model into a mod, make a mod with AI, or fix a mod ZIP that will not install, has no textures or looks broken, even if they do not say "mod.toml" or "skill". Also for Indonesian requests such as "bikin mod Ultraman Nexus", "ganti karakter pakai model 3D" or "mod dari foto".
---

# Ultraman Nexus mod maker

The person you help has probably never made a mod or used a 3D program. Do the technical work yourself and hand them a ZIP they can install. Speak their language, in short plain sentences. Words such as mesh, rig, topology, SHA-256 or TOML only confuse them, so say "bones", "colors" or "the mod file" when you must mention these at all.

A mod is one ZIP with a 3D model, its textures and a small info file (`mod.toml`). The game converts the model itself, fits it to the character's body and reuses the original animations. So nobody has to animate anything, but the model must be a standing humanoid with two arms and two legs.

## 1. Find out two things

1. **What model?** They have a file, or they only have an idea or picture. For the second case read `references/ai-model.md` and get a model first.
2. **Who does it replace?** Pick from this list. If they have no preference, suggest Nexus Anphans, the first form in the game.

| id | Character |
|---|---|
| `aps` | Nexus Anphans |
| `jns` | Nexus Junis (red) |
| `blu` | Nexus Junis Blue |
| `nxj` | The Next |
| `noa` | Noa |
| `zag` | Dark Zagi |
| `fst` | Dark Faust |
| `mst` | Dark Mephisto |
| `twi` | Dark Mephisto Zwei |

Also learn whether they play on a phone, since that decides the detail level. Ask everything in one message, and skip what they already told you.

## 2. Check the model

```
python scripts/make_mod.py "<model, folder or ZIP>"
```

It needs Python 3.8 or newer and nothing else. It reads GLB, glTF, VRM, FBX, OBJ, PMX and XPS (`.mesh`, `.mesh.ascii`, `.xps`). Unpack 7Z or RAR downloads first, and give it the whole folder rather than the model alone, because textures are often separate files.

If several models are found, the script lists them. Choose the obvious full body and pass it with `--model`; ask only when the choice changes how the character looks, such as two outfits.

- `PROBLEM` lines stop the mod. Fix them, or explain the one thing the person must do. See `references/fixes.md`.
- `WARNING` lines do not stop it, but tell the person what they will notice, for example "the hair has no color because its image is missing".
- `Skeleton: recognized` gives the best result. Anything else means the game guesses the joints from the body shape. That can work for a simple figure in a T or A pose, but shoulders and long clothes may bend badly.

## 3. Make the ZIP

```
python scripts/make_mod.py "<source>" --character aps --name "My Character" --author "Author" --detail Medium
```

- `--author` is whoever made the model, not the person packing it. Look for a readme or the download page. Leave it out if nobody knows; do not invent one.
- `--detail`: `Medium` for phones, `Full` for a PC. With more than one mod switched on the game limits all of them to Medium anyway.
- `--keep-parts` keeps Ultraman's own eyes, chest core and arm armor. Use it only for a model that is itself an Ultraman without those parts.

The ZIP is saved next to the source and holds checksums, so the game can show it as verified. Editing a file inside the ZIP afterwards makes the game refuse it: change the source and run the script again.

Without a way to run Python, make the ZIP by hand from `references/mod-format.md`.

## 4. Hand it over

Give them the ZIP and only the steps for their device:

- **PC:** press F10, open **Mods**, press **Install Mod**, pick the ZIP.
- **Android:** copy the ZIP to the phone, open the in-game menu, open **Mods**, press **INSTALL**, pick the ZIP.

Then say that the new model appears the next time that character loads, so they should start a new fight. You have not seen it in the game, so ask them to send a screenshot if something looks wrong, and use `references/fixes.md` to repair it.

Models found online belong to someone. If the download page forbids reuse or sharing, tell them once, plainly, before they share the mod.
