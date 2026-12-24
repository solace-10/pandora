# Forge

Forge is the asset pipeline tool for Pandora. It compiles source assets into
their shipping form, hashes them into a manifest, and uploads them to
Cloudflare R2 for web builds.

## Commands

| Command | Purpose |
|---|---|
| `forge assets` | Compile `game/assets` and `pandora/assets` into `game/bin/data/core` |
| `forge manifest` | Hash `game/bin/data/core` into `game/bin/manifest.json` |
| `forge upload` | Upload the manifest's files to Cloudflare R2 |
| `forge serve` | Serve `game/bin` over HTTP for local development |

CMake runs `forge assets` on every build, and additionally runs `manifest` and
`upload` for web builds. Assets are cached, so a build with nothing to do costs
close to nothing.

## Asset descriptors

Every `*.asset.json` file under `game/assets` or `pandora/assets` describes one
asset. `source` is relative to the assets directory the descriptor is in, and
`destination` is relative to
`game/bin/data/core` — which is what the game sees through the VFS, so a
destination of `fonts/UbuntuMono-R.ttf` is loaded as `/fonts/UbuntuMono-R.ttf`.

```json
{
    "source": "fonts/Ubuntu/UbuntuMono-R.ttf",
    "destination": "fonts/UbuntuMono-R.ttf"
}
```

| Field | Required | Meaning |
|---|---|---|
| `source` | yes | Input file, relative to the descriptor's assets directory |
| `destination` | no | Output file, relative to `game/bin/data/core`. Defaults to the source path with the tool's output extension |
| `tool` | no | Overrides the tool chosen from the source's extension |

Unrecognised fields are an error rather than being ignored, so a typo fails the
build instead of silently shipping a wrongly compiled asset.

### Engine assets

`pandora/assets` holds Pandora's own assets, such as the shaders the engine
loads itself, so that every project using the engine gets them from the one
copy. They are written to a `pandora` directory inside the top level directory
of `data/core` they belong in: `shaders/pandora/globals.wgsl` is loaded as
`/shaders/pandora/globals.wgsl`.

Those `<directory>/pandora/` paths are reserved for the engine, so a project
cannot override an engine asset or add its own beside them:

- An engine descriptor must give a `destination` under `<directory>/pandora/`.
- A game descriptor may not.
- Any file in a reserved path that no engine descriptor produces fails the run,
  which catches files put there by hand.

The compiled engine assets are not meant to be committed, so a project should
gitignore `game/bin/data/core/*/pandora/`.

### Tools

The tool is picked from the source's extension. Anything without a dedicated
tool is copied verbatim.

#### `copy`

Copies the source unchanged. Takes no options.

#### `texture`

Handles `.png`, `.jpg` and `.jpeg`, and always produces a `.ktx2`. It encodes
with the `ktx` tool from KTX-Software, vendored in `bin/ktx`, so nothing needs
installing and every machine encodes identically. See
[bin/ktx/README.md](bin/ktx/README.md) for the version, the platforms covered,
and how to update it.

```json
{
    "source": "textures/earth.png",
    "destination": "textures/earth.ktx2",
    "usage": "color"
}
```

| Option | Default | Meaning |
|---|---|---|
| `width`, `height` | source size | Resamples the image. Giving only one preserves the aspect ratio |
| `usage` | `color` | How many channels the texture keeps and what format it ends up in. See below |
| `encoding` | `uastc` | Deviates from the default block compression. Only for `color` and `linear` |

Most descriptors need nothing but `source`, `destination` and `usage`. There is
no supercompression option: zstd is applied to everything that can take it, at a
level fixed in `tool_texture.go`. It was never a per-asset decision - the level
costs encode time and almost nothing else, since zstd decompresses at gigabytes
per second whatever it was compressed at, and the encode is paid once by the
cache. The one texture that gets no zstd is a `basis-lz` one, where `ktx` refuses
it because BasisLZ already carries its own entropy coding.

#### `blend`

Handles `.blend` and produces the `.glb` that `ResourceModel` loads. It takes no
options:

```json
{
    "source": "models/raiders/interceptor.blend"
}
```

It exports what Blender's own File > Export > glTF would with "Apply Modifiers"
and "Custom Properties" ticked: every object, hidden ones included, with
textures embedded. Cameras, lights and animations are left out, as the engine
doesn't use them. The settings are in `src/assets/export_blend.py`.

Blender isn't vendored. Forge uses the first of these it finds, which must be
Blender 5.2 or newer (tested with 5.2.6 and 5.3.1):

1. the executable `FORGE_BLENDER` is set to, as a full path
2. `blender` on the `PATH`
3. the newest one in `C:\Program Files\Blender Foundation\` or `/Applications/`

It runs with factory settings and without the user's preferences, add-ons and
startup scripts. Scripts inside the `.blend` don't run, so neither do drivers
which need Python.

The export fails if an object uses a texture or linked `.blend` that doesn't
exist. Blender itself would leave it out without an error.

**Commit the `.glb`**, unlike other compiled assets, along with any change to its
`.blend`. That is what lets machines without Blender build. Forge stamps each
one with a hash of the `.blend` and the files it uses (`asset.extras.forge` in
its JSON), so without a usable Blender:

- a `.glb` that matches its sources is used as it is
- one that is missing, out of date, or not compiled by Forge fails the build

The stamp doesn't cover the Blender version or export settings. On a machine
with Blender, changing either recompiles every model, and the results should be
committed too. Projects without a `.blend` descriptor never look for Blender.

### Usage

`usage` is the field that decides everything about the output format, so an
impossible combination cannot be written down - there is no sRGB single channel
format on any GPU, for instance.

| `usage` | Channels | Ships as | Use for |
|---|---|---|---|
| `color` | 4, sRGB | Basis payload, transcoded on load | Albedo, emissive, anything the eye reads as color |
| `linear` | 4, linear | Basis payload, transcoded on load | Four channels of data rather than color |
| `mask` | 1, linear | `BC4_UNORM` directly | Coverage, gloss, AO, height - anything greyscale |
| `normal` | 2, linear | `BC5_UNORM` directly | Tangent space normal maps |

`mask` and `normal` do not take an `encoding`, because Basis is the wrong
transport for them and they always produce the format above. UASTC is
structurally a four channel format that spends eight bits per texel whatever it
is given, so it cannot represent a mask any more cheaply than a color map -
declaring a single channel source changes the file's channel marker and not one
byte of its payload. Storing the block format directly is both smaller on disk
and half the memory on the GPU. Forge gets there by encoding to UASTC and then
transcoding, since `ktx create` cannot write a BC format but `ktx transcode` can.

`normal` discards Z, which a tangent space normal map does not need: the engine
reconstructs it as `sqrt(1 - x*x - y*y)`, which also guarantees a unit normal.
BC5 is the only sensible target - it gives X and Y a dedicated channel each,
where BC7 would share endpoints across RGB and put Y in alpha.

### Encoding, for the four channel usages

The engine transcodes a Basis Universal payload at load time to whatever block
format the device supports, so one encoded file serves every platform. `uastc` is
the default and is what a texture should ship as unless there is a reason
otherwise. There are two such reasons:

| `encoding` | Ships as | Choose it when |
|---|---|---|
| `uastc` *(default)* | UASTC + zstd, transcoded to BC7/ASTC/ETC2 | Anything the eye rests on |
| `basis-lz` | ETC1S, transcoded to the same | The download matters more than the texture does |
| `none` | Plain RGBA8 + zstd | Block compression artifacts would show |

`basis-lz` is dramatically smaller and visibly worse - measured on this project's
8K color map, 1.94 MiB against UASTC's 15.4 MiB, and 33.8 dB against 48.5 dB.
That is a poor trade for a hero texture and a good one for background detail, a
decal, or anything only ever seen small.

`none` is the odd one: it costs **four times the memory on the GPU**, because
RGBA8 is four bytes per texel where every block format is one or less. It earns
that only where block artifacts are unacceptable and the texture is small enough
not to care - UI sprites, gradient ramps, lookup tables, font atlases. Note that
it has to be asked for by name; leaving `encoding` out gives `uastc`.

Note that block compression needs dimensions that are a multiple of 4. The engine
falls back to uncompressed for a texture that is not, having logged a warning, so
set `width` and `height` accordingly. A `normal` texture is refused outright
instead, as the uncompressed fallback would move Y into alpha.

Also note that `ktx` refuses to resample any source larger than 16384 px, so an
image above that has to be reduced before it reaches `game/assets`.

## Caching

Compiled artifacts are cached in `.forge-cache` at the project root, keyed by a
hash of the source's contents, the descriptor's options, the destination, and
the encoder's version. Changing any of them recompiles the asset; changing them
back restores the previous artifact without recompiling. Because the encoder's
version is part of the key, updating the vendored `ktx` re-encodes every
texture rather than leaving a mix of old and new artifacts behind.

A `.blend` can use other files, such as a texture several models share. Blender
reports them when it exports, Forge records them in `.forge-cache/dependencies`,
and from then on their contents are part of the key too. Blender's version is
kept in `.forge-cache/blender.json` until its executable changes, so a build with
nothing to do doesn't start Blender.

The cache sits outside `build/` on purpose, so wiping the build directory does
not force every texture to be encoded again.

`.forge-cache/index.json` records which files in `data/core` Forge produced.
That record is what lets compiled and hand-placed assets share one directory:
when a descriptor is deleted, Forge removes the file it wrote, and never
touches anything it did not write. A generated file that was edited by hand is
left in place and reported rather than deleted.

## Flags

`forge assets` takes `--force` to ignore the cache, `--clean` to remove
compiled assets and the cache, `--jobs` to set concurrency, and `--verbose` to
also list assets that were already up to date. `--clean` also removes compiled
`.glb` files, which are committed: restore them with git.

## Adding a tool

Add a file to `src/assets/` with a type implementing `Tool` and an `init()`
that calls `Register` with the extensions it handles. Nothing else needs to
change.

`Fingerprint` must capture everything that affects the output, including the
version of any external encoder invoked, otherwise upgrading that encoder will
leave stale artifacts in the cache.

If the output also depends on files other than the source, `Compile` must list
them in `job.Dependencies`. A tool whose program may not be installed can
implement `ExistingChecker` to accept output that was committed.

## Building

Run the tests with `go test ./...` from `src/`. They don't need Blender.

Forge is committed prebuilt in `bin/`, one binary per host platform, named
`forge-<GOOS>-<GOARCH>` to match the `ktx` directories beside it:

| Binary | Platform | Built with |
|---|---|---|
| `forge-linux-amd64` | Linux x86-64 | `GOOS=linux GOARCH=amd64 go build -o ../bin/forge-linux-amd64 .` |
| `forge-windows-amd64.exe` | Windows x86-64 | `GOOS=windows GOARCH=amd64 go build -o ../bin/forge-windows-amd64.exe .` |
| `forge-darwin-arm64` | macOS Apple Silicon | `GOOS=darwin GOARCH=arm64 go build -o ../bin/forge-darwin-arm64 .` |

Run the commands from `src/`. Go cross-compiles, so all three can be built on
any one machine. Rebuild every binary when the source changes, or the
platforms will drift apart. CMake picks the binary in `pandora/CMakeLists.txt`
and `game/CMakeLists.txt`, keyed on the host rather than the target, since
Forge runs on the host even for web builds.
