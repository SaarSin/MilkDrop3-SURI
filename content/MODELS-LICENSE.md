# 3D models and animations: licence and permitted use

This file covers the 3D character models and the animation clips inside them that the dancing figure uses:
- in the source tree, `content/models/`;
- in an installed or packaged copy, `plugins\Milkdrop2\models\`.

These files are **not** covered by the BSD terms in `LICENSE.txt`.

Our own dance content is covered by `LICENSE.txt` like the rest of this build's changes:
- `content/dance/` (styles, phrases, keyframe motions, character descriptors);
- the code that plays it.

## Non-commercial use only

The models and their embedded animations are used **only for non-commercial, non-profit purposes**:
- personal use;
- demonstrating and testing this program;
- giving the program away free of charge.

They must not be:
- sold or licensed;
- included in any paid product or paid service;
- used to promote a commercial offer;
- extracted from this program and redistributed as stand-alone assets.

Any copy of a model file must be accompanied by this file.

## Sources

| File | Made with | Animations | Date |
|---|---|---|---|
| `skeleton/Meshy_AI_A_full_body_human_skeleton_character_20261104_animated_mixamo_All_animation.glb` | Meshy AI (meshy.ai), generated from a text prompt by the project owner | 6 clips embedded by Meshy's animation step: `Running`, `Walking`, `Boom_Dance`, `Hip_Hop_Dance`, `Idle_02`, `Joyful_Dance_with_Hand_Sway`, on a Mixamo-style rig (`mixamorig:` joint names) | 2026-11-04 |

## Third-party terms

This statement does not grant any right beyond what the original services allow. Their terms continue to apply:
- **Meshy:** the terms of service of Meshy (meshy.ai), for the plan under which the model was generated.
- **Mixamo:** if the animations come from Mixamo, the terms of Adobe Mixamo. These allow use inside projects but not redistribution of the animation files on their own.

"Meshy" and "Mixamo" are names of their owners. Their use here describes where the material came from and does not imply endorsement.

## Status in this repository

Until the terms above are confirmed for redistribution:
- **Not in git:** the model files are not committed to this repository (`content/models/` stays local).
- **Not in packages:** they are not included in the packages built with `build.ps1 -Package`.

The program works without them. The figure then shows `Figure: no model`.

## Removal

If a rights holder objects to the use of any model or animation, open an issue in this repository, and the material will be removed from future builds.
