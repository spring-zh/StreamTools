# PIQE local implementation

`src/piqe.cpp` is a C++ adaptation of Michael Rutherford's MIT-licensed
[pypiqe](https://github.com/michael-rutherford/pypiqe), specifically
[`pypiqe/piqe.py`](https://github.com/michael-rutherford/pypiqe/blob/16bc40a2585a7519f021359b5569f05e6406ef51/pypiqe/piqe.py),
at upstream revision `16bc40a2585a7519f021359b5569f05e6406ef51`,
reviewed on 2026-11-30. Its license is included alongside this notice.
No Python, SciPy, model weights or MATLAB runtime are required or distributed.

Algorithm reference: N. Venkatanath et al., “Blind image quality evaluation
using perception based features,” NCC 2015, DOI
[10.1109/NCC.2015.7084843](https://doi.org/10.1109/NCC.2015.7084843).

This is **not** a MATLAB implementation or a claim of numerical equivalence
to MATLAB `piqe`. Local choices and changes:

- Native Y samples for YUV; 0.299R + 0.587G + 0.114B for RGB, ignoring alpha.
- Peak-normalize the frame to 0–255 and round; black frames avoid division by zero.
- Symmetric extension to 16-aligned sizes; 7×7 Gaussian, sigma 7/6,
  replicated filter borders; sample variance (N−1).
- Activity threshold 0.1, six-pixel edge segments, edge std threshold 0.1,
  center/surround noise rule and score smoothing follow the upstream implementation.
- The surrounding columns explicitly exclude both center columns 7 and 8.
  This corrects upstream's sequential `np.delete` shifted-index behavior.
- No active blocks: return “not applicable,” not a misleading poor-quality score.
- Score is bounded to 0–100. It is not a percentage of fidelity.
- Full-resolution scoring, at most 16M pixels. Only diagnostic images are reduced
  to 640×360. Tile-local separable convolution bounds working memory.
- Cancellation, asynchronous scheduling, bounded cache and UI overlays added.
- High-bit-depth input is normalized; this is not an HDR quality metric.

Scores and masks are heuristic. Animation, graphics, intentional blur and special
textures may be misclassified. They do not establish codec loss, detect temporal
defects, or replace reference comparisons and visual inspection.
