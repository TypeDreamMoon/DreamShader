# DreamShader ChangeLog

## Unreleased

### Added

- **Consecutive `.dss` uniforms can share one `@group`** (#106). A new `@group` switches groups.
  A blank line or a different kind of declaration ends the run. In existing files, add a blank line
  before any untagged uniform that should stay outside the preceding group.

### Fixed

- **Cooking reuses current generated packages** (#111). Repeated cooks no longer rewrite unchanged
  materials and functions in source control. Missing or stale outputs are still generated on disk, and
  a hand-edited persisted asset is still refused before the current-source skip.
- Assets keep their source folders when Unreal reports the source root as an engine-relative path.
  A relative `@name` that already starts with that folder includes it only once. Compiling a second
  live source into an occupied destination now reports a conflict and preserves the original asset.
- **Large projects open faster.** The editor now checks material sources once at startup. Sorting and
  compilation share one file index per batch, and the bridge publishes the combined diagnostics when
  the batch finishes. Saves and explicit compile requests still check for new and changed source files.
- Source links on existing assets follow a plugin when its source folder moves to
  `DreamSource/Shader` or its installation moves from the project to the engine. Nested folders
  cannot redirect a missing source to another plugin.
- **A CRLF and an LF checkout of the same sources no longer rebuild each other's assets.** The build key hashed
  the source and header text with its line endings as read, so a project checked out with CRLF (Git
  `core.autocrlf` on Windows) and one checked out with LF disagreed about every asset: whichever had not built it
  called it stale, and the editor regenerated and resaved it at startup with nothing changed. Line endings are
  now made LF before hashing. A key computed from LF text is unchanged, so nothing built from an LF checkout is
  rebuilt; an asset stamped from a CRLF checkout by an earlier version is still current, because the old key is
  accepted beside the new one until the asset is next rebuilt.
- **Building a material function that breaks a material no longer logs "Failed to find material attribute,
  PropertyType: 34".** Every custom output attribute the engine registers reflects as `MP_CustomOutput`, and
  matching the Break pins asked the attribute table for that property's id, once per custom output on every such
  function. Break has no pin for a custom output, so it is no longer looked up.

## 2.3.0 - 2026-12-03

### Added

- **A one-page cheat sheet and the diagnostics as JSON.** `Docs/cheatsheet.md` puts the 2.0 language on one page —
  the file kinds, a material, a UI material, parameters, `#pragma material`, expressions, functions, instances, a
  `.dsp` — and ends with the codes that cost authors the most time. Its complete sources are compiled by the test
  suite. `Docs/diagnostics/codes.json` holds every `DSHnnnn` with its severity, stage, message, meaning, fix and
  documentation link. Both are generated (`.skill/gen-knowledge.ps1`), checked by CI, and listed first and last
  in `Resources/DreamMCP.json`'s reference documents.

- **`dsc.ps1 info` prints what a bug report needs.** The plugin version and commit, the engine version and whether
  it is an installed or a source build, the OS, the UI language and the PowerShell version, one `key : value` line
  each. It starts no engine, prints no path, and writes `unknown` for what it cannot find, so it also runs from a
  zip download without git. Paste its output into the issue form.
- **An AI agent can drive DreamShader through a DreamMCP server.** The plugin ships a capability manifest,
  `Resources/DreamMCP.json`, and serves its actions over HTTP on `127.0.0.1` only, behind a token: `check`,
  `compile` (optionally with the shaders), `diagnostics`, `lookup` of the `UE.*` / `Substrate.*` node catalog,
  `preview` to a PNG, `info` and `decompile`. Every answer has one shape — an outcome, a reason code, diagnostics
  with their codes, lines and documentation links, the assets written — so a server never reads a log line, and
  long actions run as jobs a client polls or cancels while the editor keeps answering. A preview is measured for
  an agent that cannot see it — how much of the mesh shows or is see-through, the mean colour, the brightness, the
  near-white and near-black shares — and its summary leads with the finding that matters, such as "invisible" or
  "mostly white"; it renders at a given `time`, as a strip of `frames` to show an animation, and with
  `tone: "linear"` to read a material's output values past the tone mapper. An exact `lookup` also answers with
  the entry as plain lines in the result's `text`, so the summary stays one line. The user's editor serves it
  while it is open; without one, the server starts a host that serves it: the editor with `-DreamMCPHost
  -RenderOffscreen` (no window, no bridge, no settings written) when it needs pictures, the new
  `-run=DreamShaderHost` commandlet when it does not. *Project Settings > DreamShader > Enable DreamMCP Endpoint*
  and `-NoDreamMCP` turn it off; `-NoDreamShaderEditorBridge` keeps it off too. See
  [DreamMCP endpoint](Docs/tools/dreammcp.md).
- **The language references stand alone.** `.skill/reference/dss.md`, `dsp.md` and `legacy.md`, the pages the
  skills and a DreamMCP server hand an agent, linked into `Docs/`, which an agent reading a copy of the page cannot
  open. What an author needs is now on the page, and its links go to the online manual. `dss.md` gained the enum
  spellings `#pragma material` accepts and the warning that `sin`, `cos` and `tan` take cycles, not radians.

### Changed

- **Sources move to `DreamSource/Shader/`, and the source directory is a setting of its own.** Every Dream plugin
  now keeps its sources side by side under one project folder, `DreamSource/`. The project's DreamShader sources
  default to `DreamSource/Shader/` — with their `Packages/`, `.dreampass/`, `dreamshader.lock.json` and
  `DreamShader.code-workspace` — set in *Project Settings ▸ Dream Source ▸ Shader* (`Config/DefaultDreamSource.ini`,
  `[/Script/DreamShader.DreamShaderSourceSettings] SourceDirectory`); a change takes effect after an editor
  restart. A plugin ships its sources in `<Plugin>/DreamSource/Shader/`. The old setting is shown as *Source
  Directory (Deprecated)* and is still read while the new one is left at its default, unless it holds the old
  default `DShader`. Nothing breaks: a project or plugin with only a `DShader/` folder keeps using it, with a
  deprecation warning in the log; when both exist, `DShader/` is ignored with a warning to merge it. The editor
  that owns the bridge offers to move `DShader/` — **Migrate** moves the folder, rebases the workspace file's
  folder paths that lead outside it (one inside it keeps its path) and deletes the old bridge state, then asks for
  a restart; until then new sources and the workspace file go to the new folder, so nothing recreates `DShader/`.
  **Don't show again** silences it on this machine. Moving the sources rebuilds every asset generated from a source
  inside the project directory once, because its metadata spells the path relative to the project directory;
  commit the rebuilt assets with the move. The generated shader directory defaults to
  `Intermediate/DreamSource/Shader/GeneratedShaders`, and the old default reads as the new one. See
  [DreamSource layout](Docs/settings/project.md#dreamsource-layout).
- **What the editor tells editor extensions is one SQLite file, `Intermediate/DreamSource/shader.db`.** It replaces
  `Saved/DreamShader/Bridge/bridge.db`, the JSON manifests beside it (`material-expressions`, `settings`,
  `pass-keys`, `substrate-builtins`, `preprocessor-defines`, the builtin catalog, `preview`), `diagnostics.json` with
  its `diagnostics/` shards, and the symbol indices under `Saved/DreamShader/Index/`: the manifests are rows of a
  `documents` table, the diagnostics one row per file, the symbol index one row per source in `source_index`, and a
  `meta` table carries a revision per part so a reader reloads only what changed. The file is never deleted — a
  language server may hold it open; a new bridge owner empties the previous session's diagnostics and preview
  result, and closing the editor leaves the last diagnostics in place, as `diagnostics.json` did. Request files,
  `status.json` and `owner.lock` move to `Intermediate/DreamSource/Shader/Bridge/`, preview images to
  `Intermediate/DreamSource/Shader/Preview/`. `dsc index` and `dsc export-catalog` write the database too, and
  files only with `-Out`. An editor extension from before this reads the old folder and sees nothing new; update it
  with the plugin. See [Bridge](Docs/tools/bridge.md#shaderdb).
- **An HLSL pass at `BeginView` can read `View`.** The renderer makes a view's uniform buffer only after
  `BeginView`, so a `compute` pass or a `fullscreen` pass with HLSL could not use `View` there: a use was a compile
  error at its line, or `DSH8318` when it came through the file's `hlsl` block, and a pass that needed the camera had
  it fed in as a `param` from a Blueprint. The runtime now binds a view uniform buffer of its own at `BeginView`, made
  from the camera: the transforms, the camera's position and directions, the view rect, the times and the frame
  counters. What only the renderer fills later is not in it — sky, atmosphere, lights, exposure: `View.PreExposure`
  is 1, and `View.Prev*` equal this frame's transforms. `DSH8318` is retired, a binding may be named `View` at
  `BeginView` as anywhere else, and a pipeline with a `BeginView` HLSL pass rewrites its slot's registry section the
  next time it compiles.

### Fixed

- **A generated asset no longer holds the path of the machine that built it.** A ThinCustom material's instance
  kept the absolute path of its source in its own `SourceFilePath`, so every saved `.dss` material carried a drive
  and a user directory into whatever repository committed it; a source outside the project put its absolute path
  into `DreamShader.SourceFile`, `DreamShader.SourceSpans` and the Custom node code as well. Every one of them now
  spells the source the way `DreamShader.SourceFile` already did for a source in the project: relative to the
  project directory, and for a source outside it relative to the DreamShader root that holds it
  (`Plugin.<Name>:…`, `Game:…`) or by its file name alone. An instance that still holds an absolute path is not
  current, so its next compile rebuilds it once and the path leaves the asset; until then it is still read to find
  the source. Nothing else rebuilds: the stamp of a source inside the project is spelled as before, and the
  generator version did not move. See [Caching](Docs/generation/caching.md#where-the-metadata-lives).

- **Rebuilding a material function no longer makes what calls it read as hand-edited.** A material function that
  called another one, through a `VirtualFunction` for one, read as `Diverged` once the function it called had been
  rebuilt, and its next compile was refused (`DSH8207`, carrying `DSH8115`); a material or function that called one
  did so as soon as that function gained an input, wherever it went, or an output ahead of the ones in use. The digest
  named a call's inputs as the Material Editor shows them, `Name (Type)`, and the type is there only while the call
  node still points at the called function's input nodes, which a rebuild replaces; it also listed every input of the
  call, connected or not, and counted inputs and outputs by position. It now records what
  the caller owns: the function it calls, its connected inputs by pin name, and the output each reader takes by
  name. Wiring a call differently by hand still reads as `Diverged`. The digest format moves to `DSD6`, so every
  generated asset reads as `Unstamped` once and is restamped by its next rebuild. See
  [Divergence](Docs/generation/divergence.md#what-counts-as-a-hand-edit).

- **A generated function keeps reading the right output of a function it calls when that function gains one.** When
  a called function got an output ahead of the one in use, refreshing the call — which a material does when it
  recompiles — left what read the call at the same position, so it read the new output instead. Unreal moves those
  readers only for a node that knows the function it is in, and the generator did not tell a function's nodes, as
  the Material Editor does. A function generated before this keeps its old nodes until it is rebuilt.

- **A StaticSwitch between static bools decompiles and rebuilds as a static switch.** A graph has no static `||`, so
  `UseA || UseB` is a StaticSwitch on `UseA` between a StaticBool `true` and a StaticSwitch on `UseB`, and a third
  StaticSwitch can switch on the result — Ultra Dynamic Sky's `Surface_Weather_Effects` does exactly this. A switch
  between two bools was typed as a number, so the outer switch's condition was not static: the decompile was
  `DSH4319` and a rebuild made an If. The builder and the decompiler now ask one question for what is a static bool
  — a `/// @static` uniform, a StaticBool pin, logic over those, a StaticSwitch between two of them and a reflected
  node whose output is a StaticBool — and a switch between two bools is a bool.

- **A static condition chooses between two whole materials.** Assigning a different whole `MaterialAttributes` set
  in the two arms of an `if` was `DSH4375` whatever the condition. Under a static condition the two sets are now one
  StaticSwitch between them, which the engine's StaticSwitch hands on; a run-time choice between two materials is
  still `DSH4375`. See [`if` / `else`](Docs/graph/if.md).

- **`&&`, `||` and `!` over static bools compile.** Over numbers they are a Multiply, a Max and `1 - x`; over static
  bools the engine refuses all three (`Failed to cast float input to static bool type`) and a StaticSwitch reading
  one cannot switch. They are now StaticSwitch nodes between StaticBools, and the decompiler reads them back as the
  operators.

- **A pass that reads a member `View` does not have is told so.** `View.WorldCameraOrigin` in a pass's HLSL failed
  the pre-check with `undeclared identifier 'View'` and the note that a binding name may clash, which read as the
  view being missing. The view is there; the member is not: the engine turns `View.Member` into the buffer's own
  name for that member, so an unknown one reaches the shader compiler as `View` itself, and with large world
  coordinates the camera's world position is on `PrimaryView` (`DFHackToFloat(PrimaryView.WorldCameraOrigin)`).
  DSH8322 now names the member, lists the buffer's members with a similar name, and for `View` says where the
  world-space values are. The same holds for any uniform buffer a pass reads. Two more things that made the report
  hard to read are gone: an FXC error that names a column range (`(12,30-33)`) is said at its line instead of at the
  pass, and a compile that failed no longer lists its warnings as errors beside the real one.

- **Two Dream plugins in one DreamMCP host no longer cap each other's jobs.** A host caps its frame rate at 15
  while idle and lifts the cap while a job runs; each plugin decided from its own endpoint alone, so when one went
  idle it capped the other's running job, which then stepped 15 times a second. Every Dream plugin's endpoint now
  counts itself in the shared console variable `DreamMCP.BusyEndpoints` while it has a job, and a host caps the
  frame rate only while that count is 0.

- **`dsc.ps1` finds an engine the Epic Games Launcher installed.** A project whose `EngineAssociation` is a version
  (`"5.8"`) failed at once with `EngineAssociation '5.8' is not registered` unless `-Engine` was passed: the driver
  looked only in the registry, and the launcher writes its `Unreal Engine\<version>` key on some installs only. The
  driver now also reads the launcher's own list, `%ProgramData%\Epic\UnrealEngineLauncher\LauncherInstalled.dat`, for
  the entry named `UE_<version>`. `dsc.ps1 info` resolves the engine the same way, and so do the test host, the test
  runner and the Custom Pass demo script under `Tools/`.

- **Previews came out pale.** The preview renders into a render target that was an sRGB texture, so the
  hardware encoded the tone mapper's already gamma-encoded output a second time: an Unlit emissive of 0.5 showed as
  218 of 255 instead of 178, and colours lost their saturation. The target is now a plain texture that keeps the
  display gamma of 2.2, so a preview stores the tone mapper's output as it is. This changes what the VSCode
  extension's preview shows, not how it talks to the editor.

- **An HLSL pass at `BeginView` crashed the editor on an engine that adds scene textures of its own.** The scene
  textures there are placeholders the runtime fills in itself, by name; a renderer fork whose
  `FSceneTextureUniformParameters` has more members left them null, and creating the uniform buffer asserted. Every
  texture member is now filled, the ones the runtime does not name with a placeholder of their declared type.

## 2.2.0 - 2026-10-15

### Added

- **A package can ship material functions.** Installed libraries were usable from DreamShader sources only; an
  artist working in the Material Editor got nothing from them. A package now builds the assets it asks for, in the
  project it is installed in, under its own **asset root** (`/Game/DreamShaderPackages/<scope>/<name>`,
  `/<Plugin>/DreamShaderPackages/...` for a plugin's package):
  - every `.dss`, `.dsf` and `.dsi` under the package's `Assets` folder is built like a source of the project — at
    startup, by `compile -All`, by the cook — into the asset root plus its folder under `Assets`;
  - a header marks the functions to generate, and the plugin writes the wrappers: `/// @generate MF_X` on a function
    or `#pragma generate(Functions = "MF_{Name}")` above several in 2.0, `Function(Generate = "MF_X")` /
    `GraphFunction(Generate = ...)` or `Namespace(Name = "BL", Generate = "MF_BL_{Name}")` in 1.x, with `Library` and
    `Description` alongside. The material function has an input per `in` parameter, an output per `out` one, and
    names the header as its source, so rebuilds, *Revert to Source* and the cook come back to it.

  A source calling a package function still inlines it. *Adopt Into Source* on a package's asset is refused
  (`DSH8133`): its files are the installer's. `list-generated -All` names what is left under a package asset root
  that no source builds any more (`DSH9111`), and deletes nothing. New diagnostics: `DSH6331`, `DSH6332`, `DSH7234`,
  `DSH8273`–`DSH8276`. See [Packages ▸ Package assets](Docs/tools/packages.md#package-assets).
- **NoGeneration: sources only a compile that names them builds.** `#pragma nogeneration` marks every asset of a
  file, `/// @nogeneration` one export, `NoGeneration = true` a 1.x block. The startup sweep, a save, a dependency's
  rebuild, *Recompile All*, *Compile all* / *Compile stale* in the Material Content Browser, `compile -All` and the
  cook leave such an asset as it is on disk (`DSH8277`; `DSH8278` while it has never been built); *Compile* on the
  selection, *Revert to Source*, a bridge request for the file and `compile -Source` build it. Whatever uses it —
  a same-file caller, a `.dsi`'s parent, a `.dsp`'s material — uses the asset on disk, and is `DSH8279` while there
  is none. New diagnostics: `DSH2260`, `DSH3219`, `DSH7235`. See [NoGeneration](Docs/generation/no-generation.md).
- **A source can disable warnings and errors by code.** `#pragma disable_warning(DSH7224, ...)` and
  `#pragma disable_error(...)` for the whole file — and, in the file being compiled, for everything the compile
  reports — and `// disable_warning DSH7224` for one line (the line itself after code, the next line when alone on
  its own). A disabled error does not fail the compile; when the compile cannot go on without it, it is reported
  after all. A 1.x file takes the same spellings: its top level now accepts `#pragma nogeneration`,
  `disable_warning` and `disable_error`. A word in a list that is not a code is `DSH7236`. See
  [Disabling diagnostics](Docs/language-v2/disable-diagnostics.md).

- **Calls in a `@custom` body are checked against the HLSL of the function they call.** HLSL has no default
  arguments and a `@custom` function no overloads, so a call with another number of arguments than the callee's HLSL
  takes is `DSH6265` (`DSH6262` as before when the callee takes a texture), and reading the value of a function whose
  HLSL returns nothing is `DSH6266` — at the call, instead of in the shader compiler. See
  [Generated HLSL](Docs/generation/generated-hlsl.md).

### Changed

- **Only a package's `Assets` sources and asset headers are built.** A `.dsf`, `.dss`, `.dsi` or `.dsp` anywhere else
  in a package was compiled by *Recompile DSM*, the file watcher and the dependency graph, and by none of startup
  generation, `compile -All` and the cook, so such a package had its assets in an editor session and not in a
  packaged build. Every path now builds the same files; move a package's buildable sources under `Assets`.

### Fixed

- **A generated asset whose names differ only in case from another name read as hand-edited.** Unreal
  compares names without case, and a package keeps one spelling per name, so a material function output
  generated as `result` loaded back as `Result` when the same package held a `Result`. The digest compared
  the spelling, and the next session's compile refused the asset (`DSH8115`) though nobody had touched it:
  six of the 67 dreamshader-blender material functions on every second compile. The digest compares names
  without case now; its format moved to `DSD5`, so every asset reads as `Unstamped` once and is restamped by
  its next rebuild. See [Divergence](Docs/generation/divergence.md#what-counts-as-a-hand-edit).
- **`check -Shaders` compiled no shader of a ThinCustom material.** It collected the `UMaterial`s a source
  built, and a ThinCustom product is the instance in front of its hidden base, so a `.dss` on the default
  backend was reported as `DSH9037` ("produced no material") and passed whatever its HLSL said. The base
  material is compiled now.
- **A `.dss` calls a 1.x `Namespace` member as `Ns::Fn(...)`.** A library header such as dreamshader-blender
  declares its functions in `Namespace(Name = "BL")` and its Graphs call them `BL::TexNoise3D(...)`, but in a
  `.dss` that included it the same call was `DSH2154` at the second `:` ("Expected ';' after an expression
  statement, found ':'"); only the flattened `BL_TexNoise3D(...)` reached the function. The `.dss` parser now
  reads `Ns::Fn` as the 1.x front end does, the printer and `dsc fmt` keep the qualified spelling, and an
  unknown member is `DSH4208` naming `Ns::Fn` as written. See [Namespace](Docs/language/namespace.md#calling-a-namespaced-function).
- **A `.dsi` picked up a `TranslucencySectionPriority` it never set.** Unreal 5.8.3 added the key to a material
  instance's base property overrides without initializing it, and the instance build started from a copy made on
  the stack, so whatever was there could become an override — `TranslucencySectionPriority = 16999` in the asset and
  in what *Adopt Into Source* wrote back. The build now starts from the class default.
- **A 1.x body that passed a function's first `out` as well did not compile.** 1.x wrote the HLSL of a function
  that returns nothing as returning its first `out` (rule L9), and a call that passed it too — `Voronoi(co, d, c);` —
  as `d = Voronoi(co, c);`. The legacy front end kept the first half only, so such a call reached the shader compiler
  with one argument too many, or was `DSH6262` when the callee took a texture. It is reshaped again.
- **`dsc migrate` wrote a 1.x function that returns nothing as `void`, and its callers did not compile.**
  `Function F(in float3 p, out float result)` became `/// @custom void F(float3 p, out float result)` with the body
  copied, but the bodies calling it were still 1.x — `fac = F(co * scale);` — and a `.dss` function is emitted as
  declared, so every such call failed in the shader compiler. The function is now declared returning its first `out`
  (`float F(float3 p)`, the body zeroing it first and returning it last, as 1.x did), and every call that passed it,
  in a body or a graph, assigns it: `r = F(a, o);`. A function of a `Namespace` block, a library's entry point whose
  `out`s are its node's pins and its material function's outputs, keeps them; a body of its file that read its value
  calls an adapter added beside it. A call of such a function in a header that is still 1.x is `DSH9094`: migrate
  the header first. Migrating the 1.x dreamshader-blender library now writes, header for header, the 2.0 text it was
  ported to by hand. See [Migrate ▸ Functions that return nothing](Docs/tools/migrate.md#functions-that-return-nothing-l9).
- **`dsc migrate` did not read the bodies of the text it wrote.** Its proof parses, binds and lowers the text and
  compares the graphs, and a header lowers to nothing, so a call in a header's `@custom` body that matched no HLSL
  went through. Every call in the migrated bodies is now matched against the HLSL its callee becomes (`DSH9097`
  otherwise), and the graph comparison no longer counts where a Custom node's source markers stand or the name the IR
  gives the node's first output, neither of which reaches the asset.

## 2.1.2 - 2026-10-11

### Changed

- **Every generated asset is rebuilt once.** The build key's format tag is `DSK7` (`DSK4` in 2.1.1): the
  corrected lowering below changes what some sources generate, so nothing an earlier version wrote counts as
  current. No source needs touching. See [Caching](Docs/generation/caching.md).
- **`round` rounds a halfway value to even, whatever its argument.** `round(0.5)` is 0 and `round(2.5)` is 2, as
  in HLSL. The native Round node agrees for a varying input, but its preshader rounds a uniform one up, as
  constant folding did (`floor(x + 0.5)`), so the same value rounded differently depending on where it came from.
  The builtin now lowers to a generated Custom node, which decompiles back to `round`; a uniform argument is
  rounded per pixel instead of once per draw.
  `UE.Round(Input = x)` keeps the native node. See [round](Docs/builtins/math.md#round).
- **Constant `sin` and `cos` take cycles, as the graph nodes do.** The Sine and Cosine nodes keep their default
  `Period = 1`, but constant folding took radians, so `sin(0.25)` and `sin(T)` with `T = 0.25` disagreed. Both are
  1 now; an `@custom` body is HLSL and takes radians. ([#43](https://github.com/TypeDreamMoon/DreamShader/issues/43))
- **A graph cast keeps its value in constants too.** `(int)0.5` and `(bool)0.5` are 0.5, as they already were in
  the graph and through a variable; folding no longer truncates them, which could flip a constant condition. Use
  `trunc(...)` or `x != 0`. ([#42](https://github.com/TypeDreamMoon/DreamShader/issues/42))
- **Only the chosen arm of `c ? a : b` writes.** With a dynamic condition, both arms' assignments, `++` and
  `out` / `inout` writes reached the code after it, the false arm's last. Each arm now starts from the state after
  the condition and only the selected one takes effect, as with a constant condition or an `if`.
  ([#65](https://github.com/TypeDreamMoon/DreamShader/issues/65))
- **A default argument is evaluated in the callee.** `float F(float x, float y = x)` called as `F(7)` gives
  `y = 7`; it used to read the caller's parameter slot. Defaults that read each other resolve as they are needed,
  a cycle is `DSH6224`, and so is a default that would initialize an `@custom` function's output. A call to an exported or `extern` material function
  leaves an omitted pin open for the asset's own default. ([#56](https://github.com/TypeDreamMoon/DreamShader/issues/56))
- **A Custom Pass buffer has one mip.** `Mips` above 1 was accepted, but only mip 0 was ever written and the rest
  were undefined; it is `DSH7308` now. Set existing pipelines' `Mips` to 1.
  ([#45](https://github.com/TypeDreamMoon/DreamShader/issues/45))
- **`dsc -CleanNew` deletes only what the commandlet saved.** It took every `.uasset` that appeared in Content
  during the run for its own, an editor's import as well. The commandlet now records each package it saves and
  its MD5, and the driver deletes a new file only when that record names it and its content is unchanged. The
  record is deleted once read. Without a valid one, or with a Content folder that cannot be listed, nothing is
  deleted and a run that otherwise succeeded exits 1. Rebuild the plugin when updating the driver: older
  commandlets write no record. See [the driver](.skill/README.md).
  ([#39](https://github.com/TypeDreamMoon/DreamShader/issues/39))

### Fixed

- **A plugin that ships its own `DShader` folder no longer fails a host project's cook.** DreamShader
  discovers sources under every enabled plugin that has a `DShader` folder, but gate 3 only lets it
  generate into a plugin under `<Project>/Plugins` — so an engine or marketplace plugin whose sources
  name their own mount (`Root="Plugin.<Name>"`, what such a plugin writes in its own project) made every
  project that installed it abort at cook with `DSH8090`, over a file the project cannot generate *or*
  edit. Such a source is compiled as before, and a failure under it is now logged as
  `[Cook] Not this project's to build (plugin '<Name>')` and does not abort the cook: those assets ship
  with that plugin, and the cook packages them. Sources this project owns — its own `DShader` folder and
  the plugins under `<Project>/Plugins` — still abort a cook they cannot generate. The plugin-scope
  question also lives in one place now (`UE::DreamShader::IsProjectContentPlugin`), asked both by the
  root list and by gate 3. See [Cook behaviour](Docs/generation/ephemeral.md#cook-behaviour).
- **A cook on a clean workspace no longer depends on file order.** The cook compiled every source once,
  in path order, and aborted on any failure — so a material whose `VirtualFunction` names a function
  another source generates failed with `DSH8219` when its path sorted first, although the function was
  built moments later. The cook and `compile -All` now share one batch: `.dsf` first, then passes in
  which a failure is retried while the pass before it built something else. Chains of functions and
  `.dss` exported functions work the same way. What still fails once a pass builds nothing new — a real
  error, a missing dependency, a cycle — is reported after the successes and aborts the cook as before.
  See [`-All` discovery and ordering](Docs/tools/commandlet.md#-all-discovery-and-ordering).
  ([#72](https://github.com/TypeDreamMoon/DreamShader/issues/72))
- **The release zip ships `Content/`, and with it the `zh-Hans` translation.** The descriptor's
  `LocalizationTargets` entry loads `Content/Localization/DreamShader/`, but the release workflow never
  staged `Content/`, so every archive from 1.6.0 to 2.1.1 installed with English editor text only. The
  step now copies `Content/` whole and reads the zip back, failing the release when a declared target's
  `.locmeta` or a culture's `.locres` is missing. Older installs can copy `Content/Localization/` in from
  the matching tag. See [Release](Docs/contributing/release.md#archive-contents).
  ([#73](https://github.com/TypeDreamMoon/DreamShader/issues/73))
- **`build-plugin.ps1` deletes only output directories of its own.** Each engine's output is
  `<Package>\<EngineLabel>`, deleted before and after the build, and the only check was that `-Package`
  was outside the plugin tree: `-Engine C:\UE\UE_5.8 -Package C:\UE` named the engine root itself, and
  an existing directory was deleted whatever was in it. Every output directory is now checked before any
  engine builds — no drive root, no overlap with an engine root or the plugin tree, and either absent,
  empty, or marked by an earlier run — and both deletes go through that check. See
  [The engine matrix](Docs/contributing/index.md#the-engine-matrix).
  The owner marker is deleted last, so a file still held open after a build (UBT keeps
  `HostProjectModuleRules.dll` loaded) no longer leaves a directory the next run refuses.
  ([#71](https://github.com/TypeDreamMoon/DreamShader/issues/71))
- **Four test files compile in a standalone build again (5.5, 5.6, 5.8).** `RunUAT BuildPlugin` failed where
  a project build passed. The project's precompiled header had supplied what three test files did not
  include: `UObject/Package.h` for two Custom Pass tests, `MaterialDomain.h` for the pass logic tests (5.5). And
  the `round` emission test asked for a material resource by shader platform, which needs 5.7
  (by feature level before it), and named `UMaterialExpressionRound`, whose class 5.5 does not export (it
  is looked up by path now). See [Engine versions](Docs/contributing/index.md#engine-versions).
- **Thirty findings of a review of 2.1.1** -- PR [#49](https://github.com/TypeDreamMoon/DreamShader/pull/49),
  each with a regression test, besides those under Changed:
  - *Language*: a chained swizzle or index write such as `v.zyx.x = 1` writes the component it names (#41); an
    outer return still reachable after a nested `if` whose branches all return is kept (#50); a Custom annotation
    is recognised exactly as the parser reads it, whatever its case, instead of dropping an HLSL branch (#61).
  - *Assets*: Ephemeral ThinCustom parents of paths that sanitise alike no longer overwrite each other (#40); a
    failed save is retried by the next ordinary compile instead of being skipped by its source hash (#51); saving
    an included `.dss` rebuilds what includes it (#47); compiling an instance refreshes its stale ancestors (#63);
    a parent change reaches a child's partly overridden vector (#64); batch renames are followed in event order,
    so reused, swapped and undone paths keep the right references (#57).
  - *Instances, decompile and Adopt*: `TextureCollection` references (#62), `double4` precision (#58), scalar values
    a `bool` or `int` declaration cannot hold (#66), and Cube, Volume and Array textures (#67) survive.
  - *Bridge*: a second editor on the project no longer deletes or overwrites the owning editor's responses,
    status, database and diagnostics (#48).
  - *Custom Pass*: a pooled material instance no longer carries a previous pass's parameters (#44); a Nanite
    stencil filter's `AND` is not an `OR` (#46); scene textures are read at their own resolution after an upscale
    (#52); an export still happens when the plan's last writer is skipped (#59); a `Depth32` buffer clears to its
    configured value (#68).
  - *Preview*: enlarging the window no longer crashes D3D12 (#55); readbacks are polled on the render thread (#60);
    switching requests does not label an old frame with the new material (#54); a raw single-frame request sends
    its frame (#53); a late acknowledgement cannot release a newer frame (#69).
- **A pooled Custom Pass material instance is reset only when its next use needs it.** The fix for #44 cleared,
  reinitialised and, in the editor, announced every instance on every acquisition -- every pass, every frame. A pass
  now names the parameters it sets, and the instance is cleared only when its previous use set one this use does
  not.

- **A generated material instance is not a hand edit after it is reloaded.** Regeneration writes each parameter
  override with an empty `ExpressionGUID`, and UE fills it in from the parent's expression when the package next
  loads -- for every override, texture, scalar and vector alike. The output digest exported the override rows
  whole, so a `.dsi` instance's digest changed on its first reload: it read as `Diverged`, the next compile refused
  it (`DSH8207` / `DSH8115`) and the cook stopped on it. The digest leaves the GUID out now, and every other field of
  an override still counts, so a changed value or texture is still a hand edit. The text is what earlier versions
  hashed whenever the GUID was empty, so the format stays `DSD4`: no generated asset reads as `Unstamped`, and an
  instance a reload already marked `Diverged` reads `Generated` again. See [Divergence](Docs/generation/divergence.md).
  Thanks to [@Yu2erer](https://github.com/Yu2erer) — PR [#38](https://github.com/TypeDreamMoon/DreamShader/pull/38).

## 2.1.1 - 2026-10-04

### Changed

- **The agent skills write 2.0 sources, and there is a sixth.** `dream-shader-create` writes a `.dss`, a `.dsi`
  or a `.dsp` (a `.dsm` only to match a 1.x project), checks it with `check` and builds it with `compile`;
  `dream-shader-migrate` drives `dsc migrate`; `dream-shader-optimize` cleans 2.0 text and proves the graph
  unchanged with two `dump-graph` captures. The one-page grammar became three references -- `dss.md`, `dsp.md`
  and `legacy.md` -- and every claim the skills made about the 1.x generator, which 2.0 replaced, is gone or
  corrected: a stage reports all of its errors, a function named like a builtin is DSH6206, the compiler checks
  component counts, a `.dsh` is checked by tokens, diagnostics carry their severity. See
  [Agent skills](.skill/README.md).
- **The README diagrams are drawings of the product, not decoration.** The workflow, the 1.x / 2.0 spellings
  side by side, and the editor with its tools -- SVG, in English and Chinese, following the reader's light or
  dark theme, written by `Tools/Images/readme_images.py`.
- **The 1.x pages describe the compiler that builds 1.x sources.** Since 2.0.0 a `.dsm`, `.dsf` or `.dsh` is read
  by the legacy front end and built by the 2.0 compiler, yet the language, graph, builtin, parameter, settings,
  generation and tool pages still quoted the deleted 1.x generator -- some 1,500 messages that exist nowhere in
  Source -- and described what it did: `import` pasted in as text, one `Shader` per import closure, a substring scan
  deciding what a `.dsh` may hold, a named argument on a math builtin reported as an arity error, component counts
  left unchecked, an expression silently cut short at `%` or `&&`, positions as `near index` offsets. Each page now
  names the `DSHnnnn` code that reports the condition and says what happens today, with *(since 2.0.0)* where 1.x
  behaved otherwise. [Diagnostics](Docs/diagnostics/index.md) is no longer a catalogue of 1.x strings: it says where
  diagnostics appear and how to read one, and maps the common 1.x messages to their codes. *Getting started* and
  the examples show the `.dss` form beside the 1.x one, and *Editor integration* lists the menus as they are --
  *Export .dss*, *Export Legacy .dsm*, the *Dream* toolbar combo, the *Generated Asset* actions.

### Fixed

- **Recompiling one material leaves another's diagnostics for a shared header alone.** Every bridge compile first
  cleared the source and every header it imports, and clearing a header deleted what every material had filed
  against it: compiling `A.dsm` wiped `B.dsm`'s error in a `.dsh` both import until `B` compiled again. A record
  now belongs to the source whose run filed it and to that run -- the compile, one generated material's shader
  compile, the startup VirtualFunction scan -- and a run replaces only what it filed before, as
  [Diagnostics](Docs/diagnostics/index.md) said all along. The same rule keeps a successful compile's warnings
  (since 2.1.0) once its material's shaders finish compiling, which replaced every record of the source with the
  shader errors, and keeps those shader errors through a compile that does not rebuild the material. A
  `recompile` response carries that compile's records, each with its own file, an imported header's included;
  it carried only those filed against the compiled file.
- **A commandlet flag written with a value is read, and `migrate -Check=true` no longer writes.** The engine's
  parser moves every `-Name=value` out of the switch list into a parameter map, and every verb looked for its
  flags in the switch list only, so `-Force=true`, `-Check=1` or `-DryRun=yes` read as absent, with no message:
  `migrate -Source=X -Check=true` migrated the file, and `fmt -Check=true` rewrote it. One rule now serves
  every verb: `true`, `1`, `yes`, `on` are on, `false`, `0`, `no`, `off` are off, and any other value -- an
  empty `-Force=` included -- is `DSH9110`, after which the command does nothing and exits `1`. The commandlet
  page used to say an unrecognised value meant on. See [Boolean flags](Docs/tools/commandlet.md#boolean-flags).
- **A commandlet error that belongs to no file is logged without a made-up location.** An argument error --
  `dump-layout -Style=Bogus` (`DSH9041`), `list-generated -As=Bogus` (`DSH9048`), an unknown `check -Platform`,
  a `pass-registry` failure -- was printed as `../../../Engine/Binaries/Win64/(1,1): DSHnnnn: ...`: the empty
  path was made absolute, into the engine's Binaries directory, and shown as the place of the mistake. It is
  `DSHnnnn: ...` now.
- **A 1.x `Function SelfContained` embeds the functions it calls again.** The modifier asked 1.x to embed a
  function's callees in its Custom node; 2.0 does that for every function, yet the legacy front end turned the
  modifier into `@custom selfcontained`, which in 2.0 embeds nothing, so each call such a body made was left for
  the shader compiler (`DSH6264`) and failed. `SelfContained` and its old spelling `Inline` now read as a plain
  `@custom`; `Inline` still warns (`DSH6306`), with a message that says so.
- **The 1.x `UE.*` spellings build what 1.x built.** `UE.CollectionParam` in a `Graph` was `DSH5210`; it is
  the catalog's second name of `UE.CollectionParameter` now. The transform spaces only 1.x had --
  `AbsoluteWorld`, `CameraRelativeWorld`, `FirstPerson`, `Particle`, `InstanceParticle` -- were `DSH5215`; the
  front end writes the engine's names for them, with the warning `DSH5278`. `UE.TransformPosition` without a
  `Destination` went to the node's own `Local`, a transform that changed nothing; it goes to `World`, as 1.x
  wrote, and `dsc migrate` writes `Destination = World` out. `UE.TranslatedWorldPosition` no longer warns
  `DSH5278` at every call. See [Transform builtins](Docs/builtins/transform.md).
- **1.x text that 1.x read is read again.** A comma before the `)` of a block's attribute list
  (`Shader(Name = "M_X",)`) was `DSH2243`, and a `Properties` default or slider bound with an exponent
  (`float C = 1e3;`) was `DSH3254`.
- **`7 / 2` in a 1.x `Graph` is 3.5 again.** 1.x typed every number literal float and refused only a division
  of two integer constructors (`int(7) / int(2)`); since 2.0.0 any two integers were `DSH4243`. A `/` in a 1.x
  body is now the float division 1.x made unless both sides are integer constructor calls (legacy rule L27),
  and `dsc migrate` writes it as `float(7) / 2`. See [Integer division](Docs/graph/expressions.md#integer-division).
- **A `.dsm` builds its `Shader` and the function and layer blocks beside it; a `.dsf` refuses a `Shader`.** 1.x
  built them all from one `.dsm`; 2.0 refused the pair with `DSH6201`, the rule for a `.dss`. The material calls
  such a function by name, and its asset is built first. And a `Shader` block in a `.dsf`, which 1.x refused, built a material; it is
  `DSH2259` now. See [Source files](Docs/language/source-files.md).
- **A build key no longer depends on where the project is checked out.** The digest named every source and
  header by its absolute path, so a second checkout -- a teammate, a CI agent -- rebuilt and re-saved every
  generated asset it was given. It names them by their project-relative path now, like
  `DreamShader.SourceFile`. The key format is `DSK4`, so every asset rebuilds once after upgrading. See
  [Caching](Docs/generation/caching.md).
- **A node with several outputs passed straight to a pin is its first output in a 1.x body.**
  `UE.TransformPosition(UE.WorldPosition(), ...)` was `DSH5201`: legacy rule L3c read a node as its first output
  only where the catalog gives that output no width. 1.x connected output 0 to any pin, and so does the front end
  now, with the info `DSH5287`; `dsc migrate` writes the output's name (`UE.WorldPosition().XYZ`). A `.dss` still
  names the output.
- **Every corpus fixture runs.** A fixture and a header with one base name made one test name, and only the
  first file registered ran: `Legacy/IR/Rules/GraphFunctionHoist.dsm` sat behind its own `.dsh`. The fixture keeps
  the name and the header's test is `GraphFunctionHoist_dsh`.
- **`dsc.ps1` prints a compile's report whole.** A report is one log message of many lines -- every `Generated`
  line, then `Warnings:` and the warnings, or every error -- and the engine prefixes only its first line, so the
  driver showed the first line and dropped the rest: warnings, every error after the first, and every product
  after the first, which `-CleanNew` then missed. It reads the log as messages now.
- **`dsc.ps1 -CleanNew` deletes what the run created, in any project.** It asked git, so in a project that is not
  a repository nothing was ever deleted, and in one that is, any untracked asset was. The driver now records the
  `.uasset` files of the project's and its plugins' Content folders before the run and deletes only the new
  ones; git classifies the rewritten ones. This also counts what no log line names (`check -Shaders`' assets),
  maps a plugin's mount point to its Content folder, and lists the `.dreampass` registry files a run changed.
  A relative `-Out` / `-DiagnosticsOut` is the working directory's rather than the engine's Binaries folder, and
  `-Define A=1,B` is split into its items under `pwsh -File`.
- **`sync-skills.ps1` cannot break another plugin's skills.** `reference/` is published as
  `dream-shader-reference/`, so another plugin's `-Prune` no longer deletes it; a published file whose source is
  gone is drift for `-Check` and removed by `-Prune`; a plugin under `Plugins/<Group>/` gets its real path in
  every published line, and a relative `-Target` works.
- **`gen-diagnostics.ps1` never drops hand-written prose.** A code that loses its last raise site keeps its Cause
  and Fix under *Retired codes* on its page instead of losing them silently, and a page checked out with LF
  endings is no longer drift.
- **`build-plugin.ps1` names the UBT mutex.** A build refused because another UnrealBuildTool holds its global
  mutex -- which UAT reports as `Error_SDKNotFound` -- is `BLOCKED`, with what to do.
- **The diagnostics index states the severities a record has** since 2.1.0, instead of "always error".

## 2.1.0 - 2026-10-04

### Added

- **Custom Pass: render passes of your own, written as `.dsp` pipelines (UE 5.8).** A `.dsp` file declares
  named buffers and an ordered list of passes, each at the injection point of the renderer it chooses -- from
  `BeginView` before anything is drawn, through `AfterBasePass`, `AfterOpaque` and `BeforePostProcess`, to the
  points inside the post-process chain and `EndOfView` -- and compiles to a `UDreamPassPipeline` asset, which
  decompiles back to `.dsp`. A pass is a fullscreen Post Process material (written in a `.dss`, reading the
  pass's buffers through `UE.UserSceneTexture`), fullscreen or compute HLSL written in the `.dsp` or in a `.usf`
  of your project (in global shader slots, built from snapshots that passed a pre-check, so a typo in a shader
  never takes an editor down), a mesh pass that draws the primitives a stencil value, a pass layer or a named list
  selects with an override material or with their own (`UE.DreamPassOutput`), or a clear or a copy. Buffers can
  keep their history across frames, and an exported buffer is a render target ordinary materials
  (`UE.DreamPassBuffer`), Blueprints, UMG and Niagara read. Pipelines are activated by the project settings,
  `ADreamPassVolume`, `UDreamPassComponent` or the Blueprint / C++ API, which blend their parameter overrides as
  post-process volumes do. The new runtime module `DreamShaderPass` builds on every supported engine and runs
  passes on 5.8 and later. See [Custom Pass pipelines](Docs/language-v2/passes.md) and [Custom Pass
  runtime](Docs/runtime/index.md).
- **A pass's HLSL can be written in its `.dsp`.** An `hlsl { }` block in the pass holds whole functions -- what a
  `.usf` holds, with `Main` the entry unless `Entry` names another -- or just the statements of the entry, whose
  function the compiler writes, giving them `Id`, `GroupId`, `LocalId`, `LocalIndex` (compute) or `SvPosition`,
  `Pixel`, `UV` and an output named after each `write` (fullscreen). The file's one `hlsl { }` block holds code every
  such pass is compiled with, and entries a pass picks with `Entry = X;` alone, so two passes can run one entry with
  their own bindings. `Shader = "<file>.usf"` stays for large or shared shaders. A pre-check error is reported at its
  line of the `.dsp`, one in the shared code once for every pass it fails; the binder refuses shared code that
  names a pass's binding (they are `#define`s) and calls of an entry. Decompile and Adopt write the blocks back as
  they were written, and `DreamPass.ush` gains `DreamPassSample`, `DreamPassLoad` and `DreamPassSceneUV`. See
  [HLSL passes](Docs/runtime/hlsl.md).
- **The generated VS Code workspace knows the 2.0 sources.** *Open Dream Shader Workspace* associates `.dss` and
  `.dsi` with `dreamshader-dss` and `.dsp` with `dreamshader-dsp`, the language ids of the VS Code extension (2.1.0
  for `.dsp`), next to the 1.x sources' `dreamshaderlang`. See [Workspace](Docs/tools/workspace.md).

### Fixed

- **A slider range on a parameter that has none says so, where it is written.** `Slider(min, max)` on a 1.x
  `vec3` property, or `@slider` on a `float3` or `bool` uniform, was written onto a vector parameter or a static
  switch, which has no slider: the emitter warned twice that `MaterialExpressionVectorParameter` exposes no
  `SliderMin` and no `SliderMax` field, at the declaration. It is now one warning, DSH7233, at the slider range,
  and the range is dropped ([dreamshader-language-support#3](https://github.com/TypeDreamMoon/dreamshader-language-support/issues/3)).
- **A successful compile's warnings reach the editor extension.** The bridge cleared a file's diagnostics when it
  compiled, so a warning -- DSH7233, a metadata key the engine does not know -- was only in the log. A successful
  compile now files its warnings in `diagnostics.json`, with their codes, severity and positions, as a failed
  compile files its errors. (The error of [dreamshader-language-support#2](https://github.com/TypeDreamMoon/dreamshader-language-support/issues/2),
  an unquoted asset path reported at 1:1 by the 1.x generator, is DSH2151 at the path since 2.0.0.) See
  [Editor bridge](Docs/tools/bridge.md#diagnosticsjson).

## 2.0.2 - 2026-10-02

### Changed

- **The decompiler writes every Substrate node by name.** A Transmittance-To-MFP on a slab's SSS MFP
  came back as `Transmittance = ..., Thickness = ...` on the slab, a Coverage Weight as `Slab * w` in a
  local called `Multiply`, an Add as `+`, a Horizontal Mixing as `lerp`, a Metalness-To-DiffuseAlbedo-F0
  as `BaseColor = ...`: graph-exact, but a search of the text for the node the graph shows found
  nothing, and it read as a node lost or turned into another. They are now the calls they are --
  `SSSMFP = Substrate.TransmittanceToMFP(TransmittanceColor = ..., Thickness = ...).MFP`,
  `Substrate.Weight(A = ..., Weight = ...)`. The sugar is read back for the readable form only
  (`-Readable`, the bridge's `readable`), where a Substrate `A * w` is now a local called
  `SubstrateWeight`. Sources written with the sugar compile as before.

### Fixed

- **A Switch whose cases are named decompiles as the Switch.** It came back as the chain of branches
  the engine makes of it, which rebuilt as Floor and If nodes. With every wired case named, it is
  `UE.Switch(SwitchValue = s, Dry = a, Wet = b, Inputs = "((InputName=\"Dry\"),(InputName=\"Wet\"))")`,
  the node itself, as a Landscape layer blend is. A Switch with an unnamed case -- a new one's are --
  is the chain as before, and `DSH9073` now says to name the cases to keep the node.

- **A pin's constant is written in the pin's place.** An unwired pin that reads its `Const*` twin was
  written after every wired one -- `UE.LinearInterpolate(B = x, Alpha = t, A = 0.0)` -- and read as if
  A were missing; it is `UE.LinearInterpolate(A = 0.0, B = x, Alpha = t)`.

- **The Landscape layer blend, grass output and physical-material output decompile with their
  pins.** `LandscapeLayerBlend`, `LandscapeGrassOutput` and `LandscapePhysicalMaterialOutput` keep
  their pins in an array of structs and name each after what the entry holds, so the decompiler
  dropped every wire (`DSH9070`) and the array with them (`DSH9068`). The array is now written as the
  text the details panel pastes, without the pins -- `Layers = "((LayerName=\"Grass\"),(LayerName=\"Rock\",BlendType=LB_HeightBlend))"` --
  and each pin by the name the node shows, in its identifier form: `Layer_Grass = ...`,
  `Height_Rock = ...`, a grass entry's name, a physical material's. The catalog marks such a class as
  naming its pins per node, so a `.dss` call takes those names, and the emitter connects them once the
  array is on the node. A blend is as wide as its widest layer, and a blend of material-attribute
  layers is a `material`. A pin whose name is empty, a keyword, or one another pin or argument also
  answers to is still dropped with `DSH9070`.

## 2.0.1 - 2026-09-27

### Fixed

- **The 2.0 decompiler reads a Convert node back as what it computes.** A Convert (Make / Break FloatN)
  keeps its inputs, outputs and the mappings between their channels in arrays, which no call can
  name, so it came back as `UE.Convert()` with no argument, and a read of its second output as a
  read of its first: a float4 broken into two float2 pins decompiled to `UE.Convert(), UE.Convert()`.
  Each output is now written as the channels it is put together from -- `DXY.xy`, `DXY.zw`,
  `float3(Gain, 0.25, 0.75)` -- and rebuilds as ComponentMask and AppendVector nodes (`DSH9073`). A
  mapping the engine refuses is named (`DSH9063`).

- **The 2.0 decompiler reads a Switch node back as its branches.** Its cases are an array too, so it
  came back as `UE.Switch(SwitchValue = ..., Default = ...)` without a single case. It is now the
  chain the engine builds for it, `0.0 == floor(s) ? a : 1.0 == floor(s) ? b : default`; with nothing
  wired to SwitchValue, the one input its number picks (`DSH9069`).

- **A material that reads a VertexInterpolator decompiles.** A custom-output node was read back with
  no output, and the one custom output that hands a value on made the whole module invalid
  (`DSH9088`). It is `UE.VertexInterpolator(Input = ...)` wherever something reads it; a read of a
  node that has no output at all is a zero with `DSH9072`, not a failed decompile.

- **A SetMaterialAttributes pin the catalog does not know is named.** It was dropped without a word,
  where the same pin on a MakeMaterialAttributes said `DSH9072`; now both do.

- **`Substrate.ShadingModels` has its `ShadingModel` pin.** The engine declares it as an
  `FShadingModelMaterialInput`, the type of the material's own pins, and only `FExpressionInput` and
  `FMaterialAttributesInput` were taken for pins -- so the catalog listed none, a call could not wire
  one, the decompiler dropped the wire (`DSH9070`), and `Substrate = Bridge` left a computed shading
  model (`m.ShadingModel = UE.ShadingModel(...)`) off the node, where the engine's own conversion and
  [the bridge table](Docs/language-v2/substrate.md) put it. Every pin of that family is a pin now; it is
  not required, because the node reads its `ShadingModelOverride` when nothing is wired. The 1.x
  workspace manifest asks the engine for a pin's type by the pin's own index rather than by the order
  the properties are declared in, which the new pin would have put out of step.

## 2.0.0 - 2026-09-21

> The 2.0 line. This is a compiler rewrite rather than a feature release: a language front end
> that depends on nothing but Core, a graph IR between the parser and the material graph, the
> 1.x syntax carried as a second front end of the same compiler, and the HLSL-shaped `.dss`
> syntax alongside it.

### Added

- **DreamShaderLang 2.0: `.dss` sources.** A material written as what it always was underneath --
  HLSL with declarations. `uniform`s are parameters, `///` doc comments carry their metadata
  (`@group`, `@sort`, `@slider`, `@static`, `@default`, `@name`), `#pragma material(...)` holds the
  settings, and one `export void M(inout material m)` is the entry; an exported function with a
  return value is a material function, a `material`-typed one a layer or a blend. Real expressions,
  `if` / `for` / `?:`, helper functions that inline into the graph, `#include`, `/// @custom` HLSL
  bodies, and `extern` prototypes with `/// @asset` for function assets that already exist.
  [`Docs/language-v2/index.md`](Docs/language-v2/index.md).

- **One compiler, two front ends.** preprocess -> parse -> bind -> lower to a graph IR -> passes ->
  validate -> emit. A `.dss` is read by the 2.0 parser and a `.dsm` / `.dsf` by a **legacy front
  end** that reads the 1.x language into the same tree, so every source is built by the same IR
  emitter. Measured against frozen 1.x graph dumps of four real source roots: 68 of 68 sources
  rebuild the same graph, node for node. A `.dsh` header is read per declaration and may hold both
  dialects, so a project can migrate one file at a time.

- **Material instances as source: `.dsi`.** `#pragma instance(Parent = "M_Skin", BlendMode = Masked)`
  and one `uniform` per override, checked against the parent's real parameters (an unknown name, a
  name that differs only by case, another type and a missing `/// @static` are all diagnostics, not
  silent no-ops). The parent is a bare name of a DreamShader source in the same root or any object
  path; a stale parent is compiled first; instances of instances work. An override deleted from the
  file is deleted from the asset. [`Docs/language-v2/instances.md`](Docs/language-v2/instances.md).

- **`dsc migrate`: 1.x sources rewritten as `.dss`, each rewrite proved before it is written.** No
  comment is lost, the text builds as 2.0, it builds the same graph (the two IRs are compared from
  their roots), and the asset stays where it is. `-Check` writes nothing; `-All` takes the writable
  roots, `-Root <name>` one root, a plugin's included. What only the documented 1.x rules made work
  is written out as explicit 2.0 text, and each such rule is also a diagnostic on the 1.x source, so
  `dsc check` on a `.dsm` shows what a migration would change. On the development project all 71
  sources of four roots build as 2.0, and 68 compare equal; the three that do not are true
  differences the old text hid. [`Docs/tools/migrate.md`](Docs/tools/migrate.md).

- **A decompiler that writes 2.0 text.** `dsc decompile` reads the asset's graph into the compiler's
  own IR and prints a `.dss` -- or a `.dsi` for a material instance, holding only what differs from
  the parent. The printed text is parsed again before it is written, and the round-trip suite
  compiles it and compares IRs. What the language cannot say is named at the head of the file
  (`// Warning: DSH9064: ...`), never dropped silently. `-SourceFile` decompiles every asset one
  source builds into one file, `-KeepAssetPath` writes the `/// @name` that lets a rebuild take over
  the original, `-Readable` prefers HLSL sugar over class-exact node calls, `-DiagnosticsOut` writes
  the diagnostics as JSON. The 1.x exporter stays behind `-Format Legacy`.

- **`UE.` calls inside a `/// @custom` body.** `float T = UE.Time();` in custom HLSL is lifted out
  into an input of the Custom node and wired at every call site, the way 1.x `GraphFunction` bodies
  always worked -- now by the same code in both front ends. A lifted call may read the function's
  parameters, not its locals (`DSH6326`).

- **New commandlet verbs.** `check` compiles as far as IR validation and writes no asset (`-Shaders`
  builds the products and reports HLSL errors against source lines); `dump-ir` writes the lowered IR,
  `index` the symbol index a language service reads, `export-catalog` the builtin node catalog as
  JSON, so tools can bind `UE.*` without an editor. Every verb that takes a source takes `.dss`,
  `.dsi`, `.dsm` and `.dsf`.

- **Editor.** *New Instance* in the Material Content Browser; *Adopt Into Source* on a hand-edited
  instance rewrites its `.dsi` value by value, so comments and order survive; node <-> source
  navigation for assets built from a `.dss`.

- **Substrate sugar.** A Substrate graph written the way it is thought of. `A + B`, `A * w` and
  `lerp(A, B, t)` over Substrate values are `Substrate.Add`, `Weight` and `HorizontalMix`; the five
  composition nodes take their operands by position, and `Substrate.Mix` / `Substrate.Layer` are their
  short names. `Substrate.Slab(BaseColor = ..., Metallic = ..., Haziness = ..., Transmittance = ...,
  IOR = ...)` takes the parameters people have textures for, and the compiler puts the conversion node
  in front of the pins they stand for -- shared between slabs that convert the same values, folded to
  a constant for an `IOR` that is a number. An `if` or `?:` decided at run time over Substrate values
  is a `Substrate.Select` (UE 5.6; earlier 2.0 builds refused it). `Substrate S = Substrate.Slab();` followed by
  `S.Roughness = r;` builds a value member by member, in any order, `#if` lines included, and the first
  use of `S` makes the node -- through the path the call takes, so the two spellings cannot differ.
  `m.FrontMaterial` of a material that arrived through a pin reads through GetMaterialAttributes,
  which is what lets a layer blend carry Substrate. Every sugar is a spelling and nothing else: the
  graph is the one the long form makes, both front ends have it (a `.dsm` writes
  `Base.FrontMaterial = Substrate.Layer(Clear * Coat, Body, 0.01);` in its `Outputs`, and needs no
  `Graph` section when its `Outputs` compute everything), and the decompiler reads it back wherever
  that is graph-exact. [`Docs/language-v2/substrate.md`](Docs/language-v2/substrate.md).

- **`#pragma material(Substrate = Legacy | Bridge | Native)`.** One source for two kinds of project.
  Under `Bridge`, in a project that has Substrate on, the shading attributes of a Surface material move
  into one `Substrate.ShadingModels` node on `FrontMaterial`, and what the engine still reads off the
  material itself -- `Opacity`, `WorldPositionOffset`, the customized UVs -- stays. `Native` driving
  `FrontMaterial` with Substrate off is refused before the engine gets the chance (`DSH4382`). `Legacy`
  is the default and changes nothing. `DS_SUBSTRATE` joins the build key of every material that says
  `Bridge` or `Native`, so switching the project setting rebuilds exactly those.

- **The Material Content Browser makes `.dss` sources.** *New ▾* has a *DreamShaderLang 2.0* section --
  **Material (.dss)** and **Material function (.dss)** beside **Instance (.dsi)** -- ahead of the 1.x
  blocks, which stay for a project that has not migrated. The name typed is the `export`'s, and so the
  asset's; the folder decides where under `/Game` it lands.
  [`Docs/tools/material-browser.md`](Docs/tools/material-browser.md#new-source).

- **Graph layouts that read the source.** *Project Settings > DreamShader > Graph Layout Style* has
  three styles computed on the compiler's IR rather than on the finished graph. `Blocks` is a page of
  boxes in source order -- one per `#pragma region` or run of statements, a region that holds regions
  a box around their boxes -- each a small left-to-right drawing, with **no wire between two boxes**: a
  value another box reads gets a named reroute (`DS_<variable>`) beside it and a usage in every box
  that reads it, a constant is written again where it is read, and what drives the material leaves its
  box through the reroute pair in front of the output. `SourceBands` is one band per statement in the
  order of the text; `Layered` is the whole graph in layers by distance from the outputs; those two
  insert nothing. All three obey `#pragma layout` to the unit, box `#pragma region`s with their
  nesting and are deterministic. `Blocks` is the default; `Classic` -- the 1.x layout -- can still be
  chosen. `dsc dump-layout` draws the IR styles for any source as SVG (coordinates as JSON with
  `-Json`) and builds nothing.
  [`Docs/generation/graph-layout.md`](Docs/generation/graph-layout.md#layout-styles).

- **`dsc fmt`.** The language's own printer as a formatter, for `.dss`, `.dsi` and 2.0 headers. It
  refuses to write a file it cannot vouch for: the formatted text has to parse, to the same
  declarations, with every comment, and format to itself -- otherwise the file is left alone and the
  fault is the formatter's (`DSH9044`). A file with 1.x declarations is `migrate`'s, a file that uses
  `#if` is left as it is; `-All` takes the project's own source root, `-Check` writes nothing and
  fails when a file would change.

- **`dsc list-generated`, and a page on source control.** Every asset the sources build, named
  without building any: package names, project-relative files, a ready `.gitignore` block, or JSON.
  [`Docs/generation/source-control.md`](Docs/generation/source-control.md) sets out which generated
  assets have files at all since 2.0 and the two workable recipes for versioning them -- ignore them
  and build on every machine, or commit them as writable derived binaries and let CI prove they match
  their sources.

- **The editor feeds the language service.** Every compile that gets as far as a bound module -- a
  failed one included -- refreshes the symbol index of its source under `Saved/DreamShader/Index`,
  by the rule `dsc index` writes by; the builtin node catalog is exported once the editor has loaded.
  The VS Code extension (2.0.0) answers Go to Definition, Find References, Hover, the Outline, Rename
  and `UE.` / `Substrate.` completion for `.dss` sources from those two files, and its *Reveal in
  Material Editor* command drives the bridge's `reveal-node`.

- **Every diagnostic has a page.** 617 `DSHnnnn` codes, each with its message, where it is raised,
  a cause and a fix, including the codes raised from several places with different messages.
  [`Docs/diagnostics/README.md`](Docs/diagnostics/README.md).

### Changed

- **A generated graph is laid out by `Blocks`.** The graph of a material or a function is rearranged
  the next time its source is rebuilt: boxes in source order, `DS_<variable>` named reroutes between
  them where 1.x had `DS_Shared_*`, a constant repeated in every box that reads it. What the material
  computes does not change, and node positions are not part of the divergence digest, so nothing reads
  as hand-edited. *Graph Layout Style = Classic* keeps the 1.x arrangement.
  [`Docs/generation/graph-layout.md`](Docs/generation/graph-layout.md#layout-styles).

- **The compiler is its own module, and the compile interface moved to the runtime module.** Through
  1.9.x `DreamShaderCompiler` was a Runtime module holding only an interface, and the compiler lived
  privately in `DreamShaderEditor`. `DreamShaderCompiler` is now an **Editor** module that holds the
  pipeline, the emitter and the asset layer, and the interface lives where every caller can reach it.

  | Before | Now |
  | :-- | :-- |
  | `#include "DreamShaderCompilerInterfaces.h"` (module `DreamShaderCompiler`) | `#include "DreamShaderCompilerInterface.h"` (module `DreamShader`) |
  | `UE::DreamShader::Compiler::IDreamShaderCompiler`, `...::FDreamShaderCompileRequest`, `...::EThinCustomPersistence` | the same names in `UE::DreamShader` |
  | `FDreamShaderCompileService Service(Adapter); Service.CompileAssets(...)` | `GetDreamShaderCompiler()->CompileAssets(Request)` -- null in a game target, so check it |
  | `FDreamShaderCompileResult { bSucceeded, Message }` | plus `Code`, the `DSHnnnn` of the first error |
  | no way to reach the shipped compiler from another module | `GetDreamShaderCompiler()`; the pipeline, the emitter and the catalog are exported for editor modules |

  [`Docs/api/compiler-module.md`](Docs/api/compiler-module.md).

- **1.x sources keep their documented leniencies and lose the undocumented silent ones.** Where 1.x
  accepted a text without a word and built something other than what it said, the legacy front end
  says so: an operator the 1.x expression reader stopped at (`a < b ? x : y` silently became `a`) is
  `DSH2200`; an argument a call spelling never read is `DSH5254`; a name in another case
  (`DSH5275`), a `float4` wired into a `float3` place (`DSH5289`), a variable assigned without ever
  being declared (`DSH5292`) still build, and now say what they rely on. The file-kind rule for a
  `.dsh` is decided per declaration (`DSH2249`) instead of by a substring scan, so a comment that
  mentions `Shader(` no longer fails a header.

- **`decompile` writes 2.0 text by default.** A script that expects a `.dsm` / `.dsf` passes
  `-Format Legacy`, or an `-Out` with that extension. Material instances, which the 1.x exporter
  rejected, decompile to a `.dsi`.

- **"In-memory" is gone; a ThinCustom product is *Ephemeral* or *Materialized*.** The word meant
  three different things at once, and that was the whole problem: a `bTransient` request flag on the
  compile request (which all three product kinds carried), the `IsAsset()` lie that hides a generated
  instance (which only ThinCustom has), and a "storage decides" rule that could overrule the request
  after the fact. A user reading `DSH8115` could not tell which one was being talked about, and
  neither, on a bad day, could the code -- the accident where a build through the old MCP server reached only memory while
  a stale file on disk won came out of exactly that confusion.

  There is now one concept with one name.
  `UE::DreamShader::Compiler::EThinCustomPersistence { Ephemeral, Materialized }` is the state of a
  **ThinCustom** product, and nothing else has such a state: a `Graph`-backend `UMaterial` and a
  `.dsf` `UMaterialFunction` are ordinary engine assets with no `IsAsset()` to lie with. Two
  transitions exist -- **Materialize** (an explicit action, a cook, or creating a child instance) and
  **Make Ephemeral** (deleting the package on disk) -- and one rule decides everything else: a product
  with a package on disk stays on disk.

  The behaviour of each state is unchanged. What changed is that it can now be named.

  | Before | Now |
  | :-- | :-- |
  | `FDreamShaderCompileRequest::bTransient` | `FDreamShaderCompileRequest::ThinCustomPersistence` |
  | `FDreamShaderCompileService::Compile*(path, bForce, bTransient)` | `Compile*(path, bForce, EThinCustomPersistence)`, defaulting to `Materialized` |
  | `FDreamShaderEditorBridge::CompileSourceFile(path, bForce, bInMemory, msg)` | `CompileSourceFile(path, bForce, msg)` -- the bridge is always the interactive path |
  | `FDreamShaderEditorBridge::GenerateAllInMemoryMaterials()` | `GenerateAllSources()` |
  | `[In-Memory]` log prefix | `[Ephemeral]`, on ThinCustom lines |
  | *Show In-Memory Materials* (`bShowInMemoryMaterialsInContentBrowser`) | *Show Ephemeral Materials* (`bShowEphemeralMaterials`) |
  | *Clean Persisted Generated Assets* | *Make Ephemeral* |
  | `EBrowserStorage::InMemory` / `EBrowserSourceStatus::InMemoryUntracked` | `::Ephemeral` / `::EphemeralUntracked` |
  | `Docs/generation/in-memory.md` | [`Docs/generation/ephemeral.md`](Docs/generation/ephemeral.md) |

  **Config migration.** A project that set `bShowInMemoryMaterialsInContentBrowser` in
  `DefaultEngine.ini` is migrated on load: the old key is read once and folded into
  `bShowEphemeralMaterials`, so the toggle does not silently revert to its default. The migration is
  a `PostInitProperties` read of the raw key rather than a deprecated `UPROPERTY` shim, because UHT
  keeps the `_DEPRECATED` suffix in a property's name and config load keys off that name -- the shim
  would look for a key nobody ever wrote.

- **A run-time `if` over Substrate values compiles.** It was `DSH4378` in earlier builds of this
  line; it is a `Substrate.Select` now, and the code is left for an engine that has no such node.

- **The decompiler writes Substrate the way sources do.** `Substrate.Slab(...)` rather than the
  reflected `Substrate.SubstrateSlabBSDF(...)`, operators and `lerp` for the three composition nodes
  with nothing set on them, and `BaseColor = ...` for a conversion node that feeds one BSDF and
  nothing else. All of it is graph-exact, so none of it waits for `-Readable`.

- **`Make Ephemeral` lists ThinCustom products only.** *Clean Persisted Generated Assets* used to
  offer to delete saved `UMaterial` and `UMaterialFunction` assets too. Those have no Ephemeral state
  to return to, so deleting them was not "making them ephemeral" -- it was just deleting them. The
  command now scans for `UDreamShaderMaterialInstance` alone.

- **Graph layout always runs.** The *Lay Out In-Memory Graphs* project setting
  (`bLayoutInMemoryGraphs`, added in 1.5.x to turn layout back on for memory-only materials) is
  **removed**, along with both of its readers. Layout runs for every generated graph; the only
  remaining opt-out is the large-graph performance guard (1200 expressions with no `Layout` section),
  which is unchanged.

- **`dump-graph` names the pins of the attribute nodes by attribute.** `BreakMaterialAttributes`,
  `GetMaterialAttributes` and `SetMaterialAttributes` name their inputs with translated text, so a capture
  taken in a Chinese editor did not compare equal to one taken in an English editor. Their inputs are
  `MaterialAttributes` and the attribute's own name now, and a Get or a Set also lists its attributes in
  `props` (`AttributeGetTypes`, `AttributeSetTypes`) -- they are arrays of `FGuid`, which the dump leaves
  out everywhere else, and without them two Gets that publish different attributes dumped alike. A
  capture of a graph that has one of these nodes differs from a 1.9 capture of the same graph; nothing
  else moved.

### Removed

- **The 1.x generator and the 1.x parser.** `Source/DreamShaderEditor/Private/MaterialAssetGeneration`
  (42 files) and `DreamShaderParser.h` with `FTextShaderParser::Parse` are gone; the legacy front end
  and the IR emitter do their work. `DreamShaderTypes.h` stays, because the asset layer still speaks
  it, but nothing parses into it any more. The 1.x parser's own codes (`DSH2007`, `DSH3133`,
  `DSH3137` and their neighbours) are no longer raised; [`Docs/api/parser.md`](Docs/api/parser.md)
  maps the old entry point to the new one.

- **`FDreamShaderCompileService` and the editor's compile adapter.** See *Changed* above.

### Fixed

- **The plugin builds on its own again, on 5.5, 5.6 and 5.8.** The 2.0 code had only ever been built inside
  one 5.8 project, where a unity build lends every file its neighbours' includes: `RunUAT BuildPlugin`
  failed on a stock 5.8 with three missing includes, and on 5.5 and 5.6 with engine members that are
  younger than those engines -- two of them inherited from `1.9.0`'s kept ThinCustom overrides. A member
  whose first engine nobody can name is now asked of the type rather than of a version number, a
  parameter-collection parameter is asked of the engine header by `DreamShader.Build.cs`, and the
  attribute list that is private before 5.8 is reached through the public lookups. What an older engine
  cannot do is said by name where it happens.
  [`Docs/api/version-compat.md`](Docs/api/version-compat.md#asked-of-the-type).

- **A generated layer, blend or attribute function read as hand-edited in an editor of another
  language.** The [divergence](Docs/generation/divergence.md) digest named every input by the engine's
  `GetInputName`, and three nodes answer that with translated text: `BreakMaterialAttributes` (`Attr`),
  and `GetMaterialAttributes` / `SetMaterialAttributes`, whose pins carry the attributes' display
  names. A digest stamped by an English editor therefore did not match what a Chinese editor computed
  for the same graph, and on a team that uses both, each side saw the other's assets as `Diverged` and
  was refused the rebuild. Inputs are named by the attribute itself now, and the digest also covers
  which attributes a `GetMaterialAttributes` publishes -- retargeting an output moves no connection, so
  that hand edit went unseen. The digest format moves from `DSD3` to `DSD4`: as with every format
  change, each generated asset reads as `Unstamped` once and is restamped by its next rebuild, which
  means a hand edit made before that rebuild is not detected.

- **A layer blend could not write `FrontMaterial`.** A blend's result starts empty, so its writes
  become a `MakeMaterialAttributes` -- which has no pin for `FrontMaterial` or `SurfaceThickness`
  (`DSH8212`). What Make has no pin for is set by a `SetMaterialAttributes` on top of it, in both
  front ends.

## 1.9.1 - 2026-09-08

### Fixed

- **The decompiler reached a node's pins through `GetInputsView()`, which UE 5.5 deprecated and UE 5.8
  reports as C4996 -- a warning today, a compile error in whichever release removes it.** The
  custom-output pin walk and the `SetMaterialAttributes` base/value reads now count pins with
  `GetDreamShaderExpressionInputCount()` and fetch each one with `GetInput(Index)`, which hands back
  `nullptr` past the last pin, so the existing `IsConnected()` test covers "no such pin" and "not
  wired" alike. The one remaining `GetInputsView()` call is the UE 5.3-5.4 branch of
  `GetDreamShaderExpressionInputCount`, where `CountInputs()` does not exist yet and the deprecation
  is not in force; [Docs/api/version-compat.md](Docs/api/version-compat.md) records it. Contributed by
  @youli42 in #36.

## 1.9.0 - 2026-09-08

### Added

- **Conditional compilation: `#if` / `#ifdef` / `#ifndef` / `#elif` / `#else` / `#endif`, plus
  `#define` and `#undef`.** A
  static switch is a node, so it can only choose between two *values* inside a `Graph` body. It has
  nowhere to stand when the difference between two builds of a material is a *declaration* — a
  different `ShadingModel`, a different set of `Outputs`, a different `import`, a whole block that
  should not exist at all. Under Substrate a material wants all four at once, and no arrangement of
  switch nodes expresses any of them, because the difference is in what the material **is** rather
  than in what it computes. The new directives are evaluated over the source text at generation time,
  before parsing, so they can cut any line of the file. A branch that is not taken never reaches the
  parser and never becomes a node.

  Conditions are full constant expressions — `defined`, `!`, `&&`, `||`, comparison, arithmetic and
  string equality, with C's rule that an undefined name reads `0` — over a define table assembled
  from five tiers, each overriding the last: the read-only builtin `DS_` environment facts
  (`DS_ENGINE_MAJOR` / `_MINOR` / `_PATCH`, `DS_SUBSTRATE`, `DS_PLATFORM`, `DS_PLUGIN_VERSION`), then
  **Preprocessor Defines** in the project settings, `RegisterDreamShaderDefine` from C++, a define
  provider delegate pulled fresh at resolve time, and `-Define=NAME=VALUE` (short `-D=`) on the
  commandlet. Everything a builtin can say is an objective fact about the compiling process, so that
  tier is read-only in both directions and `DS_` is reserved as a *prefix* rather than as a list —
  adding a builtin later cannot then start silently losing to a name some project already registered
  under it. `DS_PLATFORM` is deliberately the *ini* platform name rather than `PlatformName()`, which
  answers `WindowsEditor` in the editor and `Windows` in a cook and would preprocess one source two
  ways across a cook boundary; `DS_PLUGIN_VERSION` falls back to `"unknown"` rather than going
  undefined, so `defined()` cannot flip for a reason unrelated to the source.

  Define names are case-sensitive, matching C and HLSL — but *not* because `FString` provides that.
  It does not: `FString` has no in-class `operator==`, its `Equals` default has already moved to
  case-sensitive in this engine tree, and `GetTypeHash(FString)` is still the case-insensitive
  `Strihash`, so a default `TMap<FString, …>` makes case behaviour an engine-version detail and a
  plugin built against 5.6, 5.7 and 5.8 would have three subtly different languages. The rule is
  pinned instead, in key funcs that fix `ESearchCase::CaseSensitive`, and applied to **both** maps —
  the define table and the touched-define set. Leaving the latter as a plain `TMap` is not untidiness
  but a hole in the build key's soundness proof: `Foo` and `FOO` would merge into one entry, only one
  value would reach the hash, and changing the other would rebuild nothing.

  Two shapes of the output are load-bearing rather than tidy. **The preprocessed text has exactly as
  many lines as the input** — every directive line and every cut line is emitted as an empty line,
  never removed — because the diagnostics mapper recovers physical line numbers by counting lines
  inside each file's `// Begin/End DreamShader source:` block, which is the same reason the import
  inliner already blanks its own directive lines. Drop one line and every error below it in the file
  points somewhere else, in every source that uses a conditional. And **the preprocessor runs before
  imports are extracted**, which is what lets an `#if` decide whether an `import` is taken at all; the
  price is that `#define` is file-local, unlike C, since a header is inlined only after its own
  directives have been resolved. The two cannot both be had, and wrapping `import` is worth more than
  C's include-order-dependent macro state — central switches have three channels built for them.

  The dependency graph deliberately keeps scanning the **raw** file, so a source's dependencies are
  the union over every branch and editing a `.dsh` that only a dead branch imports still triggers a
  rebuild. Over-rebuilding is harmless; under-rebuilding is corruption. The build key goes the other
  way and folds in only the defines a source **actually read**, with an explicit `<undef>` sentinel
  for a name that was read while undefined: without the sentinel, a name absent from the map is a name
  whose later definition would not move the hash, and a source that quietly starts taking a different
  branch without its asset rebuilding is silent data loss. Short-circuited operands and names
  mentioned inside a cut branch are correctly absent — the condition that killed the branch is itself
  in the map, so it cannot change without being noticed. The fold has to be injective as well as
  sorted, which a `Name=Value;` join is not: a value may contain `=` and `;` (`-Define=A=1;B=2` is
  valid), so `{A: "1;B=2"}` and `{A: "1", B: "2"}` would collide and one would reuse the other's
  cached asset. The build key tag moves to `DSK3`, so every generated asset rebuilds once.

  **A `Function` body is opaque to all of this**, and finding that out was the most valuable thing
  the implementation turned up. A `Function` block's body is HLSL handed straight to the shader
  compiler, and the `#` directives in it belong to *that* preprocessor, with the engine's own defines.
  Across the whole source tree every HLSL `#` line in a `.dsm`, `.dsf` or `.dsh` — nine files, six
  `#include` and three `#if` chains — is inside such a body, with zero exceptions. Under a naive
  whole-file line scan `MATERIALBLENDING_SOLID` is simply undefined, reads `0`, and the `#else` branch
  wins unconditionally: `MF_MoonToonTranslucencyShadow` would have compiled green while returning the
  wrong value for every blend mode, with no diagnostic anywhere. So the preprocessor does not descend
  into `Function` or `GraphFunction` bodies at all — those lines are passed through verbatim, are not
  paired, do not count toward nesting, and never enter the touched set. The Adopt and sync gates apply
  the same rule, so a function whose HLSL branches on `PIXELSHADER` is not mistaken for a conditional
  source and stays adoptable. Outside a body, a `#` line is passed through only where something else
  claims it: `#Region` / `#EndRegion` keep the case-insensitive match they have always had, named
  explicitly rather than waved through by a broader rule. Everything else is `DSH1035` — `#include`
  (the spelling is `import`), a typo such as `#endfi`, and a mis-cased `#IF` alike, because a
  swallowed `#endfi` would leave everything below it unconditionally enabled and a `#IF` that
  silently did nothing is no better.

  Three consequences are worth knowing before writing the first `#if`. An **inactive branch is not
  checked at all** — not lexed, not parsed, not generated — which is exactly the property that lets a
  `Settings` line be cut, and which means a branch nobody currently builds rots with no diagnostic;
  compile every define set you ship, one commandlet run each. A source containing any directive
  **cannot be adopted**: Adopt rewrites the source from the asset, the asset only ever holds the
  post-cut result, so adopting a conditional source would silently delete its conditionals. It refuses
  with `DSH8149` instead. And the **VirtualFunction startup sync refuses the same sources** with
  `DSH9001`, on harder grounds: it splices rebuilt declarations over recorded *byte* offsets, and
  line-count conservation buys line alignment only — a cut line becomes a shorter empty line, so every
  offset past the first cut is wrong, and a preprocessed string reaching the file writer would flatten
  every dead branch permanently. Worse, unlike Adopt nobody asks for it: it runs unattended at bridge
  startup across every writable source. Revert and Detach are unaffected, since neither writes the
  source, and the read-only users of the same scanner keep reading raw text. In the same spirit the
  decompiler never emits a directive — conditional compilation is one-way syntax.

  New diagnostics `DSH1030`–`DSH1042` at the driver stage, `DSH8149` on the Adopt gate, and `DSH9001`
  opening the previously empty `DSH9xxx` tools range. `DSH1034` and `DSH1042` split on one mechanical
  question rather than on which component threw — an expression that is *incomplete* is `DSH1034`
  (`#if (1`, `#if 1 &&`), one that *parsed completely* with tokens left over is `DSH1042` (`#if 1 2`,
  `#ifdef A B`, `#endif LABEL`). Splitting by throwing component was tried first and collapsed under
  its own argument: `#ifdef A B` is justified as desugaring to `#if defined(A) B`, so the sugar and
  the desugared form cannot carry different codes. `#define` is exempt, since its value runs to the
  end of the line — and that value is plain **text**, never tokenized or expanded, so
  `#define PP_SUM 1 + 1` is the five-character string `1 + 1` and not the integer `2`. Documented in
  [Docs/language/preprocessor.md](Docs/language/preprocessor.md).

- **A block form for `Outputs` expression targets: `Expression(Class="…", …) { Pin[0] = a; Pin[1] = b; }`.**
  A node with output pins can be given a name and reused; a *terminal* node — `VolumetricAdvancedMaterialOutput`,
  `ThinTranslucentMaterialOutput`, `RuntimeVirtualTextureOutput`, any `UMaterialExpressionCustomOutput` —
  has no output at all, so it can never be a value in the language and could only be described by
  re-stating the whole node once per pin: `Expression(Class=…, sevenProperties…).Pin[0] = x;` and
  again for `.Pin[1]`, and again. That would merely be verbose if the repetition were decorative, but
  the specification *is* the identity: output-target nodes are de-duplicated by class plus sorted
  argument list, so **one mistyped or forgotten argument on one of the lines silently produced a
  second node**, with the pins split across the two and no diagnostic anywhere. A seven-pin volumetric
  cloud output meant seven copies of the same argument list, each of which had to stay byte-identical
  by hand. `#define` was no escape: DreamShader's preprocessor evaluates defines for `#if` and never
  substitutes them into the source text.

  The block writes the specification once. It is lowered **in the parser** to one ordinary binding per
  `Pin[i]`, each carrying the class and argument map computed from the single shared head, so every
  lowered binding is byte-identical where identity is measured and the existing node cache collapses
  them onto one node. The generator is untouched: the one-node guarantee is a property of the lowering,
  not a new code path, and the block form and the statement form are indistinguishable downstream —
  same class resolution, same reflected-argument writes, same pin-index checks, same diagnostics. The
  two forms therefore mix freely: a block and a loose `Expression( … ).Pin[i] = x;` that agree on class
  and arguments fill different pins of the *same* node.

  `Expression( … ) { … }` is now the only construct that may open a brace inside `Outputs`, exactly as
  `Group("Name") { … }` is inside `Properties`; a brace after anything else is `DSH3133` rather than a
  confusing failure further down. Inside the block only `Pin[index] = <source>;` is accepted
  (`DSH3135`), comments and blank lines are free, an empty block is refused rather than silently
  building nothing (`DSH3136`), and a `;` after the closing brace is optional sugar. A multi-line head
  is folded to one line before it is spliced onto each pin selector, so the target text every
  downstream diagnostic quotes still reads as a single line.

  "A pin may be bound only once" now holds **at parse time and across both spellings**, keyed on the
  same class-plus-arguments-plus-index tuple the generator uses, and across repeated `Outputs`
  sections: `DSH3137` names the pin and both sources. Previously the collision was caught only at
  generation (`DSH8014`), which still stands as the backstop.

  The decompiler emits the new form for any terminal node with two or more connected pins and keeps
  the statement form for a single pin, so files that decompiled before this change still decompile
  byte for byte the same. New diagnostics `DSH3133`–`DSH3137`. Documented in
  [Docs/language/output-bindings.md](Docs/language/output-bindings.md), with the reuse-key note in
  [Docs/graph/node-reuse.md](Docs/graph/node-reuse.md) and the emission rule in
  [Docs/tools/decompiler.md](Docs/tools/decompiler.md). Closes GitHub issues #30 and #33.

- **Content Browser references paste in as they are: `Class'/Game/Folder/Asset.Asset'` is now an
  asset reference everywhere `Path(…)` is.** Right-clicking a texture and choosing **Copy Reference**
  puts `/Script/Engine.Texture2D'/Game/Cloud/T_VolumeCloud_03.T_VolumeCloud_03'` on the clipboard,
  which is the reference every other part of Unreal understands and the one thing DreamShaderLang
  did not: pasted into a texture default it was scanned as a call to a function named `Texture2D`
  and refused, and the only way forward was to hand-edit the pasted text down to the bare object
  path. Both the old `Texture2D'…'` spelling and the modern `/Script/Engine.Texture2D'…'` one are now
  stripped to the object path inside the quotes, and the shell may be written bare, in quotes, or as
  the path argument of `Path(…)` — so `Path(Game, "Texture2D'/Game/T_X.T_X'")` and a bare paste name
  the same asset.

  The stripping lives in one shared helper (`Public/DreamShaderAssetReferenceText.h`) applied at the
  front of **both** resolvers, because DreamShaderLang has two independent ones — the texture-default
  resolver in the parser and the asset-reference resolver in the generator — whose accepted forms had
  drifted apart. Adding the shell grammar twice would have widened that gap; adding it once narrows
  it, and the same helper is what a later feature needs to *recognise* the spelling in source text.

  The class in front of the quotes is not thrown away before it has been read. When the slot declares
  what it wants, a contradiction is now an error that names both sides — `Texture2D'…'` assigned to a
  `TextureSampleParameterVolume`, or a `MaterialFunction'…'` assigned to any texture — raised at
  parse time, before anything is loaded, instead of surfacing much later as a load failure or as a
  silently unbound sampler. New codes `DSH1043` (not a texture class), `DSH1044` (texture of the
  wrong dimension) and `DSH1045` (unrelated to the class an object-valued metadata slot declares). An
  *unknown* class is deliberately never an error: Unreal itself ignores the class when it resolves an
  export path, and a project may name classes the plugin has never heard of, so a prefix that cannot
  be placed is stripped and forgotten.

  **Behaviour change, and the one to read twice: a root written beside a path that begins with `/` is
  now ignored rather than prepended.** The two resolvers disagreed about this — the asset-reference
  one dropped the root, the texture-default one prepended it, which is why
  `Path(Game, "/Game/Textures/T_X")` resolved to `/Game/Game/Textures/T_X.T_X` and then failed to
  load. They now agree, and a shelled reference (whose path is always absolute) falls out of the same
  rule. The cost is that a *relative* path deliberately written with a leading slash —
  `Path(Game, "/Textures/T_X")`, a spelling `DSH1016`'s own message used to recommend — now resolves
  to `/Textures/T_X.T_X` and fails to load. Drop the leading slash: `Path(Game, "Textures/T_X")`.
  `DSH1016`'s message has been corrected to stop advertising the old spelling and to mention the new
  one.

- **Renaming or moving an asset now rewrites the `.dsm` / `.dsf` / `.dsh` files that reference it.**
  Until now the plugin listened for `OnAssetRenamed` in exactly one place — the Material Content
  Browser's list model, to refresh a row — and the generation side heard nothing at all. Renaming a
  texture therefore broke every source that named it, **silently**: nothing went wrong at the moment
  of the rename, and the failure surfaced at the next rebuild as an asset that would not load, long
  after the action that caused it and with nothing on screen connecting the two. The new service
  closes that gap. It catches the registry's rename event, coalesces the batch, rewrites the text, and
  lets the ordinary compile-on-save path rebuild what changed.

  Every accepted spelling is followed, and **the one that was written is the one that comes back**:
  `Path(Game, "Textures/T_X")` stays rooted and relative, `Path("/Game/…")` and a bare `"/Game/…"`
  stay absolute, a path spelled without `.Name` does not grow one, and the shelled forms that Content
  Browser's *Copy Reference* produces — `Texture2D'/Game/…'` and
  `/Script/Engine.Texture2D'/Game/…'` — keep their class prefix, which is the author's and not the
  plugin's to invent. A rooted reference only collapses to the absolute form when the asset actually
  left the root it was written against, because at that point no relative spelling exists any more.

  Two things it will not do, and both are the point rather than a limitation. **Matching is exact
  equality on the whole path, never a prefix test**: renaming `/Game/Foo` leaves `/Game/FooBar` and
  `/Game/Foo/T_X` alone, where a prefix match would corrupt a neighbour's references every time
  somebody renamed an asset whose name another one starts with. And **`Function` / `GraphFunction`
  bodies are skipped entirely**, using the same brace-, comment- and literal-aware tracker the
  preprocessor uses to answer the same question: a body is raw HLSL handed to the shader compiler, no
  asset path can legally live in one, and a false hit would splice a `/Game/…` string into shader
  code. Comments are left alone for the milder version of the same reason.

  The order is text first, rebuild second, and it is a guarantee rather than an accident: every file
  in a batch reaches disk before anything is compiled, because compiling the first file while the last
  one still named the old asset would fail for a reason that no longer exists by the time anyone reads
  the error. Renames are coalesced for half a second — *Fix Up Redirectors* raises a few hundred
  events in one frame, and one pass over the source tree per asset is not a plan — and only the editor
  that owns the bridge writes anything, so two editors open on one project cannot race on the same
  file.

  Each file is copied to `<file>.bak` before it is written, the same mechanism and the same name
  *Adopt Into Source* already uses, so there is one place to look after any DreamShader action has
  rewritten a source; a failure to back up (`DSH9020`) leaves the file untouched rather than writing
  it unprotected. One `Display` line per batch names every file that changed and every old → new pair
  behind it — which is the record to reach for when your editor announces that a file you had open
  changed on disk. Only the project source root is written; plugin roots ship their sources as
  authored and are never touched. Deletions are deliberately out of scope: a deleted asset has no new
  path to write, and the compile error is the correct outcome. The whole thing is switchable —
  *Sync Source References On Asset Rename* in Project Settings ▸ DreamPlugin ▸ Dream Shader, on by
  default, read live rather than cached at startup.

- **Generation can be cancelled, and warns when a shader compile is about to become a wait.** Every
  generation slow task now carries a Cancel button, and the cancel is checked after each progress
  frame. Cancelling takes exactly the path a failed compile takes: the atomic-rebuild rollback puts
  the asset back to what it held before the compile started, nothing is stamped, nothing is saved,
  and the compile reports the new `DSH9010` — *"Generation of '{Name}' was cancelled by the user; the
  asset was left unchanged."* The one thing it does not put back is the generated `DreamShader: `
  comment boxes, for the same reason a failed rebuild does not: they are destroyed before the
  rollback's snapshot is taken, and the next successful compile recreates them.

  Two warnings come with it, both advisory and neither able to fail a build. `DSH9011` fires once
  when the shader-compilation stage of one asset runs past thirty seconds, and says what a wait of
  that length almost always is, along with the way to check it (`ShaderCompileWorker.exe` busy in
  Task Manager means the compile is running, not hung). `DSH9012` says the same thing earlier and
  without waiting: while a `Custom` node's code is emitted, it is scanned for a `for` or `while`
  whose bound is one of the node's **input pins** — not a literal, not a `#define`d constant — next
  to an **implicit-mip** sampling call (`Texture2DSample`, `Texture3DSample`, `.Sample`, but not
  `SampleLevel` or `SampleGrad`). That pair is what forces the compiler to fully unroll a loop whose
  iteration count it cannot know, and it is the one shape that reliably turns a compile into a
  multi-minute stall. Neither warning is a claim that the shader is wrong; both are a claim about
  what you are about to spend.

  Cancellation is checked through a seam rather than by calling `FScopedSlowTask::ShouldCancel`
  directly, because `ShouldCancel` is gated on `GIsSlowTask` and answers `false` without a progress
  dialog — which would have left the cancel path with no way to be tested at all. The seam is empty
  in every non-test build.

- **`dump-graph`, a commandlet verb that writes a canonical JSON fingerprint of the graph each source
  generates.** This is a developer tool rather than a feature of the language: nothing in a shipping
  project needs it, and it produces no asset. It exists because the automation suite answers "does
  this still compile" and nobody had a way to ask the question that actually matters across a
  compiler change — "does this still compile to the *same graph*". The nearest thing was decompiling
  both sides and diffing the text, which puts the decompiler's own reuse and swizzle opinions between
  you and the answer, and which cannot see anything the decompiler does not print.

  `-run=DreamShader dump-graph { -Source=… | -All } [-Out=<dir>]` generates each source the way
  `compile` does and writes one `.graph.json` per generated asset, laid out as
  `<Out>/<root>/<source path>.<asset>.graph.json` so the dump tree mirrors the source tree and
  `git diff --no-index` compares two captures directly. The default `-Out` is
  `<Project>/Saved/DreamShader/GraphBaseline`. `./dsc.ps1 dump-graph -All` is the short spelling;
  `-Source`, `-All`, `-Define` and the `.dsf`-before-`.dsm` ordering are literally the same code the
  `compile` verb uses, so a baseline can never cover a different set of sources than the compiler
  does.

  Every design decision in the format is subordinated to determinism, because a fingerprint that
  changes between two runs of the *same* compiler cannot say anything about two different ones.
  Node identity is positional — `n0`, `n1`, … in a post-order depth-first walk from the material
  property inputs in `EMaterialProperty` order, or from a function's `FunctionOutput` expressions in
  sort-priority order — so no engine-assigned name, and in particular no `_12` suffix from a
  recreated `UObject`, can reach the file. `MaterialExpressionGuid`, a named reroute's `VariableGuid`
  and every other `FGuid` are out because they are reissued on every rebuild; node coordinates are
  out because regeneration reassigns them from the `Layout` section anyway; `NodeColor` is out for a
  sharper reason found by the divergence work rather than by reading — a named reroute seeds its
  colour from its own *path name*, so the recreated node repaints itself and two rebuilds of one
  unchanged source would disagree. What is left is the set the output digest already treats as
  content, which is deliberate: a dump that disagreed with the divergence gate about what counts as
  a hand edit would be two answers to one question. Keys are sorted case-sensitively at every level,
  floats print as `%.9g`, and the file is UTF-8 with LF endings and a trailing newline.

  **The verb never writes an asset**, and that is worth knowing before the first capture. Running it
  over a project must not mean rebuilding and re-saving every generated `.uasset` merely to read them
  back, so the whole sweep runs with the generator's write ownership switched off — which makes
  generation refuse, before the old graph is torn down, any asset that would persist. The consequence
  is that an asset already on disk is dumped **as it stands** rather than regenerated. On a compiled
  tree that is the same graph; on a stale one it is not, so compile first (`compile -All -Force`) when
  the sources may have moved. The run counts those assets and says so on its last line rather than
  leaving it to be discovered in a diff.

  New diagnostics `DSH9030`–`DSH9034` cover the dump's own failures: the output directory, the file
  write, a source with no asset to dump, an asset that would not load back, and an asset class the
  dump does not cover.

### Fixed

- **The `/DreamShaderGenerated` shader directory mapping was registered too late for materials
  loaded during engine start-up.** The runtime module loaded at the `Default` phase, but the engine
  validates a material's cached include paths as the material loads, and a generated material
  reached during `InitDefaultMaterials` -- `M_DreamWindGrass`, pulled in by a `PostConfigInit`
  module -- was validated while the mapping did not exist yet. The engine stripped the
  `/DreamShaderGenerated/MF_DreamWindSample_….ush` include from the cached data, every permutation
  then failed with `File not found`, and the material rendered as the default material for the
  whole session, since the start-up regeneration saw an unchanged source hash and skipped it. The
  module now loads at `PostConfigInit`, where shader directory mappings belong; the settings object
  does not exist yet at that phase, so the two directory settings are read from the ini directly
  (the same values the settings object later loads), with the built-in defaults as the fallback.


- **A rebuild kept `bUseMaterialAttributes` from the previous generation.** The flag is set by the
  `Base.MaterialAttributes` binding and was never cleared by `ResetMaterialToDefaults`, so a source
  that switched from `Base.MaterialAttributes` to `Base.FrontMaterial` plus individual root pins --
  the shape of a `#if DS_SUBSTRATE` branch -- came out of the rebuild with the flag still on. The
  engine then compiled every root pin from the unconnected MaterialAttributes input and ignored the
  individual bindings: opacity mask, ambient occlusion and the ray-tracing custom data all read their
  defaults, which on the MoonToon characters showed up as a whole-body darkening (the toon
  ray-traced shadow flags live in CustomData0). The reset now clears the flag with the rest.


- **A source-built engine's change to an expression class read as a hand edit on every asset using
  it.** The digest schema tag was the format version plus the engine version, but the property set
  the digest walks is per class, and a fork can add or rename a `UPROPERTY` on an expression class
  without the engine version moving. Every asset stamped before such a change then failed the
  divergence gate with `DSH8115` -- the MoonToon base material was refused a rebuild for exactly this
  reason, with the asset itself untouched since the commit that regenerated it. The tag now also
  carries a fingerprint of the reflected layout of every expression class in the asset, so a layout
  change reads as `Unstamped` (rebuilt normally, restamped) rather than `Diverged`. The format version
  moves to `DSD2`; every existing stamp reads as `Unstamped` once and is rewritten on the next rebuild.

  Which classes the fingerprint covers turned out to matter as much as the fingerprint itself. The
  first cut fingerprinted the classes the asset holds *at check time* -- and a node added by hand is
  usually a class the generated graph never had, so the tag moved, the check read "schema changed",
  and the one edit the gate exists to catch went through as `Unstamped`
  (`DreamShader.Compiler.Divergence.HandEditsAreDetected` caught it). The class list the tag was
  computed over is now stamped next to the digest (`DreamShader.OutputDigestClasses`) and the check
  recomputes the tag over *that* list, so a class-adding hand edit is compared and reads `Diverged`,
  while a fork changing the layout of a class the graph already used still reads `Unstamped`.

- **Docs: the fork's encoded-attribute members are `MoonEncodedAttribute0`–`4`**, not the pre-rename
  `Mooa…` spelling the MaterialAttributes, output-bindings and graph-layout pages still showed. The
  `Mooa…` spelling remains accepted as an alias on the read and write side; only `Moon…` is emitted.

- **A thin-custom generation whose shader compilation ran long showed a progress bar that never
  moved and could not be dismissed.** The whole compile — reading, parsing, building the graph, and
  then `UpdateStaticPermutation` → `PostEditChange` → save, which is what actually pushes the shader
  compiles — ran under a single uncancellable slow task, and the tail of it entered no progress
  frames at all. So the two halves of a compile that behave nothing alike were hidden behind one
  bar: graph construction, which is milliseconds, and shader compilation, which is unbounded. A
  material with an expensive permutation therefore looked exactly like a hung plugin, and users
  reported killing the editor because there was nothing else to do (GitHub issue #29). Progress is
  now split and labelled — every frame says `Step 1 of 2, building the graph:` or `Step 2 of 2,
  compiling shaders (this can take minutes):` — and the thin-custom path enters a real frame for its
  compile-and-save half instead of leaving the bar parked at the end of the graph build. The frames
  are nested inside the caller's coarse frame, so the accounting stays balanced and no
  `SlowTask.cpp` work-overflow ensure fires.

  Note what a cancel during stage two can and cannot do: it stops DreamShader, but it does not
  recall shaders Unreal has already dispatched, so `ShaderCompileWorker.exe` keeps working through
  whatever was queued. The asset is still left exactly as it was.

- **A rebuild refused for divergence told you to right-click an asset that, in the editor's default
  mode, has nothing to right-click.** `DSH8115` was four sentences of prose in the log and in the
  VSCode problems panel, and the three answers it named -- *Revert to Source*, *Adopt Into Source*,
  *Detach From DreamShader* -- lived only in a Content Browser context submenu. For a generated
  ThinCustom instance that submenu is unreachable: the instance exists only in memory and has no
  tile at all unless *Show In-Memory Materials* is on. So the message pointed at a door that was
  not there, for exactly the assets most likely to be behind it. A refusal now also raises a
  notification naming the asset and the source, with the three answers as buttons -- the same code
  the menu runs, dialogs and recompile included -- plus a fourth, **Show In-Memory Materials**,
  offered only when the refused asset is a hidden memory-only instance. That one deliberately does
  not close the notification, so revealing the asset does not take the answers away with it. The
  message itself is two sentences now; the explanations moved to the tooltips and to
  [Divergence](Docs/generation/divergence.md).

  Notifications are budgeted per **rebuild round** -- one watcher batch, one full scan, or one
  compile asked for on its own -- because *Recompile DSM* on a project with fifty hand-edited assets
  would otherwise raise fifty of them, which is not fifty offers of help but a wall in front of the
  editor. One notification per asset per round, none stacked on top of one still waiting for an
  answer, and past five assets in a round the rest collapse into a single summary carrying **Open
  Material Browser**, raised at the end of the round when the total is finally known. A full
  recompile therefore costs at most six. Nothing is raised headlessly: a commandlet, a cook and any
  `-unattended` run get the log line and the diagnostics exactly as before.

- **Dragging one slider on a generated ThinCustom instance permanently refused every future rebuild
  of its `.dsm`.** The divergence digest folded the instance's own parameter overrides into the
  fingerprint of what the asset holds, so an override read as a hand edit: the next time the source
  moved, the rebuild was refused with `DSH8115` and the only ways forward were Revert, which discards
  the very values that caused the refusal, Adopt, which refuses an instance with overrides anyway, or
  Detach, which ends the source's ownership of the asset. Under the default backend the generated
  asset **is** a thin instance, and tuning it is what it is for — so the gate was judging the plugin's
  most ordinary usage a violation, and the guidance in the docs amounted to "never use the asset you
  were given".

  Parameter overrides on the ThinCustom pair are now out of the digest and have a state of their own.
  `Tweaked` means "generated from the source, graph untouched, and the instance carries overrides".
  It is reported in the Material Content Browser's Provenance row and section, and it does **not**
  block anything: the gate answers only to `Diverged`. What still counts as divergence is unchanged —
  including an edit to the hidden base material's graph, which is what a rebuild would really destroy
  and which registers against the instance exactly as before.

  A rebuild no longer costs you the values either. The overrides are read off the instance before the
  base's graph is torn down and written back afterwards under the same name and kind — every kind the
  engine version has, found by walking the parameter kinds by index rather than from a hand-written
  list that would silently go out of date — and the static permutation is updated after the restore,
  so a restored static switch produces the shader map it asks for. A name the rebuilt material no
  longer declares cannot come back; those are dropped and named together in one `DSH8155` log line
  rather than vanishing quietly. Restoration runs on the success path only: a failed rebuild rolls the
  base's graph back and never reaches the clear, so the instance comes out of it untouched.

  **Adopt Into Source still refuses an instance carrying overrides**, and deliberately: the
  decompiler writes the hidden base's graph, which has nowhere to put an instance-level override, so
  adopting would write a source describing everything except the edit you actually made.

  One consequence to know about: the digest's composition changed, so its schema tag moved from
  `DSD2` to `DSD3`. Every generated asset stamped by an earlier version — materials and material
  functions included, not only instances — therefore reads as `Unstamped` once, is rebuilt normally
  the next time its source moves, and is restamped. That is the supported way to retire a digest
  format and nothing is refused by it, but it does mean the divergence gate cannot protect a hand edit
  made *before* that first post-upgrade rebuild. Comparing the new text against an old stamp instead
  would have reported every generated asset in the project as hand-edited, which is the outcome the
  schema tag exists to prevent.

## 1.8.0 - 2026-08-21

### Fixed

- **A `Domain="Volume"` material carries `bUsedWithVolumetricCloud`, and decompiling one no longer
  turns the flag back on.** Assigning a generated volume material to a Volumetric Cloud component
  warned that the material was not flagged for it, and the only cure was ticking the box by hand in
  the material editor, which the next generation overwrote. `ApplySettings` now derives the flag
  from the domain, so a Volume-domain material gets it without the source having to say so, and an
  explicit `bUsedWithVolumetricCloud = "false";` still wins — a Volume material that only feeds
  volumetric fog can decline the cloud shader permutations. Two things had to follow from that.
  First, on UE 5.8 the flag is written through
  `UMaterial::SetUsageByFlag(MATUSAGE_VolumetricCloud, ...)` rather than by assigning the member:
  5.8 deprecates every `bUsedWith*` field in favour of the accessors, so the direct write compiled
  with a C4996 that would become a hard error the release Epic removes them in. Which spelling is
  the portable one flips at exactly that version, in both directions at once — before 5.8
  `SetUsageByFlag` is *private* on `UMaterial` and the fields are plain public `UPROPERTY`s — so the
  write is gated on `DREAMSHADER_UE_VERSION_AT_LEAST(5, 8)` and each branch is the only one that
  compiles warning-free on its own engines. Second, the assignment moved out of the `Domain`
  branch and reads the domain back off the material, because `ResetMaterialToDefaults` does not
  clear usage flags: a material regenerated from `Volume` to some other domain used to keep a stale
  flag, and a source that omits `Domain` keeps the domain it already has. Reported in
  [#27](https://github.com/TypeDreamMoon/DreamShader/pull/27).

- **Decompile no longer drops `bUsedWithVolumetricCloud = "false"` from a Volume-domain material.**
  `AppendBoolMaterialSettingIfDifferent` decides whether a setting is worth writing by comparing it
  against the `UMaterial` class default, and for this one flag that baseline is now wrong: the
  generator derives it from the domain, so on a Volume material the value that needs no line is
  `true`, not `false`. A fog-only Volume material therefore decompiled to a source with no mention
  of the flag, and regenerating that source switched it on — `UMaterial` → `.dsm` → `UMaterial` was
  not an identity. Both directions now go through `GetDefaultUsedWithVolumetricCloud`, the single
  place that says what the domain implies, and the helper takes an explicit baseline for settings
  whose default is derived rather than constant.

- **`DreamShaderGraphDecompilerHelpers.h` compiles on its own.** It declares
  `GetMaterialDomainText(EMaterialDomain)` and `GetBlendModeText(EBlendMode)` without including
  either enum's header; a unity build only ever had them through a neighbouring translation unit, so
  the gap stayed invisible until a non-unity compile of that one file (`-SingleFile`) failed with
  four syntax errors per declaration. It now includes `MaterialDomain.h` and `Engine/EngineTypes.h`,
  as `DreamShaderMaterialGeneratorPrivate.h` already did for the same reason.

- **A swizzle survives the material editor.** A component selection like `CustomStencil.r` was written
  as an inline mask on the connection (`OutputIndex=0` plus `Mask/MaskR`), which the HLSL translator
  honours but the material graph editor cannot draw: pins correspond to an expression's `Outputs`
  entries, and no pin means "output 0, red channel only". `UMaterialGraph::GetValidOutputIndex`
  distrusts `OutputIndex 0` whenever a mask is present — that combination used to mean a pre-`OutputIndex`
  legacy connection — looks for a pin whose mask matches, finds none, and falls back to the node's
  **last** output. The wire is then drawn from that pin, and the first Apply/Save writes it back through
  `UMaterialExpression::ConnectExpression`, which also replaces the mask with the pin's own. On a
  `SceneTexture` node (`Color / Size / InvSize`) that turned `CustomStencil.r` into `InvSize`, silently,
  with no error anywhere: the stencil comparison then failed for every pixel and the effect the function
  gated simply stopped appearing. Any generated asset touched through the material editor was exposed,
  and duplicating one first did not help — the copy is corrupted the same way on its first save.

  Component selections are now emitted in a form the graph can round-trip. An inline mask is kept only
  where the editor resolves it back to the pin it already names; where the expression publishes the same
  value through several masked outputs (`TextureSample`'s `RGB/R/G/B/A/RGBA`, `VertexColor`, …) the
  matching output is named directly; otherwise a real `ComponentMask` node is emitted. Mixed output sets
  like `SceneTexture`'s are never retargeted, because there the outputs are different values rather than
  views of one. `ConnectCodeValueToInput` now `ensure`s the invariant, so a future masking shortcut says
  so instead of shipping a graph that decays on contact. Covered by
  `DreamShader.Compiler.Generate.GraphStableComponentMasks`. The build key tag moves to `DSK2`, so every
  generated asset is rebuilt once into the new form.

- **The regeneration skip key covers everything that decides what a source compiles into.** It hashed
  the prepared source text and nothing else, so anything *else* that changes the output left every
  already generated asset looking current: switching the **Default Compiler Backend** — which decides
  whether a `Shader` block becomes a `UMaterial` or a thin instance — retargeting a shading-model,
  blend-mode or domain mapping, or upgrading the plugin or the engine. The backend case was papered
  over with a forced full sweep bolted onto that one setting; the others were not covered at all.

  `DreamShader.SourceHash` is now a build key: prepared source text, default backend, the three
  mapping tables, the plugin version plus a hand-bumped format tag, and the engine version. The forced
  sweep is gone — each affected asset fails the skip check on its own, and one the setting does not
  affect is still skipped instead of being needlessly rebuilt. Imports need nothing extra, since the
  hashed text already has them inlined. Changing the key's composition invalidates every existing
  stamp: one rebuild per asset, once, which is the intended effect. Covered by
  `DreamShader.Compiler.BuildKey.CoversCompileContext`.

- **A batch of source files compiles in dependency order.** A `.dsm` that calls a `ShaderFunction`
  binds its call node against the live `UMaterialFunction` asset — `SetMaterialFunction` reads the pins
  off the object, not off the source — so compiling the caller before the callee bound it against the
  *previous* version of that function's interface. Renaming a function input and saving both files was
  enough to hit it, and which one won depended on the iteration order of a `TMap`. Both drain points
  (the watcher's pending-file batch and the whole-project sweep) now topologically sort by the import
  graph; only edges inside the batch are honoured, and a cycle is left for the import loader to reject
  with its own diagnostic. Covered by `DreamShader.Compiler.Order.*`.

- **One editor owns the bridge for a project.** The bridge directory is per-project — one `Requests`
  folder, one `status.json`, one heartbeat — so two editors open on the same project both polled the
  same queue (whichever got there first consumed the file, the other read a half-deleted one) and both
  overwrote `status.json` with their own pid, leaving a client unable to tell which editor was about
  to answer it. Ownership is now a lock file, `Bridge/owner.lock`, carrying the owning pid and a
  heartbeat: an owner is believed while its process is alive **and** its heartbeat is under 30s old
  (the pid test alone hands the bridge over whenever the owner is mid-compile, since a compile blocks
  the game thread; the heartbeat test alone leaves it unowned after a hard crash). It is released on
  shutdown so the next editor takes over on its next heartbeat.

  A non-owning editor still compiles its own in-memory materials, but does not consume requests, write
  `status.json`, or **write generated assets to disk**. That last part is a direct consequence of
  storage deciding how a rebuild persists: without it, two editors would both `SavePackage` the same
  file, and a save that loses that race is not a merge — it is a corrupted package or a dead editor.
  The commandlet is unaffected; it has no bridge and writing these assets is its whole job. The
  deferral is covered by `DreamShader.Compiler.Persistence.NonWriteOwnerLeavesDiskAssetAlone`; the
  lock itself needs two processes and is not automated.

- **A rebuild is refused while the asset is open in an asset editor.** An asset editor does not edit
  the asset: `FMaterialEditor` duplicates it into a transient `UPreviewMaterial` and copies that
  duplicate back over the original on Apply or Save, and the material instance editor writes back
  through a `UMaterialEditorInstanceConstant` wrapper. An editor left open across a rebuild was
  therefore holding a *pre-rebuild* copy, and the next Apply silently reverted everything the rebuild
  had done — surfacing later as a divergence report on the compile after that, a long way from the
  cause. Compiles now stop with `Asset '{ObjectPath}' is open in an asset editor, so it was NOT
  rebuilt. …`, and say to close it.

  Refusing is the only safe answer available: whether the editor's copy has unapplied edits in it is
  `FMaterialEditor::bMaterialDirty`, which is private to the MaterialEditor module, so "close it if
  it is clean" is not a question the plugin can ask — and closing it blindly would pop the engine's
  save prompt in the middle of a compile-on-save, or hang a headless build.

  **Revert to Source** and **Adopt Into Source** are the exception: they close the editor themselves,
  act, and reopen it, because both are offered on that editor's own toolbar and a permanently dead
  menu item there would be a bug rather than a guard. For Adopt the close must come first and the
  engine's save prompt is load-bearing rather than noise — unapplied editor changes are not part of
  "this asset's current contents" until it is answered. Cancelling it cancels the action. Covered by
  `DreamShader.Compiler.OpenEditor.*`.

- **An asset that exists on disk is rebuilt on disk, not in memory over the top of its own file.**
  The editor asks for a memory-only compile every time, and when that landed on a package which
  already existed, generation loaded the saved asset, rebuilt it in place, and then cleared the dirty
  flag. The result was an object that matched neither the file on disk nor anything that would ever
  be written, and that reported itself clean: a Save All could persist a state nobody chose, and the
  version visible in the editor disappeared on restart. The only signal was one log warning.

  Storage now decides how a rebuild persists, not the compile that asked for it
  (`IsGeneratedAssetPersisted`): an asset with a file behind it takes the persisted path — stamped,
  saved, dirty flag never faked — and one without stays memory-only. There is exactly one answer to
  "what is this asset" again. Covered by `DreamShader.Compiler.Persistence.*`.

  The startup sweep stopped forcing as part of this, and had to. Forcing was free while every
  in-memory asset regenerated regardless of its source hash; it stopped being free the moment a
  disk-backed asset started being *saved*, because every editor launch would then rewrite every
  persisted generated asset — disk churn, source-control noise and a slow startup, for rebuilds the
  source hash had already ruled out. Changing the **Default Compiler Backend** still forces, because
  the hash covers the source text and cannot see that setting.

- **A failed rebuild no longer empties the asset.** Regeneration cleared the graph and then built
  into the emptied asset, so any failure after the teardown left it empty — and the failures that can
  still happen at that point are ordinary ones, because a `Graph` block is compiled one statement at
  a time by the graph builder, long after the clear. An emptied material was bad; an emptied material
  *function* was much worse, since its call sites read their pins from the live asset, so one bad
  `.dsf` took every material that called it down with it. There was no undo either: generated assets
  are deliberately not `RF_Transactional`, because undo/redo desynchronizes the shader map.

  Teardown now *detaches* the old graph instead of destroying it (`FDreamShaderGraphRollback`), and
  destroys it only once the rebuild has fully succeeded. A failure restores the asset from a
  serialized snapshot taken before the teardown — render state, material-function usage, node graph,
  connections and `FunctionInput`/`FunctionOutput` pin GUIDs all come back, so existing call sites
  stay wired. Two details make it work: the snapshot is taken with delta serialization **off** (a
  property equal to the class default is otherwise skipped, and the restore would leave whatever the
  failed build had set it to), and it covers the asset's **editor-only data object** as well as the
  asset — since UE 5.1 the expression collection and the material property inputs live on a separate
  `UMaterialEditorOnlyData` / `UMaterialFunctionEditorOnlyData` UObject, so snapshotting the material
  alone captures nothing but a pointer to it. Covered by `DreamShader.Compiler.Atomic.*`.

  Two things fall out of it. The teardown's two deletion strategies collapsed into one: the
  node-by-node path existed to break inbound links, which is `O(n^2)` across a graph and pointless
  when the graph leaves as a unit, so the former 1200-expression threshold is gone and every rebuild
  takes the fast path. And `DependentFunctionExpressionCandidates` — the second, serialized node list
  whose stale entries used to arm a null-deref crash for the rest of the session after a failed
  function compile — is now reset at commit rather than at teardown, because a failed compile no
  longer empties the function at all.

- **The ThinCustom instance path runs the ownership guard.** It checked only the class of whatever
  sat at the target path, not its provenance, so generating onto a hand-authored
  `UDreamShaderMaterialInstance` adopted it and then cleared its parameter overrides. Since
  ThinCustom is the default backend this was the widest of the three creation paths and the only one
  without the check; it now refuses with the same message the material and function paths use. The
  gap was documented as a known warning in `Docs/generation/regeneration.md`, which is updated.

- **Cook-generated assets are registered with the AssetRegistry, so they reach the package.** The
  cook hook wrote every source file out as a persistent `.uasset` and then relied on the engine
  finding it, but a cook request is resolved through `IAssetRegistry::DoesPackageExistOnDisk`, which
  consults only the registry's in-memory state and has no filesystem fallback. Generation runs on
  post-engine-init, i.e. after the registry enumerated the content directories, so a freshly written
  package was invisible to that lookup: `DirectoriesToAlwaysCook` scanned the file off disk and then
  the request was dropped again, with no error anywhere — the material simply was not in the pak, and
  `LoadObject` failed at runtime in a Shipping build. `GenerateAllAssetsForCook` now records what its
  saves actually wrote (`UPackage::PackageSavedWithContextEvent`) and hands the filenames to
  `IAssetRegistry::ScanModifiedAssetFiles` before the commandlet's `Main` collects the initial
  requests, logging `DreamShader cook: registered {Count} generated package(s) with the
  AssetRegistry.` Reported in [#26](https://github.com/TypeDreamMoon/DreamShader/issues/26) against a
  `Domain="UI"` material; nothing about the fix is domain-specific.

- **`UE.CollectionParam(...) Name;` in `Properties` is as wide as the collection parameter.** The
  parser records the declaration form as a scalar (it cannot open the collection), and the generator
  used that width as-is, so a vector MPC parameter passed to a `float4` input was widened by rule 9 —
  three `AppendVector` splats — and the material failed to compile with `Can't append float4 to
  float4`. The generator now reads the width from the loaded collection when it creates the node
  (vector → 4, scalar → 1); an explicit `OutputType=` on the declaration still wins. Found while
  feeding DreamWind's five MPC vectors into a `Function`.

- **A render target is accepted where a texture of its dimension is expected.** `const VolumeTexture
  V = Path(Plugin.DreamWind, "RT_DreamWindVolume");` failed with `Const texture property 'V' expects
  VolumeTexture but '...' is a 'TextureRenderTargetVolume'`, because the dimension check compared
  asset classes (`UVolumeTexture`, `UTextureCube`, `UTexture2DArray`) instead of dimensions. It now
  reads `UTexture::GetMaterialType()` — the same answer the material compiler gives on a
  texture-object pin — so `UTextureRenderTargetVolume`, `UTextureRenderTarget2D`,
  `UTextureRenderTargetCube` and `UTextureRenderTarget2DArray` pass for their dimension, and anything
  else a texture-object pin would take (e.g. `UTexture2DDynamic`) does too. Compact texture tokens
  and `TextureObjectParameter`, `const` or not.

### Added

- **A Shader's Graph block can drive material properties directly, and the Outputs block became
  optional.** Writing `Base.BaseColor = ...` inside `Graph` does what the same line did inside
  `Outputs`, so a material that only routes the standard attributes no longer restates every one of
  them twice — once as a typed declaration, once as a binding of a variable to the attribute of the
  same name. `Outputs` is unchanged and still required for what only it can express: renaming a
  value on its way out, and `Expression(Class="...").Pin[N]` custom-output targets, which have no
  declared type to infer and must keep their declaration. Four things are refused rather than
  resolved: one property driven from both places (the block is order-free, the statement is not, so
  neither is the obvious winner), a Graph variable named `Base` (one identifier would mean a local
  on the right of `=` and an output on the left), reading `Base.X` back, and a material that ends up
  driving nothing at all. Repeating a write is allowed and the last one wins, like any other Graph
  assignment.

  `Base` is now reserved inside a Shader's Graph, which is a source-breaking change for a material
  that used it as a variable name; a material function is unaffected and keeps the name available.

- **A value that does not fit the material property it drives is refused where it is written.** The
  existing check compared the *declared* type of an output against its property, so it only ran for
  a binding whose source was a declared variable — an expression-valued binding, and now a Graph
  write, had nothing to check. The component count of the value that was actually built is now
  compared against the property instead, which covers every route to a material input and is a
  stronger question than what someone declared. Widening still happens (a scalar assigned to
  `BaseColor` splats); only a value too wide for its property is an error, and only when its
  component count is known rather than inferred.

- **A hand-edited generated asset is no longer rebuilt over.** Regeneration used to tear the graph
  down unconditionally, so editing a generated material and then touching its `.dsm` destroyed the
  edit with no diagnostic and no undo — regeneration is deliberately not transactional. Every
  successful generation now stamps `DreamShader.OutputDigest`, a fingerprint of what the asset
  actually holds, and the next rebuild compares it against the asset *before* anything is cleared. A
  mismatch fails the compile with a message naming three actions, all on the asset's right-click
  menu under **DreamShader**: **Revert to Source** (discard the edits and rebuild), **Adopt Into
  Source** (rewrite the `.dsm`/`.dsf` from the asset, backing the old one up to `<source>.bak`), and
  **Detach From DreamShader** (keep the asset, stop managing it). The digest covers exactly what a
  rebuild would destroy — nodes, connections, node properties, the reset-property set, a function's
  asset-level fields, and a ThinCustom instance's parameter overrides — and deliberately excludes
  what one would not: node positions, user comment boxes, pin GUIDs, and properties outside the reset
  list. See `Docs/generation/divergence.md`. Seven tests under
  `DreamShader.Compiler.Divergence.*`.

  Two details worth knowing. `-Force` does **not** override a divergence: `bForce` answers "is the
  source hash stale", and the editor asserts it for every file in its own startup sweep, so honouring
  it would have left the gate dead in the mode the editor spends all its time in — only the Revert
  action overrides one. And the source *path* (not the hash) is now stamped on memory-only assets
  too, because without it an in-memory asset classifies as foreign and the gate never fires; stamping
  the path alone cannot switch the source-hash skip on, which needs a matching hash as well.


- **`#include` at the top of a `Function` body is hoisted to file scope.** A `Function` block's
  HLSL used to be emitted verbatim between the braces of the generated `DreamShaderFn_*` definition,
  which made any `#include` land *inside* a function — fine for macro-only headers, a compile error
  for anything that defines a function. Leading `#include "…"` / `#include <…>` directives (only
  whitespace and comments before them) are now stripped from the body and emitted once, in first-seen
  order, right after the guard of the generated `.ush`; a `SelfContained` embed or a `GraphFunction`
  body puts them on the Custom node's `IncludeFilePaths` instead, ahead of the generated include.
  A directive after the first statement keeps the old behaviour. This is what lets a header shared
  between C++ and HLSL — DreamWind's `/Plugin/DreamWind/Shared/DreamWindShared.h` — be consumed from
  a `.dsf` without copying its functions into DreamShaderLang.
  `FTextShaderFunctionDefinition::IncludePaths` carries the paths; `PrepareCustomNodeCode` gained an
  `OutEmbeddedIncludePaths` parameter. Covered by `DreamShader.Compiler.Parser.FunctionIncludeHoist`
  and `DreamShader.Compiler.Generate.FunctionIncludeHoist`.

## 1.7.1 - 2026-08-16

### Fixed

- **Closing the editor crashed after using a Graph breakpoint.** An access violation reading
  `0x3b0` in `UMaterial::GetExpressionInputDescription`, from the probe preview's own destructor,
  reached through `FDreamShaderPreviewWebSocketServer::Shutdown` while modules were unloading.

  Modules unload from inside the exit path: `EngineExit()` raises the exit request, `FEngineLoop::Exit()`
  runs the purge, and only then calls `UnloadModulesAtShutdown()`. So a module tearing down its own
  state at that point is doing it *after* the objects it points at are gone. `TStrongObjectPtr` keeps
  the preview material out of the garbage collector's reachable-set sweep, but it does not exempt it
  from the exit purge — the pointer stayed non-null while the object behind it did not, which is why
  the existing null checks passed and the dereference still faulted.

  What it faulted on is worth naming, because nothing about the call site suggests it:
  `UMaterial::GetExpressionInputDescription` and `GetExpressionCollection` both dereference
  `GetEditorOnlyData()` without checking it, so reaching for a material's inputs or expressions after
  the purge is an unconditional null-plus-offset read rather than a recoverable failure.

  The teardown is now skipped once the engine is exiting. Skipping is correct and not merely safe:
  releasing the shared expression collection exists so the preview material cannot touch the graph
  material's nodes *later*, and at exit there is no later — both are being destroyed anyway. The
  ordinary path, where a client disconnects while the editor keeps running, is unchanged and still
  releases everything.

## 1.7.0 - 2026-08-16

### Added

- **Graph breakpoints in the live preview — "Start Previewing Node" for a text source.** Set a
  breakpoint on a `Graph` line and the preview mesh shows the value bound at that line instead of the
  finished material. This is the same idea as right-clicking a node in the Material Editor and
  choosing *Start Previewing Node*, except the "node" is a line of DreamShaderLang. It reuses the
  engine's own machinery to get there: the generator now publishes a per-source **debug table**
  mapping every `(line, name)` binding to the exact `UMaterialExpression` / output / channel-mask it
  produced, and a transient `UPreviewMaterial` — sharing the generated material's expression
  collection, with the probed node wired into its emissive (or `MaterialAttributes` / `FrontMaterial`
  for those value kinds, and a default-coordinate sample for a texture object) — is recompiled through
  `FMaterialUpdateContext`. `UPreviewMaterial::ShouldCache` keeps that recompile to a handful of
  shaders, exactly as the node-thumbnail path does.

  A breakpoint on a blank or comment line snaps forward to the next line that binds a value; a
  breakpoint set before the source has ever generated is remembered and attaches on the next compile;
  after a recompile the probe re-resolves automatically and the client is told the line it landed on.
  Wire protocol: `setProbe` / `clearProbe` / `probeState` — see [Docs/tools/preview.md](Docs/tools/preview.md).

### Changed

- **The streaming preview now sends raw RGBA8 frames instead of a PNG per frame.** A new
  `encoding: "raw"` session reads the render target back and streams the pixels as one self-describing
  binary frame (a 24-byte header — size, flags, camera, resolved probe line — then the pixels), with
  no PNG encode on the editor side. A browser/webview client paints them straight onto a canvas. This
  is most of what a smooth 30–60 FPS stream costs; PNG-encoding a 512² frame per tick was tens of
  milliseconds of game-thread time. The legacy `encoding: "png"` path (JSON `previewFrame` + tagged
  PNG) is unchanged for older clients.

- **Streaming got cheaper when nothing is moving.** Identical frames are dropped, and after a few in a
  row the render clock backs off to a low idle rate until an edit, a camera/mesh change, or a probe
  change re-arms it (a frame rendered while shaders are still compiling never backs off). A
  `previewControl` that omits a field — including `frameRate` — now keeps the current value rather than
  resetting to 2 FPS, and it can now carry `width` / `height` / `mesh` so the client can drive the
  render size and shape without a full re-request. A `force` flag on `previewMaterial` distinguishes an
  explicit refresh (regenerate) from a camera/mesh re-request (reuse the last generation).

## 1.6.0 - 2026-08-15

### Added

- **Ten more math builtins in `Graph`: `step` `smoothstep` `length` `cross` `asin` `acos` `atan`
  `atan2` `reflect` `refract`.** Every one of them had a node — or, for `reflect` and `refract`, a
  four-line definition — and none of them had a spelling, so the only way to write
  `step(0.5, x)` was `UE.Expression(Class="Step", OutputType="float1", Y=0.5, X=x)`, and the failure
  when you wrote it the HLSL way was `Unknown Graph function 'step'` wrapped inside whichever call
  the argument belonged to. The builtin surface goes from 19 spellings to 29.

  Three of the new names do not wire to a pin called `Input`, which is the whole reason the mapping
  is worth stating: `Step` and `Arctangent2` name their pins `Y` and `X`, and `SmoothStep` names them
  `Min`/`Max`/`Value`. Argument order stays HLSL's in every case, so `step(edge, x)` wires argument 1
  to `Y` and argument 2 to `X` and still means `x >= edge`. `length` and `cross` join `dot` as the
  builtins with a fixed return width — 1 and 3 components, authoritative — matching what those same
  classes already reported when reached through `UE.Expression`.

  `reflect` and `refract` are the first builtins that are not one node. Unreal has no expression for
  either, so they are lowered to the arithmetic HLSL defines them as: four nodes for
  `i - 2 * dot(i, n) * n`, and fourteen for refraction including the `If` that returns zero under
  total internal reflection. Both are exact and both are expensive; where the surrounding code is
  already HLSL, a `Function` body still does it in one node.

  **This widens a reserved namespace.** These ten names now shadow user code silently, the same way
  the original nineteen do — a `Function`, property or `ShaderFunction` named `length`, `step` or
  `cross` becomes unreachable from a `Graph` block with no diagnostic. Existing sources that declare
  one need renaming.

  Not added, and not addable: matrices. The Unreal material graph has no matrix value type at all,
  so `mul(M, v)` has no `Graph` spelling regardless of what the DSL does —
  `UE.Expression(Class="Transform"/"TransformPosition", …)` covers space conversions and a `Function`
  HLSL body covers the rest. Still absent but reachable through `UE.Expression`, each having a node:
  exponential, logarithmic, `tan`, `sign`, `round`, `trunc` and `distance`.

  The decompiler is unchanged, so the new nodes export as generic `UE.Expression(Class="…", …)` calls
  rather than round-tripping to the builtin spelling — the same asymmetry `Fmod` already has.
  `reflect` and `refract` cannot round-trip at all, since they leave behind ordinary arithmetic nodes
  with nothing marking their origin.

- **The editor bridge answers now, and says whether it is alive.** It had an inbound half and
  nothing else: a request produced no reply, no error file and no log line — a malformed one simply
  vanished — and a client's only way to guess whether an editor was running at all was to look for
  `bridge.db` and hope. The bridge now publishes `Bridge/status.json` (protocol, pid, project,
  plugin version, `busy` / `busyAction`, `lastResult`, heartbeat), rewritten every 2 s and **deleted
  on shutdown** so a missing file means "not running" definitively rather than "timed out", and
  answers any request carrying a `requestId` in `Bridge/Responses/<requestId>.json` with `ok`,
  `durationMs`, `message` and this compile's diagnostics. `recompile` with `scope: "file"` is
  answered **when the compile finishes**, not at dispatch, since the file goes through the debounce
  queue — including the case where the source vanished before the window elapsed. `scope: "all"`
  answers immediately as *queued*, because the batch drains across ticks and the outcome is not
  knowable yet. A `ping` action was added. Bad scopes, missing `sourceFile` and unknown actions are
  now error responses instead of silent no-ops.

  Three deliberate compatibility choices, all of which keep the shipped VSCode extension working
  unchanged: a **missing** `protocol` field is read as the current version rather than a mismatch
  (every request the extension sends omits it); a request with **no** `requestId` gets no response,
  as before; and an unreadable request file is now **left for the next poll** instead of deleted,
  because the extension writes requests in place rather than renaming them in, so a half-written
  file is a real state and deleting it threw the request away.

  Two behaviours borrowed from DreamFX's bridge, which had them right: requests are deleted
  **before** dispatch so one that crashes the editor cannot be replayed on every start, and requests
  written while nobody was listening are discarded rather than served late.

- **Parse failures now carry a `DSHnnnn` code, so the message text stops being the contract.**
  Until now the only thing identifying a DreamShader failure was its English wording — which is why
  the generator's message sites carry `I18N-EXEMPT` markers: translate the text and you break the
  tests, the corpus expectations and the diagnose skill that match on it. All 120 parser raise sites
  now name a code instead (`DSH1xxx` path resolution, `DSH2xxx` lexer and syntax, `DSH3xxx` sections
  and declarations, `DSH7xxx` properties, parameters and settings), carried on
  `FDreamShaderTextError` alongside the `FText`. `FTextShaderParser::Parse` gains a coded overload
  and keeps the `FText`/`FString` ones, so callers migrate when they have a use for the code.
  `Docs/diagnostics/` gains a page per range, generated from the raise sites by
  `.skill/gen-diagnostics.ps1` with the Cause/Fix prose written by hand and preserved across
  regenerations; `-Check` gates it. Nothing on the wire changed —
  `FDreamShaderDiagnosticRecord::Code` and the `"code"` field in `diagnostics.json` already existed.
- **The editor UI and the diagnostics pipeline speak your language; the wire format does not.**
  Editor-facing text — the *DreamShader Gen* page, the settings section, slow-task progress, parser
  and decompiler diagnostics — moved from `FString` literals to `LOCTEXT`/`NSLOCTEXT`, and the
  diagnostic records that carry it (`FDreamShaderCompileResult::Message`,
  `FDreamShaderDiagnosticRecord::Message`/`Detail`, `FTextShaderParser::Parse`) are `FText`.
  Simplified Chinese ships with it: `Content/Localization/DreamShader/zh-Hans/DreamShader.locres`,
  loaded through the `LocalizationTargets` entry in `DreamShader.uplugin` with an `Editor` loading
  policy. `FString` overloads are kept alongside every converted signature, so nothing outside the
  plugin has to move at once. Thanks to [@youli42](https://github.com/youli42) — PR
  [#24](https://github.com/TypeDreamMoon/DreamShader/pull/24).
- **`diagnostics.json`, `diagnostics/*.json`, `bridge.db` and the preview WebSocket stay English in
  every editor culture.** The VSCode and Rider extensions parse those, so a translated editor must
  not change a byte of them. `FTextInspector::GetSourceString` is only half an answer: it hands back
  the source string for a plain `LOCTEXT`, but for an `FText::Format` result it returns the
  *localized* substituted display, so one message site adopting `FText::Format` would have leaked
  translated text onto the wire. `ToInvariantWireString` (`DreamShaderTextWireUtils.h`) instead
  replays an `FText`'s historic format data — the source pattern, every argument rendered in the
  invariant culture, nested formats recursively, number grouping off so `12345` never becomes
  `12,345` — and every JSON/SQLite/WebSocket write goes through it.
  `DreamShader.Lang.Diagnostics.TextWireUtils` asserts the output is identical under `en-US` and
  `zh-Hans`.
- **`Tools/Localization/localization_lint.ps1`** — checks `LOCTEXT_NAMESPACE` define/undef pairing,
  rejects it in headers, and flags literals that gather cannot see (`FText::FromString(TEXT(...))`,
  `FString::Printf(TEXT(...))`) with an `I18N-EXEMPT` escape for text that is deliberately not
  display text. `-EmitBaseline` writes `Tools/Localization/BASELINE.md`, whose gather count (342)
  is the regression check.

- **Graph layout runs on in-memory materials.** Interactive compiles are memory-only, and the
  placement pass used to be skipped for them outright — so the graph you saw after a save was not a
  badly laid out graph, it was an *unlaid out* one: the tall single column of construction
  coordinates, wires strung across it. Layout now runs there too, so a save shows what the
  generated asset will look like. *Project Settings ▸ DreamPlugin ▸ Dream Shader ▸ Compiler ▸ **Lay
  Out In-Memory Graphs*** (`bLayoutInMemoryGraphs`, default on) turns it back off. The in-memory
  path runs the pass quiet — one slow-task frame per block rather than a formatted progress string
  per node, which at these sizes costs more than the placement.

- **Plugin source roots.** Every enabled plugin that ships a `DShader` folder now contributes its
  own source root, so a plugin can carry the `.dsm`/`.dsf`/`.dsh` files that build its materials
  instead of parking them in the project's tree. `Root="Plugin.<Name>"` has been able to *write*
  assets into a plugin since `1.2.0`; the source half was missing. Discovery, the dependency graph
  and generate-all pick plugin roots up with no further configuration.
- *Project Settings ▸ DreamPlugin ▸ Dream Shader ▸ Paths ▸ **Scan Plugin Source Directories***
  (`bScanPluginSourceDirectories`, default on) turns the plugin scan off.
- **A plugin-root file defaults to its own plugin's mount point.** A `.dsm` under
  `Plugins/MoonToon/DShader` with no `Root=` attribute now generates into `/MoonToon`, not `/Game` —
  source and asset stay in the plugin that ships them. Only an absent or whitespace-only `Root` is
  defaulted, so `Root="/"` opts back into `/Game`, and the default is applied per block. Skipped
  with a `Warning` when the plugin cannot host content, in which case the block falls back to
  `/Game` as before. Applied at generation, at the *DreamShader Gen* page's target column and at the
  preview renderer alike, so all three name the same asset.
- The source-directory watcher registers one watch per root, so *Auto Compile On Save* fires for a
  plugin's sources the same way it does for the project's.
- `DreamShader.code-workspace` lists one `folders` entry per root — the project as `"."`, then
  `Plugin: <Name>` for each plugin root, relative to the workspace file (absolute when the root is
  on another drive). The file stays at `<SourceDirectory>/DreamShader.code-workspace`, and the
  project folder keeps its name and `"."` path, so VSCode's per-folder settings survive.
- The *DreamShader Gen* page labels a plugin-root file with its root name in the row subtitle, and
  the search box matches root names — typing a plugin's name filters to everything it ships.

- **`.skill/build-plugin.ps1`** — `RunUAT BuildPlugin` across a list of engine roots, one `PASS` /
  `FAIL` line each, exit code = the number that failed. Every engine builds into its own `-Package`
  directory, so the runs share no state and the plugin's `Binaries/` and `Intermediate/` are left
  alone. This is what caught the five ungated newer-engine APIs below; an editor build against one
  engine cannot, and neither can any compile-time check, because one of the five is a link error.

### Changed

- **The *DreamShader Gen* page reads diagnostics from the bridge, not from `diagnostics.json`.** The
  page used to re-parse the file the bridge had just written in order to colour its rows; it now
  asks the bridge for the records it already holds. One consequence worth knowing: those records
  live for the editor session, so the page no longer shows errors left over from a *previous*
  session before you compile again. Everything produced in the current session — including the
  startup and auto-compile passes — shows exactly as before.

- **Automatic layout places nodes at their real size.** Every node used to be assumed `320 × 150`
  and spaced on a fixed `420 × 220` grid. Nothing that draws taller than 220 fitted — a
  `TextureSample`'s preview thumbnail alone is 106, a `Custom` node grows a row per pin — so those
  nodes overlapped their neighbours and pushed out through the comment box that was meant to
  contain them. Sizes are now estimated from what the node widget actually assembles (title bar,
  one row per pin, the expression preview when `ShouldShowPreview()`), and columns, rows, comment
  boxes and the output-usage column are all measured against that. Nodes are right-aligned within
  their column so a column's outputs line up.
- **Long edges get lanes, and chains come out straight.** An edge spanning several ranks now
  reserves a dummy slot in each column it crosses. Crossing reduction only ever compares neighbours
  one rank apart, so without lanes it could not see those edges at all — which is what let a graph
  read as a ball of wire even though each column, taken on its own, was tidy. Placement then runs
  four straightening passes, each pulling a node toward its neighbours' average centre and
  repairing the column with an isotonic regression: the closest set of centres that still keeps the
  column's order and its gaps. A chain lands on one horizontal line instead of a staircase.
- **Blocks pack into columns instead of one stack.** A material with several connected outputs used
  to become a ribbon tens of thousands of units tall, legible only fully zoomed out. Blocks are now
  laid out around their own origins and packed into columns against a height budget of
  `max(2400, sqrt(totalArea / 1.6))`, which keeps the finished graph roughly landscape whatever the
  block count. Too few blocks to fill a column reproduces the old top-to-bottom stack. Comment
  boxes are created after packing, so a box can no longer be left behind by the nodes it wraps.
- `DreamShader.Gen.Layout.NoOverlap` covers the three above: it generates a four-output material and
  asserts no two placed nodes overlap and no node hangs out of its comment box, measuring each node
  with the same estimate the placement used.
- **Imports never cross roots.** A file resolves its imports against its own root and that root's
  `Packages` folder only. Two plugins shipping the same relative path can no longer shadow one
  another, and disabling a plugin cannot silently change what another root's import means. Files
  under the project root — every file that existed before this release — resolve exactly as they
  did. A file outside every root (a test fixture, a commandlet `-Source` pointing elsewhere) still
  falls back to the project root.
- VirtualFunction sync skips files under a plugin root. Only the project root is writable: a plugin
  ships its definitions as authored, and the editor no longer rewrites them.
- A plugin `DShader` folder that overlaps an existing root — which happens when *Source Directory*
  is pointed at a plugin folder or at something containing one — is ignored with a warning, rather
  than handing the same file to two owners.

### Fixed

- **The plugin builds again on UE 5.5 and 5.6.** Five UE 5.7 APIs had been used without a gate, so
  the plugin compiled only on the engine it was written against. All five now route through
  `DreamShaderVersionCompat.h` like everything else version-dependent:
  - `Materials/MaterialParameters.h` is 5.7 and later; `MaterialTypes.h` declares
    `FMaterialParameterInfo` before it, and is a deprecation stub after.
  - `UMaterialExpression::ShouldShowPreview()` is 5.7; the layout pass falls back to
    `!bHidePreviewWindow && !bCollapsed`, which is what 5.7 composed it from — same answer, no
    behaviour change.
  - `UMaterialExpressionScalarParameter::ControlType` / `Enumeration` / `EnumerationIndex` are 5.7.
    The decompiler exports them only there; below 5.7 there is no such property to read or write.
  - `UMaterialExpressionCustomOutput::GetInputValueType` is 5.6, and the decompiler was calling it
    directly instead of through the shim the generator already had for exactly this.
  - Six engine expression classes — `SceneDepth`, `SceneColor`, `ObjectRadius`, `ObjectBounds`,
    `PerInstanceRandom`, `PerInstanceFadeAmount` — are `UCLASS()` with no export macro, and before
    5.6 their `StaticClass()` does not resolve from a plugin at all. This one is a `LNK2019`, not a
    compile error: it passes every compile-time check and only a full `RunUAT BuildPlugin` sees it.
    Below 5.6 the class is looked up by script path instead, so the `UE.*` builtins behave the same;
    they are dropped from the builtin table only if that lookup fails.

- `DreamShaderMaterialGenerator.cpp` did not include `UObject/Package.h` despite calling
  `GetPackage()->SetDirtyFlag()`, `HasAnyPackageFlags()` and deducing `FindObject`/`NewObject`
  against a `GetTransientPackage()` outer. Same shape as the `Engine/EngineTypes.h` omission below:
  unity builds pulled `UPackage` in through a neighbouring translation unit, so it only failed —
  with `error C2027` — under the adaptive non-unity compile UBT gives whatever file you are editing.
- `DreamShaderMaterialGeneratorPrivate.h` did not include `Engine/EngineTypes.h` despite declaring
  functions that take `EBlendMode` and `EMaterialShadingModel`. Unity builds pulled the enums in
  through a neighbouring translation unit; any non-unity compile of a file including it — which is
  what UBT's adaptive non-unity does to whatever you are currently editing — failed with
  `error C2061`.

- **Root-qualified imports** — `import "Plugin.MoonToon:Shared/Toon.dsh";` — the one way to cross a
  root deliberately. The qualifier is `Project`, `Plugin.<Name>` or `Plugins.<Name>` (`/` spells the
  same as `.`), matched case-insensitively, using the vocabulary `Root=` already has. A qualified
  specifier tries only the target root's source and packages directories, both containment-checked;
  the importing file's own root is not consulted.

  The `:` is load-bearing: `Plugin.MoonToon/Shared/Common.dsh` could not be told apart from a
  relative path through a folder of that name, which would put the resolver back to guessing by scan
  order. Text before a `:` that does not match a qualifier shape is not treated as one, so
  `import "C:/Shared/Common.dsh"` keeps failing exactly as it did.

  New diagnostic for a qualifier that parses but names no live root:
  `DreamShader import '{Specifier}' referenced from '{Path}' names source root '{Qualifier}', which
  is not a DreamShader source root.`

### Known gaps

Follow-up work, not regressions:

- The root list is cached and only rebuilt when the *Source Directory* setting or the scan toggle
  changes, or when *DreamShader Gen ▸ Refresh* is pressed — which is what picks up a `DShader`
  folder you just created, or a plugin mounted mid-session. The **watcher** is still registered once
  at startup, so *Auto Compile On Save* for a root that appeared mid-session starts working on the
  next editor start.

- **The `zh-Hans` locres is a hand-gathered snapshot with no gather config behind it.** There is no
  `Config/Localization/DreamShader.ini`, so the Localization Dashboard cannot re-gather or recompile
  the target — a new `LOCTEXT` will simply fall back to English until someone regenerates the
  `.locres` by hand. `Tools/Localization/BASELINE.md` is what catches the drift in the meantime:
  its count moving means the translation is behind. Wiring up a gather config, and a CI step that
  runs it, is the fix.
- **Only the parser raises `DSHnnnn` codes so far; the generator does not.** `Docs/diagnostics/`
  covers 112 codes, but `Docs/diagnostics/index.md` remains the authoritative catalogue of all 659
  messages until the generator's ~561 sites are tagged too — they still report through
  `FString& OutError` with no code, and reach the store as the generic `generate-error`. The recipe
  is settled and mechanical (tag by message key, `FailWith` as a statement, `WrapError` to keep the
  inner code), but it is roughly four times the volume of the parser and touches 229 signatures.
  `README.md` marks the untagged ranges rather than linking to pages that do not exist yet.
- **The preview renderer's error channel is not localized.** `FDreamShaderPreviewRenderContext`
  reports failures through `FString& OutError`, and those strings reach `preview.json` and the
  preview WebSocket, which must stay English for the VSCode and Rider extensions. Collapsing an
  `FText` into that `FString` would localize the wire, so every one of those sites is deliberately
  an `I18N-EXEMPT` literal. Localizing them means converting the whole error path to `FText` first.

## 1.5.1 - 2026-08-02

Documentation and tooling only. No plugin code changed, so a project on `1.5.0` needs no
migration.

### Added

- `.skill/` — an agent skill set for DreamShaderLang, in the Claude Code `SKILL.md` format:
  `dream-shader-create` (a description becomes a `.dsm` that provably compiles),
  `dream-shader-optimize` (decompiler output becomes a source a human would write),
  `dream-shader-decompile`, `dream-shader-verify` and `dream-shader-diagnose`.
- `.skill/dsc.ps1` — a headless driver around `-run=DreamShader`. It resolves the engine from the
  `.uproject`'s `EngineAssociation`, finds the project by walking up, de-duplicates the doubled
  `LogInit` echo of every `LogDreamShader` line, and classifies each asset the run wrote against
  git. `-CleanNew` then deletes exactly the untracked ones and prunes the emptied folders, so a
  verification run no longer leaves `.uasset` files behind that shadow in-memory generation.
- `.skill/sync-skills.ps1` — publishes the tree into `.claude/skills`, rewriting the relative
  `Docs/` links and the driver path against the destination. `-Check` exits `1` on drift.
- `.skill/reference/dreamshaderlang.md` — the grammar subset an author needs, including the traps
  that only surface at compile time: the 19 reserved math builtins that shadow user code silently,
  the whole-identifier GLSL rewrite inside `Function` bodies, and the absent matrix types.

### Changed

- Both READMEs restructured around the reference manual. The sections that had become abridged
  copies of `Docs/` pages — Properties, Graph, MaterialAttributes, Substrate, Material Layers,
  VirtualFunction, Configuration, Release — now link to the page that owns them, which is also the
  page that gets maintained. The minimal material leads instead of sitting 130 lines down, and
  in-memory generation is stated up front. 459 → 279 lines, and the two languages are kept
  structurally identical.
- Version references across `Docs/` updated to `1.5.1`. `(since 1.5.0)` feature markers are
  unchanged — they record when a feature landed, not what the current version is.

### Fixed

- The release archive now ships `Shaders/`, `README.zh-CN.md` and `.skill/`. Up to `1.5.0` the
  packaging step copied a seven-item allowlist and skipped anything missing **silently**, so an
  archive install had no `Shaders/DreamShaderBuiltins.ush` for the `/Plugin/DreamShader` virtual
  shader directory to resolve against, and `README.md`'s link to the Chinese readme dangled. A
  missing item now also emits a `::warning::` on the run summary instead of vanishing.

## 1.5.0 - 2026-08-02

### Language (DreamShaderLang 1.5)

- Section `=` is now optional: write `Properties { ... }`, `Settings { ... }`, and `Graph { ... }` without the assignment.
- `Properties Group("Name") { ... }` scopes a group onto every parameter it contains; groups nest and compose.
- `Slider(min, max)` shorthand sets a scalar parameter's UI range; asset paths can follow `=` directly and bare quoted paths are accepted.
- Single-output functions can be used as return values (`x = Fn(...)`), and `Graph` builtins now match the `Function` path (`fract`, `mod` / `fmod`).
- Live preview streaming keeps the editor and language-server previews in sync while you type.
- `true` / `false` are graph literals and materialize as `StaticBool` nodes, so an
  `opt StaticBool X = false` input default generates the Preview-pin node Unreal requires (it
  ignores `PreviewValue` for static-bool inputs).
- `StaticBool` resolves as a one-component type at call sites.
- Texture parameter types whose token carries no dimension (`TextureObjectParameter`) take their
  dimension from the assigned default asset, so a `Texture2DArray` / `TextureCube` / `VolumeTexture`
  default is accepted. Explicit tokens (`Texture2D`, `Texture2DArray`, …) still validate strictly.

### Backend — one unified compilation path

- The Graph and (experimental) Instance backends are collapsed into a single **ThinCustom** path: DreamShaderLang compiles to a real node graph on a hidden base `UMaterial`, wrapped by a thin `UDreamShaderMaterialInstance`. The engine compiles and enumerates the material natively, so Substrate, static switches, virtual textures, MaterialAttributes, and cook correctness all come from the real graph.
- Bit-identical SM6 render parity with the previous Graph backend, verified across Unlit, textured, and DefaultLit MaterialAttributes cases.
- The hidden base is a subobject of the instance — one asset, one package, invisible in the Content Browser, with no separate `MB_DreamThinBase_*` sibling and no cross-package parent import to lose at cook.
- `Backend="Instance"` and `DefaultBackend=Instance` are retained as aliases for ThinCustom; a single **Default Compiler Backend** setting replaces the old In-Memory toggle.

### Editor — Material Content Browser

- New **DreamShader Material Content Browser** tab (`Tools > DreamShader`) with two pages: **Project** (browse, filter, and inspect every material / material instance under `/Game`, with the full inheritance chain) and **Dream Shader Gen** (source list, live preview, search, filters, compile-all, and load-time error surfacing).
- Create material instances from any material through a folder picker, and materialize in-memory (preview-only) materials to disk on demand.
- Content Browser context-menu actions and a toggle to show or hide DreamShader's memory-only materials.

### Decompiler

- Faithful round-trip for Substrate materials and renamed graph channels: the exporter now derives channel swizzles from the write mask rather than the channel name, so recompiled materials match the source bit-for-bit.

Decompiling a hand-authored material and generating it back could fail on graph shapes that Unreal
accepts (found on LGUI's `LexUI_ImageAndFont` / `LexUI_RectBlock` / `MF_LexUI_SDF_Font`):

- Switch-style nodes (`StaticSwitch`, `FeatureLevelSwitch`, `QualitySwitch`, `ShadingPathSwitch`,
  `VertexInterpolator`, …) report no output value type, so the "assume float4" fallback oversized
  them and everything downstream. An `AppendVector` fed by a float3 material-function output was
  emitted as `float5(...)`; appends are now clamped to a float4 with a warning if a count still
  disagrees.
- `VertexColor` is emitted as float4 so the alpha pin's swizzle is valid — it used to be typed from
  the RGB pin and produce `.a` on a three-component value.
- An input's own channel mask now replaces the connected pin's mask instead of stacking on it
  (`.rgb.a` no longer appears when a graph wires the RGB pin but masks alpha).
- A `StaticBool` function input keeps the `StaticBool` type token; `bool` declares a scalar pin, so
  the input used to come back as a float and reject every static-bool value passed to it.
- Comment / `#Region` / description text carrying newlines or tabs is escaped, so a multi-line
  comment no longer splits the directive across lines.
- A Custom node's additional outputs are declared on every emission of that node, and reading one no
  longer rewrites the node's own return type. Previously the emission that did not select the extra
  output produced a node without it, and the code body assigning to it failed at shader-compile time
  with "use of undeclared identifier" — long after generation reported success.

### Fixed

- Cook: assets are materialized on the cook director only, and a generation error now fails the cook instead of shipping a stale asset.
- Generation refuses to overwrite assets DreamShader did not generate, and pre-validates graph syntax before clearing the target material.
- Generated-include identity hashes the project-relative source path; stored source paths are project-relative and no longer carry a generated-at timestamp.
- Runtime builds: guarded the editor-only `UEnum::HasMetaData` call so non-editor / Shipping (store) builds compile (#12).
- Bridge: adopted `FCoreDelegates::GetOnPostEngineInit` for UE 5.8, and constrained "Clean Generated Shaders" to `Intermediate` with per-file deletes.

### Compatibility

- Added Unreal Engine `5.8` support. The supported range is now `5.3` through `5.8` (Win64).

## 1.4.1 - 2026-07-01

### Added

- Parameter input pins can be wired from the `Graph` with a call form, e.g. `Mask(Input = ...)` and `Tex(Coordinates = ...)`, for channel/component-mask and texture-sample parameters.
- `Docs/ParameterReference.md`: per-type declaration + metadata reference covering asset slots (`[Prop = Path(...)]`) and input pins for every parameter type.

### Fixed

- Decompiled multi-output Custom nodes emitted both `Output=` and `OutputIndex=` and failed to regenerate; the decompiler now emits a single output selector.
- `DynamicParameter`, `CurveAtlasRowParameter` inline defaults, and the texture-sample parameter family failed to generate or compile; they now produce valid nodes (texture samples seed a default texture).
- Import directives no longer shift diagnostic line/column numbers in multi-file sources.

### Changed

- De-duplicated internal JSON/SQLite editor helpers to remove a unity-build symbol-collision risk.

## 1.4.0 - 2026-06-06

### Compatibility

- Added Unreal Engine `5.3` through `5.7` compatibility coverage.
- Verified single-plugin `RunUAT BuildPlugin` builds for UE `5.3`, `5.4`, `5.5`, `5.6`, and `5.7` on Win64.

## 1.3.9 - 2026-05-29

### Maintenance

- Updated plugin version metadata and documentation references.

## 1.3.8 - 2026-05-25

### Texture Support

- Added `VolumeTexture` property parsing, code generation, and default texture handling.
- Preserved texture object subtypes during code generation so `Texture2D`, `Texture2DArray`, and `VolumeTexture` inputs are passed to generated HLSL with the correct Unreal texture type.

### Plugin Cleanup

- Removed built-in shader library path support from project settings and documentation.

## 1.3.7 - 2026-05-18

### Decompiler

- Added reflected literal property export for generic `UE.Expression(...)` decompilation so unsupported `MaterialExpression` nodes retain more editable state.
- Preserved connected `TextureSampleParameter2D` graph inputs such as UV coordinates by exporting connected sample parameters as graph expressions instead of plain `Properties` declarations.
- Fixed decompiled `MaterialExpressionCustom` imports with dynamic named inputs and custom output type metadata.

### Performance

- Improved import performance for very large decompiled materials by reducing per-node package dirtying, throttling progress text updates, and skipping automatic layout on large generated graphs.

## 1.3.6 - 2026-05-12

### Build Fixes

- Added an explicit `MaterialDomain.h` include to `DreamShaderSettings.h` so projects that include the settings header directly can resolve `EMaterialDomain` reliably.

## 1.3.5 - 2026-05-11

### ShaderFunction Calls

- Added statement-style multi-output `ShaderFunction` and `VirtualFunction` calls in `Graph`, using positional inputs followed by output target variables.

### Dream Shader Function Files

- Added `.dsf` Dream Shader Function files for reusable generated `ShaderFunction` assets.
- Allowed `.dsm` and `.dsf` files to import `.dsf` files so generated functions can be reused across DreamShader sources.
- Added `.dsf` source discovery, dependency tracking, and VSCode workspace file association.

### Decompiler

- Added Content Browser export actions for `UMaterial` -> `.dsm` and `UMaterialFunction` -> `.dsf`.
- Decompiled files are written under `DShader/Decompiled/Materials` or `DShader/Decompiled/Functions` with unique file names.
- Common constants, parameters, arithmetic nodes, swizzles, texture samples, Custom nodes, and MaterialFunction calls are exported to DreamShader graph text; less common reflected nodes fall back to `UE.Expression(...)`.

## 1.3.4 - 2026-05-11

### Output Initializers

- Added support for initialized output declarations such as `vec3 Color = Tint;` inside `Outputs`.
- Allowed `Shader` blocks to use initialized output declarations with an empty `Graph = {}` block.

## 1.3.3 - 2026-05-11

### Graph Swizzles

- Fixed vector property component counts so declared `vec2` / `vec3` properties bind through `RG` / `RGB` instead of always using `RGBA`.
- Fixed non-sequential swizzles such as `.gbr` by generating explicit `ComponentMask` and `AppendVector` nodes.

## 1.3.2 - 2026-05-11

### Material Function Generation

- Preserved generated `ShaderFunction` input and output IDs across regeneration so existing `MaterialFunctionCall` nodes in regular Unreal materials keep their connections.
- Skipped unused generated property nodes in Graph and Custom/HLSL generation paths.
- Improved generated node placement and avoided Unreal's full automatic layout pass for DreamShader-generated material graphs.
- Fixed a crash when regenerating opened material function assets whose expressions were still rooted by the editor.

## 1.3.1 - 2026-05-09

### Function Calls

- Single-output `Function` and `GraphFunction` calls can now be used as value expressions, for example `Color = Texture::Sample2DRGB(BaseTex, UV0);`.
- Multi-output `Function` and `GraphFunction` calls still require explicit out variables, for example `Texture::Sample2D(BaseTex, UV0, Color, Alpha);`.

### Graph Functions

- Added top-level and namespaced `GraphFunction` blocks for reusable HLSL Custom-node logic.
- `GraphFunction` remains HLSL, but `UE.*` calls inside its body are converted into material nodes and passed into the Custom node as generated inputs.
- Added GraphFunction argument validation, recursive call detection, and explicit out-variable writeback.

## 1.3.0 - 2026-05-08

### Shader Layer Functions

- Added top-level `ShaderLayer(Name="...", Root="...")` and `ShaderLayerBlend(Name="...", Root="...")` blocks.
- Generated layer assets now use Unreal's native `UMaterialFunctionMaterialLayer` / `UMaterialFunctionMaterialLayerBlend` classes.
- `MaterialLayer` / `MaterialLayerBlend` remain compatibility aliases and emit warnings; new source should use `ShaderLayer` / `ShaderLayerBlend`.
- `ShaderLayer` / `ShaderLayerBlend` reuse the existing `Properties`, `Inputs`, `Outputs`, `Settings`, and `Graph` sections.
- Added validation that Shader Layer blocks output exactly one `MaterialAttributes` value, and Shader Layer Blend blocks declare at least two `MaterialAttributes` inputs.
- Vector parameter properties now keep their RGBA output available in Graph, so `.a` / `.w` can read alpha and assignments to lower component counts automatically use leading channels.

## 1.2.10 - 2026-05-08

### VSCode MaterialExpression Manifest

- Added editor-side export of reflected `UMaterialExpression` metadata to `Saved/DreamShader/Bridge/material-expressions.json`.
- The manifest is refreshed on editor bridge startup and when opening the DreamShader VSCode workspace.
- Exported metadata includes expression class names, editable reflected properties, expression inputs, output pins, and inferred DreamShader `OutputType` hints.
- Release workflow now downloads the latest `dreamshader-language-support` GitHub Release assets and attaches them to DreamShader releases.

## 1.2.6 - 2026-04-30

### ShaderFunction Properties

- Added `ShaderFunction` `Properties` as material-function-local property nodes.
- Added `const` property declarations for scalar, vector, and texture helper nodes that are not externally adjustable parameters.
- `ShaderFunction` `Inputs` preview defaults can now reference generated `Properties`, including texture object previews such as `opt Texture2D BaseColorTex = Tex;`.

## 1.2.5 - 2026-04-30

### Material Attributes

- Added `MaterialAttributes` as a graph value type for `Shader`, `ShaderFunction`, and `VirtualFunction` signatures.
- Added struct-like member writes such as `Attrs.BaseColor = Color;` and `Attrs.Roughness = Roughness;`.
- Added `Base.MaterialAttributes = Attrs;` output binding support and automatic `Use Material Attributes` enablement on generated materials.
- MaterialAttributes values can be returned from generated or virtual Material Functions and passed through Graph assignments.

## 1.2.4 - 2026-04-30

### Parameter Reflection

- Replaced the documented comma-style metadata suffix with a semicolon-based trailing reflection block for declarations.
- Parameter reflection blocks can now set any reflected `UMaterialExpression` property exposed by the generated parameter node.
- Basic `float` / vector / texture property shorthand declarations use the same reflection path as explicit parameter node declarations.
- Texture sample parameters can now configure reflected properties such as `SamplerType`, `SamplerSource`, `MipValueMode`, `AutomaticViewMipBias`, `ConstCoordinate`, and `ConstMipValue`.

## 1.2.3 - 2026-04-29

### Parameters

- Added declaration metadata `[Group="...", SortPriority=32, Description="..."]` for material `Properties` and function input/output declarations.
- Added explicit Parameter node declarations including `ScalarParameter`, `VectorParameter`, `TextureObjectParameter`, texture sample parameter nodes, `StaticBoolParameter`, and `StaticSwitchParameter`.
- Added `StaticSwitchParameter` graph calls, for example `UseDetail(True=detailColor, False=baseColor)`.
- Added `UE.CollectionParam(Collection=Path(...), Parameter="...")` for Material Parameter Collection reads.

### Function Defaults

- Added `opt` inputs for `ShaderFunction` and `VirtualFunction`.
- Added `default` call arguments for optional material function inputs, preserving Unreal FunctionInput preview defaults.
- Generated `ShaderFunction` assets now write input/output descriptions and sort priorities to FunctionInput / FunctionOutput nodes.
- VirtualFunction copy/create/sync now emits optional inputs, preview defaults, and pin metadata when available.

## 1.2.2 - 2026-04-29

### VirtualFunction Workflow

- `CreateVirtualFunction` now reuses the existing declaration for the selected Material Function instead of creating duplicate `.dsh` files.
- When a matching declaration already exists, the Material Function `DreamShader` menu shows `OpenVirtualFunction` and `Copy Virtual Function Reference` instead of the create/copy-definition actions.
- `OpenVirtualFunction` opens the existing declaration in VSCode and jumps to the declaration location when possible.
- Added startup validation and refresh for `VirtualFunction` declarations under `DShader`, reporting missing source `UMaterialFunction` assets and updating changed signatures.

### Import Compatibility

- `import "File.dsh"` now works with or without a trailing semicolon in the Unreal generator import pass.

## 1.2.1 - 2026-04-29

### Editor Workflow

- Replaced the single Material Function toolbar action with a `DreamShader` dropdown menu.
- Added `CopyVirtualFunction`, `CreateVirtualFunction`, and `CopyVirtualFunctionCall` actions to the Material Function editor toolbar and Material Function asset context menu.
- `CreateVirtualFunction` writes a `.dsh` declaration file under the configured `DShader/VirtualFunctions` directory and opens it in the default external editor.
- `CopyVirtualFunctionCall` copies a ready-to-paste Graph call using the generated input names and first output.
- Added `Open Dream Shader Workspace (VSCode)` to the editor Tools menu and DreamShader toolbar section. It writes `DShader/DreamShader.code-workspace`, opens it in VSCode when available, and falls back to the default editor or Notepad.

### Release

- Added a GitHub Actions release workflow that packages the plugin source and publishes a GitHub Release from version tags or manual workflow dispatch.

## 1.2.0 - 2026-04-28

### VirtualFunction

- Added `VirtualFunction(Name="...")` declarations for existing Unreal `UMaterialFunction` assets.
- `VirtualFunction` calls can be used from `Graph` like `ShaderFunction` calls, without generating or overwriting the referenced asset.
- `Options.Asset` supports `Path(Game, "...")`, `Path(Engine, "...")`, `Path(Plugin.PluginName, "...")` / `Path(Plugins.PluginName, "...")`, and full Unreal object paths.
- Added Material Function context-menu and Material Editor toolbar actions that copy a complete `VirtualFunction` declaration with inputs, outputs, and options.

### Asset Roots

- Kept `Root="Plugin.PluginName"` mapped to the project plugin content root, physically saving generated assets under `[Project]/Plugins/PluginName/Content`.
- `Plugins.PluginName` and `Plugins/PluginName` remain compatibility spellings.

### Tooling

- Updated the VSCode extension language service for `VirtualFunction`, plugin path completion inside `Path(Plugins.)`, snippets, hover text, signatures, and diagnostics.
- Updated plugin documentation for DreamShader `1.2.0`.
