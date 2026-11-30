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
| `skeleton/Meshy_AI_A_full_body_human_skeleton_character_20261104_animated_mixamo_All_animation.glb` | Meshy AI (meshy.ai), generated from a text prompt by the project owner under a **paid** Meshy subscription | 6 clips from **Meshy's own animation library**, applied by Meshy: `Running`, `Walking`, `Boom_Dance`, `Hip_Hop_Dance`, `Idle_02`, `Joyful_Dance_with_Hand_Sway`. The rig uses Mixamo-style joint names (`mixamorig:`), but the animations do not come from Adobe Mixamo | 2026-11-04 |
| `skeleton/skeleton-30k-slim.glb` | The file above after `tools/slim-glb.py` (textures and unchanging animation channels removed; same mesh and motion) | The same 6 clips | 2026-11-07 |
| `dancer/Meshy_AI_A_full_body_stylized_female_dancer_20261129_animated_mixamo_All_animation.glb` (not in the repository; kept by the project owner) | Meshy AI (meshy.ai), generated from a text prompt by the project owner under the same **paid** Meshy subscription | 6 clips from **Meshy's own animation library**, applied by Meshy: `Running`, `Walking`, `Boom_Dance`, `Hip_Hop_Dance`, `Idle_03`, `Joyful_Dance_with_Hand_Sway` | 2026-11-29 |
| `dancer/dancer-30k-slim.glb` | The file above after `tools/slim-glb.py --rename-clip Idle_03=Idle_02 --rest-fingers Idle_02` (textures and unchanging animation channels removed, the idle clip renamed, its finger channels removed; same mesh) | The same 6 clips (`Idle_03` named `Idle_02`, without its finger motion) | 2026-11-30 |

## Third-party terms (checked 2026-11-07 against Meshy's Terms of Use)

- **The model** is Customer Output generated on a paid Meshy plan (Pro). Under Meshy's Terms of Use (section 3.2), customers on a paid plan own their Customer Output. Meshy's pricing docs list paid plans as "Private" with commercial use. The non-commercial limit above is this project's own choice, not a Meshy requirement.
- **The animations and the rig** are Meshy *Service Assets* (Terms section 2.3: "animations, character rigs ..."). Meshy licenses them non-exclusively, royalty-free and worldwide, to reproduce and distribute "solely to the extent incorporated into and necessary for Customer to use and otherwise exploit the Customer Output" (section 3.1). They are therefore distributed only inside the model file and inside this program, never on their own.
- **AI-generation markers:** the Terms forbid tampering with them (section 2.4). Both original files were checked and have none (no metadata, extras or text chunks), and each slimmed file keeps every glTF `asset` field of the original. The removed textures are plain PNGs, and they are not drawn by this program.
- **Credit:** Meshy asks for credit. This file and the README name Meshy.
- **No AI training:** the model must not be used to train AI models that compete with Meshy (section 2.6).

"Meshy" is a name of its owner, and "mixamorig" appears only as a joint-naming convention; neither implies endorsement.

## Status in this repository

The slimmed model (`content/models/skeleton/skeleton-30k-slim.glb`) is committed and shipped with this program. The original export is kept outside the repository. Any copy must include this file.

## Removal

If a rights holder objects to the use of any model or animation, open an issue in this repository, and the material will be removed from future builds.
