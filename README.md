# BitScope · H.264 / H.265 / MPEG-4 / AV1 码流分析器

一个本地运行的 MP4、H.264 / AVC、H.265 / HEVC、MPEG-4 Part 2 Visual 与 AV1 码流分析工具，界面参考专业码流分析器的多窗格工作方式。现在提供跨平台 Qt 6 桌面版；原来的浏览器版仍然保留。

## Qt 桌面版（推荐）

需要 Qt 6.5 或更高版本、CMake 3.21 或更高版本，以及用于生成帧预览的 FFmpeg。

### 原始 YUV / RGB 图像预览

“打开文件”或拖入文件可导入 **I420、NV12、NV21、YUY2、UYVY、P010、RGBA、ARGB** 原始帧序列。
`.yuv`、`.raw` 及各像素格式后缀会先弹出设置框；MP4/IVF 的明确文件头优先识别为容器，未知类型会询问按码流还是原始像素导入。
原始文件没有可靠的格式头，不能仅凭大小自动确定像素格式和分辨率，必须确认参数。

- 设置像素格式、宽高、帧率、YUV 矩阵及有限/全范围；可设置各平面的字节行跨度和文件头偏移。行跨度 0 表示紧密排列。
- 文件名含 `1920x1080` 等尺寸或格式名时预填，普通参数沿用上次确认值；文件头和特殊跨度不跨文件沿用。
- 设置框实时计算每帧大小、完整帧数和时长；不足一帧的尾部数据需明确勾选忽略。取消不改变当前文件，导入后可点“修改原始图像参数”。
- 只为当前帧及可见列表生成预览，选中帧优先、直接按偏移读取；不读取整段视频到内存，不启动 FFmpeg，也不依赖前面的帧。缩略图缓存最多 180 张。
- 支持原有缩放/平移、时间线选帧、Y/U/V 或 R/G/B/A 灰度分量视图，悬停显示原始分量数值。原始模式隐藏 Slice、宏块、QP、参考关系等编码专属视图。

P010 按 **小端 16-bit 容器、高 10 位有效** 读取；RGBA / ARGB 指文件的字节顺序，Alpha 为非预乘。
当前预览输出 8-bit，不做 HDR 色调映射；10-bit 原始值仍可在悬停提示中查看。
时间由帧号和设置帧率计算，不是文件中携带的 PTS。支持逐帧浏览，暂不包含定时播放。
安全限制为最大 16384×16384（总像素不超过 64M）、单帧 256 MiB、最多 200000 帧；不支持每帧独立附加头或平面间额外间隙。
原始预览转换和 UI 回归采用内存/临时小样本测试，不增加打包脚本的视频转码步骤。

### 渐进式原分辨率预览

左侧帧列表继续使用宽 320 像素的 JPEG 缩略图。“画面 / 宏块”先显示快速预览，
选中帧稳定约 220 ms 且缩略图队列空闲后，后台从安全解码起点生成当前帧原分辨率图像。
预览上方显示当前质量和实际尺寸。

- H.264 / H.265 / MPEG-4 / AV1 均支持；每次只输出当前一帧 RGB，不为整个 GOP 保存大图，也不重复导出宏块日志。
- 大图没有缩放和 JPEG 压缩，但经过 **8-bit RGB 显示转换**，不是编码前原图，也不是 PSNR / PIQE 的输入；10-bit/HDR 不执行色调映射。
- 切帧或离开画面页会取消旧的大图请求；后到的缩略图不会覆盖已加载的大图。左侧缩略图与原来的宏块解析流程保持独立。
- 原分辨率图像按最近使用缓存最多 3 帧、合计不超过 96 MiB（不含解码器内部缓冲）。单帧上限 16M 像素，30 秒超时；首次随机跳帧仍需解码依赖帧，会有额外 CPU 和临时文件开销。
- 原分辨率生成失败或显示顺序不明确时保留现有预览，标签悬停可查看错误详情。检查解码输出数量及尺寸，避免悄悄绑定错帧。
- 原始 YUV/RGB 文件继续直接按需读取原分辨率，不增加第二次编码解码。

本地可通过 `BITSCOPE_FULL_PREVIEW=1` 运行 `BitScopePreviewSmoke` 验证原分辨率预览；
配合 `--verify-images` 与整文件解码的 RGB 像素逐帧对比。该验证不加入打包脚本。

### 画质评估：有参考 PSNR

打开“画质评估 → 有参考 · PSNR”，点击“设置参考原始文件…”，选择编码前的 YUV / RGB 并确认格式、尺寸等参数。
参考帧号 = 当前帧的 **POC 基准帧号 / 显示序号** + 偏移（均从 0 开始）。H.264/H.265 优先按 POC 生成编号并保留可推断的缺帧空位；取图使用单独的连续解码输出序号，不把空位计入取图序号。
点击“计算当前帧”后显示分量 PSNR、整体 PSNR、对齐帧号和耗时；完全相同显示 ∞。
YUV 分量按实际采样数量汇总平方误差后计算整体值，不直接平均 dB；RGB 整体值不含 Alpha，Alpha 单列。

- 默认不自动计算，也不在预览/宏块解码时额外导出像素；只有点击后才等待预览队列空闲启动。使用独立、低优先级的单线程计算池，解码器也限制为单线程；切帧、离开标签页、切换文件或手动取消均停止旧任务。
- 最多缓存 128 项小型数值结果，不缓存整帧原始像素；参考设置、帧偏移、POC 步长和文件大小/修改时间参与缓存区分。回到已计算帧直接显示结果。
- 原始文件直接读取对应帧；编码文件独立从文件起点解码至目标显示帧，以保留正确参考链。长文件后部首次计算可能较慢，120 秒超时停止；不保证手动计算时完全没有 CPU/磁盘竞争，但不会修改或阻塞原有解码队列。
- 不使用 JPEG、缩略图、缩放结果或 RGB 预览。禁止自动颜色/范围/位深转换；双方尺寸、位深及色度采样必须一致。用户需自行保证相同画面和色彩范围，帧率不同不自动重采样。
- 编码输入目前支持 8-bit 4:2:0、8-bit 4:2:2、10-bit 4:2:0。解码输出 PTS 与界面 PTS 不一致或无有效输出 PTS 时仅提示，不阻止 PSNR/PIQE；尺寸、像素格式、解码错误仍严格校验。AV1 无显示输出的单元不计算。
- H.264/H.265 裸流和 MP4 均按解码序列划分 POC 排序范围，IDR/BLA/EOS 重置后累加序列跨度，不对整文件 POC 简单排序。H.265 使用完整 POC，处理 CRA 起点被抑制的 RASL 及 `pic_output_flag`；H.264 POC type 0 使用活动帧头快照推导高位回绕，包括不含 B 帧的码流。MP4 评估按编码序列忽略编辑列表裁剪，以与编码前 YUV 对应；并不保证与编辑后的播放时间轴一致。
- “每帧 POC 步长”：H.265 默认按 1 处理，不因现存 POC 都是偶数而自动改成 2；H.264 默认从现存 POC 间隔分段推断。两者均可手动指定，切换文件恢复默认。例如 H.264 POC `0、2、6`、步长 2，对应 YUV `0、1、3`；H.265 POC `0、2、4`、默认步长 1，对应 YUV `0、2、4`，缺失空位保留而不顺延后续帧。H.264 自动推断不能识别所有规律性丢帧，尚未使用 Type 1 SPS 增量参数推导；缺少起止锚点、整段丢失或 POC 重置边界处的未知缺失也无法自动恢复，需结合源文件校准。显式标记不输出的图片不作为丢帧空位。不会向预览帧列表插入伪造画面。
- 非完整随机访问起点、同序列重复 POC、POC 元数据缺失、场图像、需要丢弃之前待输出图像的边界，以及 H.264 B 帧的 POC type 1/2、MMCO 5 重置暂不猜测映射。H.264 无 B 帧且没有完整 POC 时仍可按解码顺序评估，但会提示无法推断缺帧。其他编码容器暂沿用 PTS 排序，重复 PTS 导致身份不唯一时仍拒绝；不把 H.264/H.265 的 POC 规则套用于 AV1/MPEG-4。

PSNR 原始像素提取需要 FFmpeg 的 `rawvideo` 编码器/封装器及 `select`、`showinfo` 过滤器。
macOS CI 的精简 FFmpeg 构建已补齐这些功能；旧的精简打包版本需重新构建依赖。普通 FFmpeg 安装通常已具备。
没有向打包脚本加入 PSNR 视频转码测试；基础数值/调度测试使用临时小样本。

### 画质评估：无参考 PIQE

打开“画质评估 → 无参考 · PIQE”，点击“评估当前帧”，无需选择参考文件。
显示 0–100 的 PIQE 本地实现评分（越低通常越好）、活动块数、疑似块状失真/噪声块数及区域叠加图。
该分数不是画质百分比，与 PSNR 也不是同一尺度；颜色标记只是疑似失真，不是解码错误定位。

- 使用全分辨率原始亮度，RGB 使用加权灰度，Alpha 不参与；不使用预览 JPEG 或缩略图评分。
- 按需后台计算，等待预览空闲；与 PSNR 互斥执行。切帧、换文件或离开评估子页会取消任务。最多缓存 8 帧评分和小型诊断图；浏览普通预览不自动评估。
- 复用 PSNR 的像素提取路径和帧序映射，因此沿用上述编码格式、随机访问点限制；PTS 不一致仅提示。首次评估远端编码帧需要解码前面的参考链，并非只读取当前压缩帧。
- 16×16 评估块与码流中的宏块/CU 无关。至少 16×16、最多 16M 像素（支持 4K），不通过降采样绕过限制。
- 无活动块（如纯色/黑场）显示“不适用”。适合辅助检查自然图像；动画、文字或特殊纹理可能误判。不能评估卡顿、闪烁、运动连续性，也不能推断编码前后损失。
- 10-bit 按当前帧峰值归一化，不做 HDR 评价。不同场景/处理设置的分数不宜直接排名。
- 无模型下载、无新增运行时依赖。采用 MIT 许可 pypiqe 的本地 C++ 改编，**不声称与 MATLAB 数值完全一致**；算法差异和许可证见 `third_party/piqe/`，会随 macOS / Windows 包附带。

新增测试为小尺寸数值和界面调度回归，不向打包脚本添加视频转码测试。

### macOS 一键编译、独立打包

在项目根目录执行（也可在 Finder 双击 `package-macos.command`）：

```bash
./package-macos.command
```

打包电脑需要 Xcode Command Line Tools、CMake、Python 3.9+、Qt 6.5+（含 `macdeployqt`）、FFmpeg，
以及带本项目补丁的 HEVC `HM_180`、AV1 `inspect` 和 H.264 运动矢量提取器 `bitscope-avc-motion`。目标电脑不需要这些开发环境。
脚本会优先读取显式参数/环境变量，其次从已有的 `build-qt`、`build` 和专用打包构建目录查找分析器；
最后查询 PATH。全新源码克隆不包含分析器二进制，需要先按下方说明编译分析器。

需要指定依赖时：

```bash
./package-macos.command \
  --qt-prefix /opt/homebrew/opt/qt \
  --ffmpeg /opt/homebrew/bin/ffmpeg \
  --hevc-analyzer /path/to/HM_180 \
  --av1-inspect /path/to/inspect \
  --avc-motion /path/to/bitscope-avc-motion
```

也支持 `BITSCOPE_FFMPEG`、`BITSCOPE_HEVC_ANALYZER`、`BITSCOPE_AV1_INSPECT`、`BITSCOPE_AVC_MOTION` 环境变量。
使用 `--help` 查看全部参数。

每次生成一个新的 `dist/BitScope-macOS-架构-时间-随机后缀/`，不覆盖旧包：

- `BitScope.app`：独立运行应用，包含 Qt、FFmpeg 及其动态库、详细块分析器和 H.264 运动矢量提取器。
- `BitScope.zip`：可传输的应用压缩包，保留应用结构和符号链接。
- `使用说明.txt`：适用架构、最低 macOS 版本、签名和使用说明。
- `build-manifest.json`、`deployment.log`：依赖审计和部署日志，包含构建机路径，不必发给最终用户。
- 如仍有 `INCOMPLETE.txt`，说明打包失败或尚未结束，**不要分发**。

脚本在 `build-macos-package-arm64` 或 `build-macos-package-x86_64` 单独构建，
递归部署依赖，将加载路径改为应用内相对路径，检查所有 Mach-O 文件的架构和最低系统版本，
执行签名校验，并在不含 Homebrew 的 PATH 下进行启动检查。
最低系统要求取主程序、Qt、FFmpeg 和所有动态库的最大值，不能只降低主程序编译选项来支持旧系统。

默认只生成当前架构版本：Apple Silicon 对应 `arm64`，Intel 对应 `x86_64`，不是通用二进制。
要构建另一架构，使用 `--arch x86_64` 或 `--arch arm64`，同时提供对应架构的 Qt 和全部辅助程序/动态库；
建议在相应架构的 Mac 上分别构建和测试。

默认采用 ad-hoc 签名，**不等于 Apple 开发者签名或公证**，网络下载后仍可能被 Gatekeeper 拦截。
只对确认来源可信的应用，通过“系统设置 → 隐私与安全性”允许打开；不要关闭系统安全保护。
有 Developer ID Application 证书时可运行：

```bash
./package-macos.command --sign-identity 'Developer ID Application: Your Name (TEAMID)'
```

此参数启用 hardened runtime 和时间戳，但不会自动上传应用公证。
面向公众分发应另行完成 Apple 公证、staple，再重新生成 ZIP。
参考 [Qt macOS 部署文档](https://doc.qt.io/qt-6/macos-deployment.html) 和
[Apple 公证文档](https://developer.apple.com/documentation/security/notarizing-macos-software-before-distribution)。

脚本收集项目自带的第三方声明/补丁和本机依赖包可找到的许可证、安装清单；这并非完整的发行许可审查。
公开或商业发行前，需按实际 Qt/FFmpeg 构建配置及依赖许可证补齐相关许可/源码材料。
发布前还应在没有 Qt/Homebrew 的干净 Mac 上，实际验证各格式预览和块分析。

#### GitHub Actions 手动编译 Mac 版本

已提供 `.github/workflows/macos-build.yml`，支持手动构建，也由版本 Tag 发布流程调用；普通代码推送不会自动构建。

1. 将工作流及 `scripts`、`tests`、`third_party` 提交并推送；首次使用需将工作流合入默认分支。
2. 打开 **Actions → macOS build and package → Run workflow**，选择分支及 `architecture`：
   - `arm64`（默认）：Apple Silicon / M 系列，使用 `macos-15` runner。
   - `x86_64`：Intel Mac，使用 `macos-15-intel` runner。
   - `both`：分别构建上述两个版本，不是合并的 Universal App。
3. 成功后在运行页面的 **Artifacts** 下载 `BitScope-macOS-架构-运行编号`。
4. 解压下载文件，再解压内部的 `BitScope.zip`，将 `BitScope.app` 拷入应用程序文件夹。

不需要配置额外 Secret。工作流安装官方 Qt 6.8.3 macOS 二进制，自动从固定提交构建
带补丁的 HEVC / AV1 分析器，从 SHA-256 校验过的 FFmpeg 8.0.1 源码构建预览解码器，
再调用现有 `package-macos.command`。不依赖 Homebrew 的 Qt/FFmpeg 运行库或 Intel 预编译包。
缺少 CMake、pkg-config、NASM 时才通过 Homebrew 安装构建工具。
`homebrew-versions.txt`、`dependencies.json` 和 `build-manifest.json` 记录构建环境、源码提交、补丁哈希及最低系统要求。
成品包含运行依赖，使用者不需要安装 Homebrew、Qt 或 FFmpeg。
CI 版 FFmpeg 仅包含本工具所需的四种视频解码、MP4/裸流输入、缩放和 JPEG 输出，不是通用转码工具。

测试包括：脚本保护检查、界面控件回归、宏块日志解析、ZIP 解压及签名校验、
打包主程序解析四种合成码流、四种编码的预览，以及 H.264/MPEG-4 宏块、HEVC CU、AV1 Block 提取。
`tests/fixtures/codec-smoke.json` 保存可复现的合成测试视频及生成参数和校验值，不包含用户视频，
因此 CI 不需要额外的视频编码器。
测试从带空格的新路径执行，并移除 PATH 中的 Homebrew；测试驱动自身仍链接构建机 Qt，
不能代替真实干净 Mac 上的验收。测试失败只上传诊断，不上传成功包；成品默认保存 14 天。

默认 ad-hoc 签名，**未做 Apple 公证**，首次运行可能需要在“系统设置 → 隐私与安全性”允许打开。
最低 macOS 版本以包内 `使用说明.txt` 为准，不保证支持构建环境之前的所有系统。
手动构建仅上传 Artifacts，不发布 GitHub Release，也不修改仓库。版本 Tag 发布见下节。私有仓库运行可能消耗 Actions 配额。

本地全新克隆如需编译分析器，可安装依赖后执行：

```bash
brew install cmake qtbase pkgconf nasm
python3 scripts/build_macos_deps.py --arch arm64 --jobs 3
```

Intel Mac 将 `arm64` 改为 `x86_64`。完成后根据输出的 `dependencies.json` 中路径，
将 `hevc_analyzer`、`av1_inspect`、`ffmpeg`、`avc_motion` 分别传给打包脚本的
`--hevc-analyzer`、`--av1-inspect`、`--ffmpeg`、`--avc-motion`，并通过 `--dependency-notices` 传入该构建目录的 `licenses`。

### macOS / Linux

四种编码都支持悬停气泡，鼠标移开即隐藏；单击不锁定块，放大拖拽用于平移。
H.264 / MPEG-4 显示宏块，H.265 显示真实 CU / 所属 CTU，AV1 显示 Coding Block / 所属 Superblock。
尺寸、QP / QIndex、预测模式、变换和运动信息按各解码器实际导出能力显示；缺失数据不填零。
顶部编码卡显示熵编码类型；H.264 根据各 Slice 的活动 PPS 区分 CABAC / CAVLC / 混合，
MPEG-4 的 VLC 类别暂不细分 RVLC。原“学习 / 对比”标签已移除，当前帧统计保留。
帧表的类型与结构合并显示为 `P（完整帧）`、`INTER（Frame OBU）` 等；POC / Order Hint 位于 PTS 后，偏移列位于大小列后。
H.265 POC 从活动 SPS/PPS 和 Slice 头按解码顺序推导，处理 LSB 回绕、TemporalId、IDR/BLA/CRA、负 POC 和依赖分片；语法树保留原始 LSB 和推导值。
中途截取且缺少随机访问上下文时，POC 提示为片段基准；缺失头信息、分片 POC 冲突或不支持的多层 HEVC 不伪造数值。
运动矢量的位移表示当前块到参考采样位置，不是物体运动轨迹或编码器的搜索过程。
H.264 显示 L0 / L1；MPEG-4 显示前向 / 后向参考；H.265 按 PU 显示 L0 / L1、参考 POC 和 1/4 像素位移；
AV1 按 MV0 / MV1 显示参考槽名称与 1/8 像素换算（全局 / 仿射运动另有提示）。
H.265 直接复用已有 CU 分析的 `decoder_mv.txt`，不增加一次解码；其中 POC 属于分析片段，不等同于界面帧编号。
MV 按需异步提取，帧间重排使用帧标识绑定，最近四帧结果缓存；不随缩略图批量生成。
H.264 / MPEG-4 当前导出接口不提供精确参考索引 / MVP / MVD，8×8 内更小子分区未细分；场编码和非零左上裁剪暂不提供 MV，以免坐标误导。

本地构建运动提取器（需要 C/C++ 编译器、make、curl、patch、pkg-config；工作目录必须尚不存在）：

```bash
bash scripts/build-motion-helper.sh "$PWD/build-motion-local" 4
cmake -S . -B build -DBITSCOPE_AVC_MOTION_EXECUTABLE="$PWD/build-motion-local/bitscope-avc-motion"
```

脚本使用校验过的 FFmpeg 8.0.1 源码，补齐 MPEG-4 B-VOP 的真实运动表导出，静态链接最小解码库。
直接用系统 FFmpeg 开发库编译的旧提取器不能保证 MPEG-4 B 帧矢量正确，新版未打补丁的构建会明确拒绝这类帧，避免把未填充数据显示成零运动。
完整 CI 依赖脚本会自动构建带补丁的提取器。

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
cmake --install build --prefix dist
```

若要启用 H.265 真实 CTU/CU 四叉树，配置时指定修改后的 Gitl/HM-18 解析器：

```bash
git -C /path/to/GitlHEVCAnalyzer apply --ignore-space-change \
  /path/to/BitScope/third_party/hevc-cu-analyzer/bitscope-output-frames.patch
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DBITSCOPE_HEVC_ANALYZER=/path/to/HM_180
```

若要启用 AV1 真实 Coding Block、块级 QIndex、预测/变换模式、参考帧和运动矢量，先将官方 libaom 以 inspection 模式构建，再把 `inspect` 帮助程序打包进应用：

```bash
git -C /path/to/aom apply \
  /path/to/BitScope/third_party/aom-inspection/inspect-output-start.patch
cmake -S /path/to/aom -B /path/to/aom-build -DCMAKE_BUILD_TYPE=Release \
  -DCONFIG_INSPECTION=1 -DENABLE_EXAMPLES=1 -DENABLE_TESTS=0
cmake --build /path/to/aom-build --target inspect --parallel

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DBITSCOPE_AV1_INSPECT_EXECUTABLE=/path/to/aom-build/examples/inspect
```

运行时也可以通过 `BITSCOPE_AV1_INSPECT` 指向该帮助程序。Windows 下对应文件会在应用内命名为 `av1inspect.exe`。

macOS 可运行 `build/BitScope.app`，Linux 通常运行 `build/BitScope`。也可以把裸码流路径作为启动参数：

```bash
./build/BitScope /path/to/input.h264
# 或 MP4 / MOV 容器
./build/BitScope /path/to/input.mp4
# MPEG-4 Part 2 裸码流
./build/BitScope /path/to/input.m4v
# AV1 low-overhead OBU 或 IVF
./build/BitScope /path/to/input.obu
```

### Windows

#### GitHub Actions 自动编译、打包（Mac 上也能操作）

已提供 `.github/workflows/windows-build.yml`，使用 GitHub 的 `windows-2022` x64 环境，
安装 Qt 6.8.3 MSVC x64 和 NASM，并调用与本地相同的 `package-windows.ps1`。
无需在 Mac 安装 Windows，也不需要配置额外的仓库 Secret 或个人访问令牌。

1. 将本项目源码（包括 `.github`、`scripts`、`third_party`、`tests`）提交并推送到自己的 GitHub 仓库。
   不要上传 `build*`、`dist` 或测试视频。
2. 打开仓库的 **Actions → Windows x64 build and package → Run workflow**。
   首次使用时，工作流文件要先合入默认分支，网页才会显示手动运行按钮。
3. 选择分支并运行。成功后打开该次运行页面，在 **Artifacts** 下载 `BitScope-windows-x64-运行编号`。
4. 解压下载的 artifact，再解压其中的 `BitScope-windows-x64.zip`，保留完整 `BitScope` 文件夹。
5. 在 Windows 10/11 x64 上运行 `BitScope.exe`。干净电脑可能需要先运行
   `prerequisites/VC_redist.x64.exe` 安装微软 C++ x64 运行库。

工作流支持手动构建，也由版本 Tag 发布流程调用；普通代码推送不会自动运行。
本构建工作流只上传构建产物，不创建 GitHub Release、不推送代码；权限仅 `contents: read`。
仓库或组织如限制 Actions，需要允许工作流引用的 `actions/*` 和 `jurplel/install-qt-action`。
Actions 引用固定提交 SHA，两个分析器源码固定提交，FFmpeg 固定版本并校验 SHA-256。
测试失败不会上传“成功包”，仅保留构建诊断；默认 artifact 保存 14 天。

自动检查包括：PowerShell 语法/参数与 x64 格式检查、主程序启动、四种编码的合成视频预览、
H.265 CU 和 AV1 Coding Block 提取、界面截图。测试文件在构建时生成，不使用个人视频。
运行检查把程序复制到新路径，并从 PATH 移除 Qt/编译工具；这不能代替真实干净 Windows 电脑的验收。

### 版本 Tag 自动构建与 GitHub Releases 发布

已提供 `.github/workflows/release.yml`。先将本次工作流、脚本、测试提交并推送，
再在**包含这些文件的提交**上创建版本 Tag，并推送该 Tag：

```bash
git tag -a v1.0.0 -m "BitScope v1.0.0"
git push origin v1.0.0
```

只在本地打 Tag 不会触发。普通 `git push` 分支更新仍不会自动构建。
Tag 格式支持 `v主版本.次版本.修订号`，如 `v1.0.0`；预发布支持
`v1.1.0-alpha.1`、`v1.1.0-beta.1`、`v1.1.0-rc.1`，自动标为 **Pre-release**。
其他 `v` 开头的 Tag 会在校验阶段失败，不启动平台构建；非 `v` 开头的 Tag 不触发。

在 **Actions → Version tag build and release** 查看进度。流程复用现有构建和测试，
同时生成 Windows x64、macOS arm64、macOS x86_64 三个版本。
全部成功才创建 Release 草稿，上传全部附件后自动正式发布；任何平台构建失败均不发布。
正式版附件示例：

- `BitScope-v1.0.0-windows-x64.zip`
- `BitScope-v1.0.0-macOS-arm64.zip`
- `BitScope-v1.0.0-macOS-x86_64.zip`
- `SHA256SUMS.txt`，以及带版本/平台前缀的构建清单、Mac 使用说明和测试记录。

这些 ZIP 就是现有打包脚本产物，仅重命名，不重新压缩，也不修改签名或执行权限。
Tag 用于 Release 标题和附件版本命名，不会自动修改源码中的应用版本常量。
Release 自动生成更新说明，并记录源代码提交。macOS 仍是 ad-hoc 签名、未公证，
Windows 仍未签名；此功能不代替签名、公证或第三方许可/源码分发义务审查。

无需新增 PAT 或 Secret，使用 GitHub 自带 `GITHUB_TOKEN`，仅发布任务申请 `contents: write`。
仓库/组织策略需允许该权限及所引用的 Actions；建议限制谁能创建 `v*` Tag。
运行工作流的 Tag 指向哪次提交，就构建哪次提交，不会自动使用分支最新代码。

失败时，在该次运行中选择 **Re-run failed jobs**；成功平台产物仍在有效期内时可直接复用。
若 Artifacts 已过期（默认 14 天），选择 **Re-run all jobs**。
上传中断只保留草稿，再次运行可续传覆盖本流程同一提交的草稿附件；
已公开发布的版本或手工创建的草稿不会被自动覆盖。修订版本请打新 Tag，勿移动旧 Tag。
GitHub 网页先创建已发布 Release 再触发构建的方式不受此流程支持，请先推送 Tag。

本地可运行轻量发布逻辑测试，不编译、不转码，也不会创建实际 Release：

```bash
python3 -m unittest discover -s tests -p 'test_release.py' -v
```

实现参考：[GitHub CLI 创建 Release](https://cli.github.com/manual/gh_release_create)、
[上传附件](https://cli.github.com/manual/gh_release_upload)、
[发布草稿](https://cli.github.com/manual/gh_release_edit)。

### Windows 本地一键打包

安装 Visual Studio 2022（C++ 桌面开发和 Windows SDK）、Qt 的 `msvc2022_64` 组件、
CMake 3.21+、Git、PowerShell 7 和 NASM。确保 `cmake`、`git`、`nasm` 在 PATH 中。
运动提取器还需要 MSYS2 UCRT64，安装 `make patch tar curl nasm mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-pkgconf`。
默认使用 `C:\msys64`，其他位置通过 `BITSCOPE_MSYS2_ROOT` 指定；主程序仍使用 MSVC，二者通过独立进程通信。
在 **PowerShell 7** 中执行（替换 Qt 路径）：

```powershell
pwsh -NoProfile -File .\package-windows.ps1 -QtPrefix C:\Qt\6.8.3\msvc2022_64
```

脚本默认自动下载/构建缺失的视频分析工具：

- `scripts/build-windows-deps.ps1`：获取固定提交的 Gitl/HM、libaom，应用项目补丁并编译，
  下载校验过的 FFmpeg 8.0.1 essentials Windows x64 版本，并独立编译带补丁的 H.264 / MPEG-4 运动矢量提取器。
- `scripts/hevc-helper/CMakeLists.txt`：只构建 HEVC 参考解码/分析器，不构建上游 Qt GUI。
- `package-windows.ps1`：编译主程序，通过 `windeployqt` 部署 Qt，复制辅助工具和声明，
  下载并验证微软签名的 VC++ 运行库安装器，测试后输出文件夹和 ZIP。
- `scripts/test-windows-package.ps1`：运行实际视频/块解析测试。

每次输出到新的 `dist/BitScope-windows-x64-时间-随机后缀/`，不覆盖旧包。
里面的 `BitScope/` 是完整应用目录，`BitScope-windows-x64.zip` 是分发包，
`build-manifest.json` 记录源提交、文件哈希和测试状态。
如仍有 `INCOMPLETE.txt`，说明打包中断或失败，不能当作成品分发。

已有 Windows x64 分析工具时，可以全部显式指定，跳过下载/构建分析器：

```powershell
pwsh -File .\package-windows.ps1 `
  -QtPrefix C:\Qt\6.8.3\msvc2022_64 `
  -FFmpeg C:\tools\ffmpeg\bin\ffmpeg.exe `
  -HevcAnalyzer C:\tools\HM_180.exe `
  -Av1Inspect C:\tools\av1inspect.exe `
  -AvcMotion C:\tools\bitscope-avc-motion.exe `
  -VcRedist C:\tools\VC_redist.x64.exe
```

分析器必须包含本项目补丁；脚本不接受 macOS、ARM64 或 x86 二进制。
显式提供的共享库构建会复制工具同目录 DLL，遇到同名不同内容的 DLL 会报错。
主程序和 Qt 库仍需 MSVC 2022 x64 兼容，不能混用 MinGW 库。
`-SkipTests` 仅用于排查，生成清单会标记未测试；Actions 不使用此选项。

首次准备依赖需要访问 GitHub、Qt 下载站、AOM、HM 上游和微软下载站。
依赖构建保留在 `build-windows-deps`，不会改动用户已有源码目录。
程序默认未做 Windows 代码签名；公开分发前请按实际依赖的许可证补齐相关许可与源码材料，
并在 Windows 实机上验证。本项目随附的 FFmpeg 包是第三方 GPL 构建。

参考：[Qt Windows 部署](https://doc.qt.io/qt-6/windows-deployment.html)、
[GitHub 手动运行工作流](https://docs.github.com/en/actions/how-tos/manage-workflow-runs/manually-run-a-workflow)、
[FFmpeg Windows 构建来源](https://www.gyan.dev/ffmpeg/builds/)。

预览功能会按顺序查找：`BITSCOPE_FFMPEG` 环境变量、程序同目录的 `ffmpeg` / `ffmpeg.exe`、macOS Homebrew/MacPorts 常用目录、Linux 常用目录以及系统 `PATH`。因此从 Finder 双击启动也能识别 `/opt/homebrew/bin/ffmpeg`。没有 FFmpeg 时，码流和语法分析仍可正常使用，画面区域会显示明确的安装提示。

当前帧预览失败时，底部状态栏会持续显示红色错误原因，不会被宏块加载完成等后台消息覆盖。点击右侧“错误详情”可查看并复制帧号、解码范围、FFmpeg 路径与参数、图片路径、关键错误和末尾日志（为避免宏块调试日志过大，保留最后 8 条关键日志及最后 12 行，每行最多 1000 字符）。重新选中失败帧可重试；成功生成预览后错误自动清除。

MPEG-4 开放 GOP 预览保留最近 I-VOP 的按需解码，只在请求跨 GOP 的前导 B-VOP 时回退到前一个 I-VOP。解码起点处因缺少旧参考而被跳过的 B-VOP 不参与图片和宏块的输出编号，避免尾帧“加载失败”或后续帧错位；若实际输出数量仍与预期不符，则报告错误而不是绑定错误画面。

对于帧内刷新码流，Recovery Point 不会被当成 IDR 使用。预览器会结合 `recovery_frame_cnt` 从上一个已经完成恢复的点连续解码，避免每逢普通 I Slice / Recovery Point 就丢失历史参考而出现绿屏。文件开头若本身缺少前置参考帧，则恢复计数完成前的画面仍无法无损重建。

### 快速验证解析器

```bash
./build/BitScope --analyze /path/to/input.h264
```

该命令不打开主界面，会输出编码、尺寸、帧数、码流单元数量和首帧结构的 JSON 摘要。

## 浏览器版（保留）

直接双击 `index.html`，或在本目录运行：

```bash
python3 -m http.server 8765
```

然后访问 `http://127.0.0.1:8765`。点击“打开码流”，也可以把文件直接拖到页面中。文件只在本机浏览器内解析，不会上传。

建议使用上面的本地服务方式打开。常规 IDR 码流可直接使用浏览器硬件解码生成预览；像测试文件这样只有 Recovery Point、没有 IDR 的码流会自动按需加载本地软件解码组件。浏览器安全策略不允许 `file://` 页面启动该组件。

## Qt 桌面版功能

- 自动识别 MP4 / MOV 中的 `avc1` / `hvc1` / `hev1` / `mp4v` / `av01`，以及 H.264、H.265、MPEG-4 Part 2 `.m4v`、AV1 `.obu/.av1` low-overhead OBU 与 `.ivf`
- 码流单元列表：H.264/H.265 NAL、MPEG-4 Visual 起始码或 AV1 OBU 类型、偏移、大小与时间层
- 按帧聚合：I / P / B / S 或 AV1 KEY / INTER / INTRA_ONLY / SWITCH / SHOW_EXISTING，PTS、POC / Order Hint、大小与帧头数量
- 后台解析大文件，主界面保持响应
- 帧列表按可见区域分批调用本机 FFmpeg 生成缩略图；当前选中帧优先于其他缩略图，从最近的随机访问点 / Recovery Point 解码并缓存
- 缩略图使用 180 帧上限的 LRU 缓存，长时间滚动大码流时不会无限增加内存占用
- 每帧画面预览以及 H.264 宏块、H.265 CTU/CU、AV1 64×64 或 128×128 Superblock 与实际 Coding Block 边界、地址、当前可见尺寸和像素坐标；边缘不完整单元按原图像素比例绘制，支持工具栏或滚轮缩放、放大后拖动和双击恢复适合窗口
- H.264 软件解码后的逐宏块实际 QP、预测类型码、QP 热力图，以及当前帧 QP 平均值、中位数、最小/最大值、标准差和宏块类型占比
- MPEG-4 Part 2 Visual 解析 Visual Object Sequence、VOL、GOV 和 VOP，显示 I/P/B/S-VOP、`vop_time_increment`、`vop_quant`、f-code、宏块实际 QP/预测类型、参考关系与 QP 热力图
- AV1 解析 OBU header、Sequence Header、Frame Header / Frame OBU、Tile Group 与 Metadata OBU，显示 profile/level、位深、色度采样、Superblock 尺寸、Order Hint、reference slots 和 `refresh_frame_flags`
- AV1 通过 libaom inspection 按需导出真实 Coding Block；支持 4×4 到 128×128 及 4×8、8×4、16×64、64×16 等非方形块，显示 Y/UV 预测模式、变换尺寸/类型、块级 QIndex、Segment、Skip、IntraBC、参考帧和运动矢量，并提供 QIndex 热力图与当前帧统计
- Slice 分区着色：H.264 / H.265 多 Slice 帧按 Slice 编号分配颜色，即使预测类型相同也能区分；单 Slice 帧保留 I/P/B 类型色。悬停查看所属编号，关闭分区开关同时隐藏填色和边界。仅更改显示，不增加解码任务；覆盖范围仍按起始地址推导，并未补充 Tiles 等复杂扫描排列的精确映射。
- 帧内预测悬停提示：H.264 按实际 4×4 / 8×8 / 16×16 子块显示亮度和色度模式，H.265 按 PU 显示模式，AV1 显示基准角度和 angle_delta（以及 Filter Intra / Palette）。橙色箭头是参考邻边到块内的预测方向示意，不是运动矢量；DC / 平面 / PCM 等不绘制单一方向箭头。H.264 与 MV 共用按需任务和缓存：开启网格时，当前可见帧预览到达后请求细分；也可由悬停触发。HEVC / AV1 复用已有块解析，不额外启动一次解码。请同步更新随包辅助程序；旧版缺失字段会明确提示，不猜测方向。H.264 场编码 / MBAFF、非零左上裁剪仍不支持该映射，4:4:4 色度模式不从亮度推测。
- H.264 网格：灰色为 16×16 宏块边界，橙色为帧内预测块及其分组外框，青色为 MV 导出区域及其外层分区（不是变换块）。默认显示较大分块；4×4、4×8、8×4 等小块仅在鼠标悬停的宏块内展开，移开收起，无需单击锁定。含 4×4 的区域默认保留对应 8×8 网格：帧内 Intra_4x4 同时保留 16×16 宏块外框与 8×8 可视分组，实际预测模式仍为 4×4；帧间小分区保留所属 8×8 分区外框。全帧网格路径缓存，悬停只读取当前宏块索引，不遍历全帧；过密的大块网格放大后显示。不为缩略图列表逐帧提取细分数据，未获取时保留宏块边界。
- AV1 与 H.265 块分析采用“当前帧优先”：根网格和 Slice 范围立即显示；选中帧画面一生成就以正常优先级单独补充叶子块，完成后再低优先级预取可见帧；切换帧会取消旧预取。H.265 只输出请求帧的 CU 文本，AV1 只序列化目标范围的 inspection JSON
- H.265 预览区分 IDR/BLA、CRA 与前导 RASL：从 CRA 按需解码时会校正被抑制图像造成的编号偏移，并按 MP4 PTS 将显示顺序画面对回解码顺序帧；真正失败的缩略图会显示错误状态，重新选中可重试
- H.265 通过参考解码器按需导出 CTU 内部四叉树；独立的“CTU / CU”页面显示每个叶子 CU 的编码尺寸、深度、分区模式、预测类别、QP 和近似 CABAC 字节数
- MP4 / MOV 中的 H.264、H.265、MPEG-4 Part 2 和 AV1 视频轨道，支持解析采样表、长度前缀 NAL、`mp4v/esds` 与 `av01/av1C`；“文件视图”按层级显示 ISO BMFF Box、偏移、大小、关键字段和 Hex
- 独立区分 IDR、普通 I、I/P 混合 Slice，以及完整帧、多 Slice 分片帧和起始分片缺失
- 每帧 Slice 清单及 Slice Header 字段级解析
- H.264/H.265 SEI 类型识别；Recovery Point 展开为 `recovery_frame_cnt`、`exact_match_flag`、`broken_link_flag` 等字段
- 逐帧参考关系、文件外缺失参考和反向被引用帧
- 时间线参考箭头、Recovery Point 标记和选中帧依赖摘要
- H.264 SPS / PPS、VUI、Slice、POC 和 QP 基础信息
- H.265 SPS / PPS、CTB、Slice Segment、Slice Type、POC 字段
- RBSP 防竞争字节移除、Exp-Golomb `ue(v)` / `se(v)` 解码
- 语法树、十六进制、摘要、筛选、搜索、时间线与键盘快捷键

## 快捷键

- `Ctrl / ⌘ + O`：打开码流
- `↑ / ↓`：选择上一帧或下一帧
- `Ctrl / ⌘ + 1`：帧视图
- `Ctrl / ⌘ + 2`：码流单元视图
- `Ctrl / ⌘ + 3`：MP4 文件 / Box 视图（仅容器文件）
- `/`：聚焦搜索框

> Qt 桌面版支持 MP4 / MOV 中的 H.264、H.265、MPEG-4 Part 2 `mp4v` 和 AV1 `av01` 视频轨道；浏览器版目前仍面向 H.264/H.265 裸视频流。MKV、TS、WebM 等其他容器暂未直接支持。

> AV1 没有 H.264 的固定宏块概念。工具把 libaom inspection 导出的 4×4 MI 网格按 `blockSize` 合并为真实 Coding Block，因此画面中的方形/非方形块边界和 QIndex 均来自熵解码结果，不是根据画面估算。未打包 `av1inspect` 时仍会显示 Sequence/Frame Header、参考槽和 Superblock 根网格，并明确提示块级数据不可用。

> H.265 没有 H.264 的固定宏块概念。工具从 SPS 确定最小 CU 到最大 CTU 的合法尺寸，再由随应用打包的 HM-18 解析器实际解码 CABAC 语法，因此画面中的叶子 CU 边界不是根据画面或码率估算的。未打包该帮助程序时，仍可正常查看 CTU 根网格和其他码流信息。

## 第三方组件与隐私

Qt 桌面版只在本机读取和分析文件，帧预览通过本机 FFmpeg 子进程生成，不会上传码流。H.265 CU 树使用修改后的 [Gitl HEVC Analyzer](https://github.com/lheric/GitlHEVCAnalyzer) / HM-18 参考解码器，修改说明和完整许可见 `third_party/hevc-cu-analyzer/NOTICE.md`。AV1 块数据使用官方 [libaom](https://aomedia.googlesource.com/aom/) 的 inspection 示例，许可见 `third_party/aom-inspection/`。浏览器版的无 IDR 预览回退使用本地打包的 `@ffmpeg/ffmpeg 0.12.15` 与 `@ffmpeg/core 0.12.10`，许可与来源见 `vendor/ffmpeg/NOTICE.md`。
