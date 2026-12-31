# LiViM

**Live Video Magnification** amplifies motion and color changes too subtle to see by eye. It works
live on a webcam or on a video file, and uses the Eulerian video magnification methods from
[MIT CSAIL](#references).

| Dark                               | Light                                |
| ---------------------------------- | ------------------------------------ |
| ![LiViM, dark](img/livim_dark.png) | ![LiViM, light](img/livim_light.png) |

Footage: [AVUM shaker testing](https://www.esa.int/ESA_Multimedia/Videos/2018/11/AVUM_shaker_testing)
(ESA).

## Features

- Motion magnification with a Laplacian pyramid, or phase-based with a Riesz pyramid (less noise)
- Color magnification, for example to show blood flow
- Live camera input and video files
- GPU processing through WebGPU (Vulkan, Direct3D 12, Metal), with a CPU fallback
- Side-by-side comparison with the original
- Region of interest and reduced processing resolution for slower machines
- Export to MP4, AVI or lossless MKV, also [headless](#headless-export)

## Installation

Download a package from the [Releases](../../releases) page:

| Platform | Files                                              |
| -------- | -------------------------------------------------- |
| Linux    | `.deb`, `.rpm`, `.AppImage` (x86_64, glibc 2.35+)  |
| Windows  | `.exe` installer, portable `.zip` (x86_64)         |
| macOS    | `.dmg` (Apple Silicon, macOS 14+)                  |

The video view needs OpenGL 3.3. The GPU engine needs a Vulkan, Direct3D 12 or Metal driver. Without
one, LiViM runs on the CPU.

The packages are not signed, so macOS and Windows block the first start:

- macOS: run `xattr -dr com.apple.quarantine /Applications/livim.app`, or try to open the app once and
  then allow it under System Settings > Privacy & Security.
- Windows: in the SmartScreen dialog, click "More info", then "Run anyway".

On Linux, camera access may require your user to be in the `video` group. The AppImage must be made
executable (`chmod +x`) and can be updated with
[AppImageUpdate](https://github.com/AppImageCommunity/AppImageUpdate).

## Usage

Open a file or a camera and choose what to show under **Display**: Processed, Original, Side-by-Side or
Top-and-Bottom. Original turns magnification off. The engine starts on the GPU if one is available. F11
toggles fullscreen, Esc leaves it.

The settings panel holds the engine, resolution, ROI, grayscale and the magnification parameters:

| Parameter          | Laplace | Phase | Color | Meaning                                                             |
| ------------------ | :-----: | :---: | :---: | ------------------------------------------------------------------- |
| Capture FPS        |    ✓    |   ✓   |   ✓   | Frame rate the footage was recorded at.                             |
| Amplification      |    ✓    |   ✓   |   ✓   | Strength of the effect. Also amplifies noise.                       |
| Cutoff Wavelength  |    ✓    |   ✓   |       | Higher values ignore finer structures and reduce noise.             |
| Frequency          |    ✓    |   ✓   |   ✓   | Band to amplify, in Hz and BPM. The upper limit is Capture FPS / 2. |
| Chroma attenuation |    ✓    |       |       | Higher values keep more color in the magnified motion.              |
| Levels             |    ✓    |   ✓   |   ✓   | Pyramid depth. More levels reach larger structures.                 |

Reset restores the defaults of the current mode.

To pick a region of interest, turn on one of the two buttons and drag a rectangle on the video:

- **Crop ROI** shows and magnifies only the region. Drag again to zoom in further.
- **Process ROI** keeps the full picture and magnifies only the region. Drag again to replace it.

There is one region at a time. Switching between the buttons keeps it. The reset button next to them
removes it.

For high-speed footage that plays back slowly, set **Capture FPS** to the real recording rate (e.g.
1000). Otherwise the frequency band is wrong. It does not change the playback speed.

If processing is too slow, files play slower but keep every frame, while cameras drop frames. Switch to
the GPU engine, lower the resolution or shrink the ROI.

### Export

The export dialog starts with the current settings. You can also choose the layout, output frame rate,
format and, for files, the frame range. Exports have no audio.

MP4 uses H.264 if an encoder is available and MPEG-4 Part 2 otherwise. The Linux packages always write
MPEG-4 Part 2, because their FFmpeg build has no H.264 encoder.

Camera exports record uncompressed frames to RAM first and process them afterwards. Recording stops at
8 GB.

### Headless export

```bash
livim --input face.mp4 --output pulse.mp4 --mode color --low 0.8 --high 1.5 --gpu
```

This runs without a window or display. It uses the CPU unless you pass `--gpu`. `livim --help` lists all
options.

## Troubleshooting

LiViM writes a log on every start and keeps the last 10. Attach the newest one to a bug report:

| Platform | Folder                                     |
| -------- | ------------------------------------------ |
| Linux    | `~/.local/share/livim/logs`                |
| Windows  | `%LOCALAPPDATA%\livim\logs`                |
| macOS    | `~/Library/Application Support/livim/logs` |

The log contains system details, the settings and the paths of opened files. If you start LiViM from a
terminal, it logs there instead. Headless exports log with `--verbose`.

## Building from source

You need a C++20 compiler, CMake 3.25 or newer, Ninja, nasm and [vcpkg](https://vcpkg.io) with
`VCPKG_ROOT` set. The first configure compiles Qt, OpenCV, FFmpeg and Dawn, which can take an hour or
more.

Linux also needs `patchelf` from your package manager. The script installs the other system packages
through apt, dnf or pacman, and sets up vcpkg:

```bash
scripts/setup-linux.sh --configure
cmake --build --preset gcc-release
./build/gcc/RelWithDebInfo/livim
```

Windows, in the x64 Native Tools prompt of Visual Studio 2022 with the C++ CMake tools:

```bat
cmake --preset msvc
cmake --build --preset msvc-release
```

macOS, with Xcode 16 or newer:

```bash
brew install cmake ninja nasm pkg-config autoconf autoconf-archive automake libtool
cmake --preset appleclang
cmake --build --preset appleclang-release
```

The `*-release` presets build RelWithDebInfo, the `*-debug` presets build Debug. `cmake --list-presets`
lists the compilers for your platform.

`ctest --preset gcc-release` runs the tests. GPU tests are skipped without a usable GPU.
`build/gcc/RelWithDebInfo/bench_magnification` compares CPU and GPU throughput.

`cmake --workflow --preset linux-dist` (or `windows-dist`, `macos-dist`) builds the packages into
`dist/`. Afterwards, `packaging/make-appimage.sh` turns the same Release build into an AppImage. It needs
`zsyncmake`.

## References

- Wu et al., [Eulerian Video Magnification](https://people.csail.mit.edu/mrub/evm/), SIGGRAPH 2012.
  Motion (Laplace) and Color.
- Wadhwa et al., [Phase-Based Video Motion Processing](https://people.csail.mit.edu/nwadhwa/phase-video/),
  SIGGRAPH 2013, and [Riesz Pyramids for Fast Phase-Based Video Magnification](https://people.csail.mit.edu/nwadhwa/riesz-pyramid/),
  ICCP 2014. Motion (Phase).
- MIT CSAIL [video magnification project](https://people.csail.mit.edu/mrub/vidmag/).

## License

GNU Affero General Public License v3.0 - see [LICENSE](LICENSE). A separate commercial license is
available from the maintainer. Third-party components, dynamically linked: Qt 6 (LGPLv3), OpenCV
(Apache-2.0), FFmpeg (LGPLv2.1+, no GPL components), dav1d (BSD-2-Clause), Dawn (BSD-3-Clause).

## Slopclaimer

The color and motion magnification algorithms, the pipeline and its various optimizations were part
of my bachelor thesis at Universität Tübingen in 2015. Reviving this work and creating an actually
useful program that doesn't crash every other click was a dream I never found time for.

This app is **heavily** vibecoded and to be honest, as a solo dev with a full-time job who doesn't
want money for this (I don't keep you from donating tho), it wouldn't be possible in this scope
without the help of AI.