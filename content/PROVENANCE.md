# Content provenance

This file records where everything in `content/` comes from. The presets and textures are redistributed from public sources; the dance content is our own, except the recorded dances from Rokoko's free packs and two styles derived from AIST++ (CC BY 4.0); the 3D model is third-party and has its own licence.

| Folder | Source | License |
|---|---|---|
| `presets/` (9,795 files, top level) | The **"Cream of the Crop"** pack selected and organized by ISOSCELES, as distributed by projectM: https://github.com/projectM-visualizer/presets-cream-of-the-crop (commit `0180df21f5e0bd39b9060cc5de420ed2f1f9e509`) | No specific license; see projectM's notice below |
| `presets/Milkdrop2077/` (762 files) | The **Milkdrop2077** preset folder shipped with **Milkwave** (presets by MilkDrop2077 and other authors named in the file names): https://github.com/IkeC/Milkwave, path `Visualizer/resources/presets/Milkdrop2077` (commit `002dedcb9f2ea731b16392ca8e70ca87a9bcf1d7`). Copied byte for byte; `Webcam.milk` is left out (no webcam features in this build). | No specific license; Milkwave's README: "The presets themselves are not covered by either of these licenses, they either have their own license or none." |
| `textures/` (67 of the 98 files) | projectM's **Milkdrop Texture Pack** (the original MilkDrop textures and more): https://github.com/projectM-visualizer/presets-milkdrop-texture-pack (commit `6368812f27bc747b517218fbf89d21d59afce4d9`) | No license stated in the pack |
| `textures/`, the other 31 files: `MilkDrop3_002.jpg`, `MilkDrop3_002b.jpg`, `MilkDrop3_003.jpg`, `MilkDrop3_004.jpg`, `MilkDrop3_008.jpg`, `MilkDrop3_010.jpg`, `MilkDrop3_016.jpg`, `MilkDrop3_017.jpg`, `MilkDrop3_019.jpg`, `MilkDrop3_020.jpg`, `MilkDrop3_022.jpg`, `Pattern_001.jpg`, `Pattern_002.jpg`, `Pattern_008.jpg`, `Pattern_009.jpg`, `Pattern_010.jpg`, `Pattern_011.jpg`, `Pattern_015.png`, `Pattern_017.jpg`, `Pattern_028.jpg`, `Pattern_030.jpg`, `Pattern_031.jpg`, `Pattern_039.jpg`, `Pattern_040.jpg`, `Pattern_041.jpg`, `Pattern_045.jpg`, `Pattern_046.jpg`, `Pattern_047.jfif`, `clipboard03.jpg`, `grace.jpg`, `stoy_london.jpg` | **Milkwave**'s texture folder: https://github.com/IkeC/Milkwave, path `Visualizer/resources/textures` (commit `002dedcb9f2ea731b16392ca8e70ca87a9bcf1d7`), copied byte for byte. They are used by the Milkdrop2077 presets. | No license stated. Some are renders, others are third-party photos or illustrations (for example `stoy_london` comes from Shadertoy's texture set); their authors are not named |
| `dance/`, everything else (styles, phrases, keyframe motions, character descriptors, `tuning.json`) | Written for this build (our own work) | Covered by `LICENSE.txt` like the rest of this build's changes |
| `dance/` recorded dances `motions/rokoko/`, `phrases/rokoko/`, and the flow pieces `motions/flow/` with their join graph `flow/graph.json` (cut from the same recordings) | Six dances from **Rokoko**'s free motion-capture dance packs (Mixamo-rigged FBX), retargeted to our skeleton by `tools/dance-lab/rokoko_to_content.py`; the flow pieces by `tools/dance-lab/flow_build.py`. The FBX files are not in the repository | Rokoko free resources: commercial use allowed; changed (retargeted, cut into loops and pieces) |
| `dance/` styles `aistpop`, `aisthouse` with their motions and phrases (`motions/aistpop/`, `motions/aisthouse/`, `phrases/aistpop/`, `phrases/aisthouse/`) | Derived from the **AIST++** dance motion annotations (sequences `gPO_sFM_cAll_d10_mPO1_ch02` and `gHO_sFM_cAll_d19_mHO5_ch06`), retargeted to our skeleton by `tools/dance-lab/aistpp_to_content.py`: https://google.github.io/aistplusplus_dataset/ | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), licensed by Google LLC; changed (cut into segments and retargeted). See the credit below |
| `models/` (the dancing figure's 3D model, shipped as `skeleton/skeleton-30k-slim.glb`) | Third-party character model; origin, author and terms are in `MODELS-LICENSE.md` | **Not** covered by `LICENSE.txt`: see `MODELS-LICENSE.md` (non-commercial use only). It is packaged with a copy of that file at the root and in `plugins\Milkdrop2\models\` |

**projectM's notice about the presets** ([LICENSE.md](https://github.com/projectM-visualizer/presets-cream-of-the-crop/blob/master/LICENSE.md) of the pack), quoted in full:

> Milkdrop presets were, in almost all cases, not released under any specific license. Theoretically, each preset author holds the full copyright on any released presets. Since the presets were freely released and have been used in so many packages and applications in the past two decades, it is safe to assume them to be in the public domain.
>
> If any preset author doesn't want their own creation in this repository, please contact the projectM team and we will remove the preset(s) from future releases.

Milkwave asks that preset authors be respected by showing the preset file name, at least briefly; this build shows it in the info card (F4/F5) and the preset list.

The same applies here: **if a preset or texture author wants their work removed from this build, open an issue in this repository and it will be removed.** The preset file names keep the authors' names as published.

## AIST++ dance motions

The `aistpop` and `aisthouse` dance styles use motion data from the AIST++ dataset. The annotations are licensed by Google LLC under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). We cut them into short segments and retargeted them to our skeleton. No video, image or music from the AIST Dance Video Database is used or shipped.

> Ruilong Li, Shan Yang, David A. Ross, Angjoo Kanazawa. *AI Choreographer: Music Conditioned 3D Dance Generation with AIST++*. ICCV 2021. https://google.github.io/aistplusplus_dataset/

The source dances come from the AIST Dance Video Database:

> Shuhei Tsuchida, Satoru Fukayama, Masahiro Hamasaki, Masataka Goto. *AIST Dance Video Database: Multi-genre, Multi-dancer, and Multi-camera Database for Dance Information Processing*. ISMIR 2019.

`content/curated.txt` is only a list of names selected from the presets above (generated by `tools/make-curated.ps1`); it adds no content of its own.

## Base shaders

The 7 original MilkDrop 2 shader files in `code/resources/Milkdrop2/data/` (`blur_vs`, `blur1_ps`, `blur2_ps`, `comp_vs`, `comp_ps`, `warp_vs`, `warp_ps`) are part of MilkDrop 2 and are covered by its license in `LICENSE.txt`. Their text is identical to the files in the public Winamp source code, https://github.com/alexfreud/winamp (commit `0954e03b3acbc11b6c90298598db6b6469568d72`, path `Src/resources/data/Milkdrop2/data/`), except that our copies use CRLF line endings.
