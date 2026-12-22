# engine

A modern engine for playing Empire Earth (2001) on current systems. "engine" is a placeholder name.

It is an independent project with its own code. It contains nothing of the original game and needs an installed copy of
it, from which it reads the art, sounds, maps and data. It is not affiliated with the game's owners.

Status: early. It reads the game's archives, textures and models, and shows the models in a viewer.

## Building

Needs a C++23 compiler, CMake 3.25+, Ninja and a GPU with Vulkan 1.4.

```sh
git submodule update --init --recursive
cmake --preset release
cmake --build --preset release
./build/release/src/app/engine --game <directory with the game's Data directory>
```

`--help` lists the options.
