# FFmpeg motion-vector extraction

Source: https://ffmpeg.org/releases/ffmpeg-8.0.1.tar.xz

SHA-256: `05ee0b03119b45c0bdb4df654b96802e909e0a752f72e4fe3794f487229e5a41`

The independent `bitscope-avc-motion` process uses libavcodec / libavutil.
The minimal build uses FFmpeg's LGPL-2.1-or-later configuration, without GPL or
nonfree options. The Windows preview executable is a separate distribution with
its own license; this notice does not cover it.

`mpeg4-b-mvs.patch` records decoded / derived MPEG-4 Part 2 B-picture vectors in
the existing per-picture motion tables when `AV_CODEC_EXPORT_DATA_MVS` is enabled.
Upstream 8.0.1 does not populate these tables for B pictures. The patch does not
change motion compensation and is inactive for normal preview decoding.
Field-vector mapping is not supported by the helper and is rejected explicitly.

`h264-intra-modes.patch` adds the private `bitscope_intra_target` decoder option.
For the requested packet PTS only, it exports the reconstructed luma prediction
mode of each 4x4 / 8x8 / 16x16 intra block and the chroma mode. Edge-specific DC
implementations are normalized to the standard DC mode; PCM is marked separately.
The helper captures these records in the same decode pass as motion vectors and
appends a `BSINTRA1` section. This option defaults to disabled and does not change
reconstruction. Interlaced/MBAFF and nonzero top/left crops remain explicitly
unsupported; 4:4:4 chroma directions are not inferred from the luma modes.

Build source and instructions are in `scripts/avc-motion-helper/main.cpp` and
`scripts/build-motion-helper.sh` in the BitScope source tree. The build outputs
include FFmpeg's license, this patch, helper source and the build script.
Distributors must retain the notices and satisfy LGPL source/relinking obligations.
