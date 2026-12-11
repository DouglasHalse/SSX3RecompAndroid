# 16 KB pages

Android 15 introduced devices with 16 KB memory pages. The loader refuses a
shared library whose `PT_LOAD` segments are aligned to 4 KB — the app dies at
startup with `has invalid ELF alignment`, which reads like a missing file.
Google Play requires 16 KB support for apps targeting API 35 and up.

There are three libraries in the APK and all three must be aligned, including
the one this repository does not build.

## The two we build

`CMakeLists.txt`, in its `ANDROID` branch:

```cmake
add_link_options(-Wl,-z,max-page-size=16384)
```

## SDL2

SDL2 is built from source outside this repository and needs the same flag:

```sh
cmake -S SDL2-2.30.9 -B sdl-build-16k -G Ninja \
  -DCMAKE_MAKE_PROGRAM=<ninja> \
  -DCMAKE_TOOLCHAIN_FILE=<ndk>/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=<prefix> \
  -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF \
  -DCMAKE_SHARED_LINKER_FLAGS=-Wl,-z,max-page-size=16384
ninja -C sdl-build-16k install
```

`android/build_apk.sh` takes it as `SDL_LIB` (default `C:/Android/sdl-prefix-16k/lib/libSDL2.so`).

## Verifying, without a 16 KB device

```sh
llvm-readelf -l libmain.so | awk '/^  LOAD/{print $NF}'     # 0x4000
```

`build_apk.sh` runs that on all three libraries and stops the build otherwise,
because a 4 KB SDL2 is invisible until a 16 KB phone refuses to start the app.
A 4 KB device runs a 16 KB-aligned APK unchanged, so this costs nothing on
older hardware.

The ZIP's own alignment is not part of this: the libraries are packaged
compressed and the installer extracts them, so the ELF segment alignment is
what the loader reads. `zipalign -P 16` (build-tools 35 and up) would matter
only for an APK that ships them uncompressed with `extractNativeLibs="false"`.
