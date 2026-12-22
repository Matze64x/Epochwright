<img src="assets/icon/epochwright.svg" width="96" alt="">

# Epochwright

A modern engine for playing Empire Earth (2001) on current systems.

It is an independent project with its own code. It contains nothing of the original game and needs an installed copy of
it, from which it reads the art, sounds, maps and data. It is not affiliated with the game's owners.

Status: early. Skirmishes against the computer on random maps can be played; the campaigns, multiplayer and music are missing.

## Building

Needs a C++23 compiler, CMake 3.25+, Ninja and a GPU with Vulkan 1.4.

```sh
git submodule update --init --recursive
cmake --preset release
cmake --build --preset release
./build/release/src/app/epochwright --game <directory with the game's Data directory>
```

`--help` lists the options. Without `--game`, it looks for the game itself and asks if it doesn't find it.

## Packaging

```sh
cmake --workflow --preset package
```

builds everything, runs the tests and writes the packages to `build/release/package`: a zip and, if
[Inno Setup](https://jrsoftware.org/isinfo.php) is installed, an installer. `-DENGINE_INNO_SETUP_COMPILER=<path of ISCC.exe>` tells
where its compiler is if it isn't found. The name, version and icon are set at the top of `CMakeLists.txt`.
