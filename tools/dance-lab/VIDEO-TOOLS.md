# External tools for `video_to_content.py`

`video_to_content.py` turns dance steps captured from a video into dance-engine content
(`content/dance/{motions,phrases}/<ns>/`, `styles/<ns>.json`). The capture tools and their model files are large
and have their own licences, so none of them is kept in this repository. Install them outside the repo, next to it
in `research-data/`.

| Tool | What it does here | Where to get it |
|---|---|---|
| yt-dlp | downloads the video | https://github.com/yt-dlp/yt-dlp (Windows: `winget install yt-dlp.yt-dlp`) |
| FFmpeg | cuts sections at 30 fps, extracts audio and frames | https://ffmpeg.org (installed with yt-dlp by winget) |
| GVHMR | video → world-grounded SMPL-X pose per frame | https://github.com/zju3dv/GVHMR (Python 3.10, PyTorch 2.3 + CUDA 12.1) |
| GVHMR weights (GVHMR, HMR2, ViTPose-H) | GVHMR's networks | the Google Drive folder linked in GVHMR's `docs/INSTALL.md` |
| YOLOv8x | person tracking for GVHMR | https://github.com/ultralytics/assets/releases (`yolov8x.pt`) |
| SMPL-X v1.1 body model | needed by GVHMR | https://smpl-x.is.tue.mpg.de (sign-up, non-commercial licence, no redistribution) |
| SMPL 1.1.0 body model | needed by GVHMR | https://smpl.is.tue.mpg.de (sign-up, non-commercial licence, no redistribution) |
| PyTorch3D (rotation code only) | GVHMR's rotation maths on Windows | https://github.com/facebookresearch/pytorch3d (v0.7.6, `pytorch3d/transforms`) |
| numpy (+ matplotlib for checks) | this converter | https://pypi.org/project/numpy |

Only the joint angles retargeted onto this project's own character end up in the content, never SMPL data or video.
Disk use of a full setup is about 14 GB (GVHMR environment 5.7 GB, model files 6.2 GB).
