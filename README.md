# ffmpeg-vc1
This filter decodes VC-1 and Windows Media Video 9 with the decoders of FFmpeg, all profiles, progressive or interlaced.

## How to use it

| Source | `with` |
|---|---|
| `.wmv`, `.asf` | `asfdmx_1;ffmpeg-vc1_1` |
| MP4 | `isobmff_1;ffmpeg-vc1_1` |
| Transport stream, Blu-ray | `mpegdmx_1;ffmpeg-vc1_1` |

## What is read

- VC-1 Advanced profile, progressive or interlaced, and WMV 9, Simple and Main profiles.
- The pictures come out in 4:2:0, 8 bits, the only kind there is in VC-1. Those that are
  interlaced keep their lines as they are.

Windows Media is a trademark of Microsoft.

## Requirements

[CMake](https://cmake.org/) is used as a build system. To install it, follow
[Debian build instructions](developing_in_debian.md).

[Emscripten SDK](https://emscripten.org/) is required for building
WebAssembly artifacts. To install it, follow the
[Download and Install](https://emscripten.org/docs/getting_started/downloads.html)
guide:

```bash
cd $OPT

# Get the emsdk repo.
git clone https://github.com/emscripten-core/emsdk.git

# Enter that directory.
cd emsdk

# Download and install the latest SDK tools.
./emsdk install latest

# Make the "latest" SDK "active" for the current user. (writes ~/.emscripten file)
./emsdk activate latest
```

## Building the accessor

```bash
# Setup EMSDK and other environment variables. In practice EMSDK is set to be
# $OPT/emsdk.
source $OPT/emsdk/emsdk_env.sh

# Assuming you are in the root level of the cloned repo :
emcmake cmake .
emmake make
```

Once built, you can use and distribute ffmpeg-vc1_1.wasm with your universal tags.

## Documentation

For more details, please visit our documentation at https://bevara.com/documentation/develop/.
