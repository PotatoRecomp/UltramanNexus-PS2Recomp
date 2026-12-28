# Fixing problems

Contents: messages from the script, messages from the game, wrong looks in the game, Blender steps.

## Messages from make_mod.py

| Message | What to do |
|---|---|
| No ... model here | `.blend`, `.max`, `.ma` and `.pmd` files must be exported first, best as GLB. |
| Missing textures | Look for an image folder left out of the download, or images with other names. Rename the image to the missing name. |
| The model uses no textures | The images are not linked. Link them in Blender and export GLB. |
| WebP, KTX or an unreadable DDS | Convert the image to PNG with the same file name before the dot. Inside a GLB, export again with PNG or JPEG images. |
| Uses KHR_draco... or EXT_meshopt... | Export again with compression switched off. |
| Bone names not recognized | Rename the bones to common names such as `LeftArm`, `LeftForeArm`, `LeftHand`, `LeftUpLeg`, `LeftLeg`, `LeftFoot`, the same for `Right`, plus `Head`. Or rig it again with Mixamo. |
| Does not stand upright | Rotate it in Blender, apply the rotation, export again. |

## Messages from the game

| Message | Meaning |
|---|---|
| This ZIP has no mod.toml | It is a plain model download, not a mod. Run the script on it. |
| ... is damaged or was changed, is missing, or is not in the mod's file list | The ZIP was edited after it was made. Build it again. |
| Unknown character | The `character` in `mod.toml` is not one of the nine ids. |
| This mod needs a newer version of the game port | Update the game. |
| The model skeleton is not a standing humanoid | Animals, vehicles and sitting models cannot be used. |

## Wrong looks in the game

Ask for a screenshot first, then change one thing at a time.

| What they see | Likely cause |
|---|---|
| Plain gray or white parts | A missing or unlinked texture. |
| Coarse or broken surfaces | Too much was removed. Use `--detail Full`, switch other mods off, or start from a lighter model. |
| Arms or legs bend in the wrong place | No usable bones. Rig the model. |
| Clothes stretch between the legs | Wide skirt or long coat. Remove it or choose another outfit. |
| Old armor or eyes poke through | Build again without `--keep-parts`. |
| Game becomes slow | Use `--detail Medium` or `Low`. |
| Nothing changed | The mod is off, replaces someone else, or the character has not loaded again yet. |

## Blender steps

Blender is free. With Blender installed you can often do this yourself by running it in the background with a small Python script. Work on a copy of the model. Open downloaded `.blend` files with `--disable-autoexec`, because they can contain programs.

Converting by hand:

1. Open Blender, delete the cube, then **File > Import** and choose the format.
2. If the model lies down, select everything, rotate it until it stands and faces the front view (Numpad 1), then **Object > Apply > Rotation**.
3. **File > Export > glTF 2.0**, format **glTF Binary (.glb)**, compression off, images set to automatic, PNG or JPEG.
