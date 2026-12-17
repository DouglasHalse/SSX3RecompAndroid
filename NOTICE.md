# Third-party notices

## Launcher backdrop photograph (`android/res/drawable-nodpi/launcher_bg.webp`)

A photograph from Wikimedia Commons, cropped to 16:9, resized to 3200x1800 and
encoded as WebP: *Kanchenjunga South Peak*, by **Mukesh Jain**.
<https://commons.wikimedia.org/wiki/File:Kanchenjunga_South_Peak_(Unsplash).jpg>

CC0 1.0 Universal — no attribution required, and no condition on this project's
own licence; the photographer is named here because that is where the licence
record lives. <https://creativecommons.org/publicdomain/zero/1.0/>

## 5x7 bitmap font (`src/font5x7.h`)

The in-game options screen draws with the "classic" fixed-space 5x7 font from
[Adafruit-GFX-Library](https://github.com/adafruit/Adafruit-GFX-Library)
(`glcdfont.c`), transposed from its column-major form into one byte per glyph
row and embedded as printable ASCII 0x20..0x7E.

Adafruit-GFX-Library is BSD-3-Clause:

> Copyright (c) 2012 Adafruit Industries.
>
> Redistribution and use in source and binary forms, with or without
> modification, are permitted provided that the following conditions are met:
>
> 1. Redistributions of source code must retain the above copyright notice,
>    this list of conditions and the following disclaimer.
> 2. Redistributions in binary form must reproduce the above copyright notice,
>    this list of conditions and the following disclaimer in the documentation
>    and/or other materials provided with the distribution.
> 3. Neither the name of the copyright holder nor the names of its contributors
>    may be used to endorse or promote products derived from this software
>    without specific prior written permission.
>
> THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
> AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
> IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
> DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
> FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
> DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
> SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
> CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
> OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
> OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

## Mesa Turnip driver package (`android/assets/gpu_driver/turnip_v26.0.0_r8.zip`)

A pre-built copy of Mesa's freedreno/Turnip Vulkan driver for Adreno GPUs
(<https://gitlab.freedesktop.org/mesa/mesa>), compiled and packaged by
K11MCH1/AdrenoToolsDrivers release v26.0.0-rc08. Mesa is licensed under the
MIT licence; the package is redistributed here unmodified.

## libadrenotools (`third_party/libadrenotools`)

Rootless Adreno GPU driver loading, <https://github.com/bylaws/libadrenotools>,
commit 8fae8ce254dfc1344527e05301e43f37dea2df80, BSD-2-Clause. Includes its
submodule liblinkernsbypass.

## volk (`third_party/volk`)

A meta-loader for Vulkan, <https://github.com/zeux/volk>, tag 1.4.350, MIT.
Ships headers from KhronosGroup/Vulkan-Headers, tag vulkan-sdk-1.4.350.0,
Apache-2.0.
