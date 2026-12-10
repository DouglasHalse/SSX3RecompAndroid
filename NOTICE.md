# Third-party notices

## Launcher backdrop photographs (`android/res/drawable-nodpi/launcher_bg_*.webp`)

Five photographs from Wikimedia Commons, each cropped to 16:9, resized to
3200x1800 and encoded as WebP. They are CC0 — no attribution required, and no
condition on this project's own licence — but the photographers are named here
because that is where the licence record lives.

| File | Photographer | Source |
|---|---|---|
| `launcher_bg_alpine_sunset.webp` | Nitish Meena | <https://commons.wikimedia.org/wiki/File:Snowy_mountains_at_dusk_(Unsplash).jpg> |
| `launcher_bg_dusk_ridge.webp` | Nathan Anderson | <https://commons.wikimedia.org/wiki/File:Clouds_over_Silverthorne_mountains_(Unsplash).jpg> |
| `launcher_bg_twilight_peak.webp` | Nathan Anderson | <https://commons.wikimedia.org/wiki/File:Night_falls_on_a_Silverthorne_mountain_(Unsplash).jpg> |
| `launcher_bg_moonlit_massif.webp` | Mukesh Jain | <https://commons.wikimedia.org/wiki/File:Kanchenjunga_South_Peak_(Unsplash).jpg> |
| `launcher_bg_matterhorn_sunset.webp` | Sam Ferrara | <https://commons.wikimedia.org/wiki/File:Sunset_over_Matterhorn_(Unsplash).jpg> |

CC0 1.0 Universal: <https://creativecommons.org/publicdomain/zero/1.0/>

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
