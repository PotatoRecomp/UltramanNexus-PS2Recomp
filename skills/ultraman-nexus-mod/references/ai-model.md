# Making a model with an AI 3D generator

For people who have a picture or an idea but no 3D model. Services change often: look up which ones are free and allow downloads right now instead of trusting memory. Useful searches are "image to 3D AI GLB export" and "AI 3D generator auto rig". Uploading a picture sends it to that service, so mention it when the picture shows a real person.

You need three things from the service: a full body, a **GLB** download with textures, and, if offered, automatic rigging (adding bones).

## 1. The picture

One clean picture of the whole character works far better than a long description. It should show:

- the full body from head to feet, seen straight from the front
- arms out to the sides (T pose) or lowered halfway (A pose), with a visible gap between arms and body
- legs slightly apart
- a plain background, even light, no text
- empty hands, no weapon, no stand, no long cape or wide skirt

If they only have an idea, or the picture has another pose, have an image generator make it with this prompt:

> Full body character design of [CHARACTER], front view, standing straight in an A-pose, arms away from the body, legs slightly apart, empty hands, neutral face, plain light gray background, even lighting, whole body visible from head to feet

Weapons, capes and wide skirts cause trouble because they get joined to the arms or legs and stretch when the character moves.

## 2. The model

Give the picture to the image-to-3D service. Choose a humanoid or character mode when there is one. Look at the preview from all sides before downloading. Generate again if an arm is joined to the body, a leg is missing or the back is empty: this is much easier than repairing it later.

The game keeps at most 60,000 triangles (16,000 on Medium) and reduces the rest itself, so 20,000 to 60,000 is plenty. A huge model only loses more in that step.

## 3. The bones

This step makes the biggest difference to how the character moves.

1. Use the service's own auto-rig if it has one, then download the GLB with the skeleton. An animation is not needed.
2. Otherwise use a separate automatic rigging service such as Mixamo: upload the model as FBX or OBJ, place the markers on chin, wrists, elbows, knees and groin, then download FBX **with skin** in **T-pose**.
3. If neither works, continue without bones. The game guesses the joints when the model stands in a T or A pose, upright and facing forward.

Then go back to step 2 of the main guide and check the file.
