# Project settings

> [DreamShader](../index.md) » [Settings](index.md) » **Project settings**

The project-wide configuration object: seventeen properties under *Project Settings ▸ DreamPlugin ▸
Dream Shader*, persisted to the project's `DefaultEngine.ini` — and, since the
[DreamSource layout](#dreamsource-layout), the source directory under *Project Settings ▸ Dream Source ▸
Shader*, persisted to `DefaultDreamSource.ini`.

| | |
| :-- | :-- |
| Declared in | C++ — `UDreamShaderSettings`, a `UDeveloperSettings` in the `DreamShader` runtime module |
| Kind | project settings object |
| Config file | `<Project>/Config/DefaultEngine.ini`, section `[/Script/DreamShader.DreamShaderSettings]` |

## Location

| Aspect | Value |
| :-- | :-- |
| Container | `Project` |
| Category | `DreamPlugin` |
| Section | `DreamShader` |
| Section title | **Dream Shader** |
| Section description | **Dream Shader Settings** |

The panel is at *Project Settings ▸ DreamPlugin ▸ Dream Shader* — **not** under *Plugins*. Edits made
in the panel, and the toggles the editor exposes elsewhere, are written straight back to
`DefaultEngine.ini`.

## Settings

Every configurable property, grouped by the category it appears under in the panel.

| Category | UI name | Config property | Type | Default | Effect |
| :-- | :-- | :-- | :-- | :-- | :-- |
| Mappings | Shading Model Mappings | `ShadingModelMappings` | `TMap<FString, EMaterialShadingModel>` | *empty* | Extra or overriding spellings for the `ShadingModel` setting value. Scanned before the built-in table. |
| Mappings | Blend Mode Mappings | `BlendModeMappings` | `TMap<FString, EBlendMode>` | *empty* | Extra or overriding spellings for `BlendMode` / `RenderType`. |
| Mappings | Material Domain Mappings | `MaterialDomainMappings` | `TMap<FString, EMaterialDomain>` | *empty* | Extra or overriding spellings for `MaterialDomain` / `Domain`. |
| Paths | Source Directory (Deprecated) | `SourceDirectory` | `FDirectoryPath` | *empty* | **Deprecated** — set *Dream Source ▸ Shader ▸ Source Directory* instead. Still read while that one is left at its default, unless it holds the old default `DShader`; see [DreamSource layout](#dreamsource-layout). |
| Paths | Generated Shader Directory | `GeneratedShaderDirectory` | `FDirectoryPath` | `Intermediate/DreamSource/Shader/GeneratedShaders` | Where the generated `.ush` include is written and the virtual shader directory is mapped. Must stay under `Intermediate/`. Empty — or the pre-DreamSource default `Intermediate/DreamShader/GeneratedShaders` — falls back to the default. |
| Paths | **Scan Plugin Source Directories** | `bScanPluginSourceDirectories` | `bool` | `true` | When on, every enabled plugin that has a `DreamSource/Shader` folder (or a legacy `DShader` folder) contributes a source root of its own. Off leaves the project's source directory as the only root. |
| Compiler | **Preprocessor Defines** *(since 1.9.0)* | `PreprocessorDefines` | `TMap<FString, FString>` | *empty* | Names visible to [`#if`](../language/preprocessor.md) in every source the project compiles. Keys are **case-sensitive**; an empty value is a bare marker, true to `#if` and to `defined()`. A key beginning with `DS_` is dropped with a warning — that prefix is reserved for the builtins. Editing the map rebuilds the sources that read a changed name. |
| Compiler | **Default Compiler Backend** | `DefaultBackend` | `EDreamShaderDefaultBackend` | `ThinCustom` | Backend for a source file that does not set `Settings = { Backend = … }`. Changing it rebuilds every source whose build key it changes; one it does not affect is skipped. |
| Compiler | **Graph Layout Style** *(since 2.0.0)* | `GraphLayoutStyle` | `EDreamShaderGraphLayoutStyle` | `Blocks` | What lays a generated graph out: one of the three layouts that read the compiler's IR — `Blocks` (a page of boxes in source order, named reroutes between them; the default), `SourceBands` (one band per source statement) and `Layered` (the whole graph in layers) — or `Classic`, the 1.x layout. See [Graph layout](../generation/graph-layout.md#layout-styles); `dsc dump-layout` draws the three IR styles without building anything. Not part of the build key: a layout moves nodes, not what they compute. A source is therefore re-laid when it is next **rebuilt** -- an unchanged one is skipped as usual, so *Recompile* it (or `compile -Force`) to see an existing graph in the new style. |
| Compiler | **Show Ephemeral Materials** | `bShowEphemeralMaterials` | `bool` | `false` | When off, memory-only DreamShader instances report themselves as non-assets and disappear from the Content Browser, asset-registry enumeration and save pickers. Applies to the `ThinCustom` backend only: a `Graph` material is a plain `UMaterial` with no Ephemeral state and is always visible. Read live, on every query. |
| Compiler | Auto Compile On Save | `bAutoCompileOnSave` | `bool` | `true` | When off, the source-directory watcher ignores file changes entirely. |
| Compiler | Save Debounce Seconds | `SaveDebounceSeconds` | `float` | `0.25` | Quiet period after a file change before compiling. Clamped to `[0.05, 10.0]`; the slider stops at `2.0`. Falls back to `0.25` when the settings object is unavailable. |
| Compiler | Verbose Logs | `bVerboseLogs` | `bool` | `false` | Adds `Display`-level logging of the dependent-file compile queue. |
| Decompiler | Export Decompiled Layout | `bExportDecompiledLayout` | `bool` | `true` | When on, a decompiled source keeps the node positions: a legacy `.dsm` carries a `Layout = { … }` section, and a `.dss` from the 2.0 decompiler `#pragma layout` lines *(since 2.0.0)*. |
| Editor | Open In New Window | `bOpenInNewWindow` | `bool` | `true` | When off, the VSCode launch command gets `--reuse-window`. |
| Editor | **Material Instance Subfolder** | `InstanceSubfolder` | `FString` | `Instances` | Subfolder, relative to the parent material's folder, where the Material Content Browser creates new instances. Empty creates them alongside the parent. The asset is named `MI_<ParentName>`, uniquified. |
| Editor | **Enable DreamMCP Endpoint** *(after 2.2.0)* | `bEnableDreamMCPEndpoint` | `bool` | `true` | When on, the editor serves the [DreamMCP endpoint](../tools/dreammcp.md) on `127.0.0.1` only, behind a token. Off keeps the editor from listening at all; `-NoDreamMCP` does the same for one session. Read once, when the editor starts. A host a DreamMCP server starts (`-DreamMCPHost`) is not affected. |
| Editor | **Sync Source References On Asset Rename** *(since 1.9.0)* | `bSyncSourceReferencesOnAssetRename` | `bool` | `true` | When on, renaming or moving an asset rewrites the `.dsm` / `.dsf` / `.dsh` files that reference it, backing each one up to `<file>.bak` first. Project sources only — plugin roots are never touched. See [Asset rename sync](../tools/asset-rename-sync.md). Read live, so turning it off takes effect on the next rename. |

Rows in **bold** carry an explicit `DisplayName`; the others show the name Unreal derives from the
property identifier, which drops a leading `b` from booleans.

### Enumerators of `EDreamShaderDefaultBackend`

| Enumerator | Meaning |
| :-- | :-- |
| `Graph` | Build a visible `UMaterial` node graph per material. |
| `Instance` | **Deprecated** alias for `ThinCustom` *(since 1.5.0)*. |
| `ThinCustom` | Build the graph on a hidden per-material base and emit a lightweight material instance of it. **The default.** |

Full behaviour, including how a per-file `Backend` setting overrides this, is on
[Backend](backend.md#precedence).

## Verbatim tooltips

*Scan Plugin Source Directories*:

> When enabled, every enabled plugin that ships a DreamSource/Shader folder (or the deprecated DShader)
> contributes its own source root, so a plugin can carry the .dss/.dsf/.dsh files that build its materials. Plugin roots are discovered
> and compiled but never rewritten by the editor -- only the project's own source directory is
> writable. Imports never cross roots: a file resolves its imports against its own root and that
> root's Packages folder.

*Default Compiler Backend*:

> How DreamShader materializes a source file that does not specify `Settings = { Backend = "..." }`.
> ThinCustom (the default) builds the material graph on a hidden per-material base and emits a
> lightweight, Ephemeral material instance of it -- full feature surface, no visible per-material
> asset. Graph builds a visible UMaterial node graph. Instance is a deprecated alias for ThinCustom.

*Show Ephemeral Materials*:

> Applies to the ThinCustom/Instance backend only -- it is the only one with an Ephemeral state,
> which it hides via UDreamShaderMaterialInstance::IsAsset. When enabled, Ephemeral materials appear
> in the Content Browser like unsaved assets. Disabled by default: the source files are the intended
> authoring surface, and hiding the materials also prevents accidental Save actions from
> materializing them to disk. Graph-backend materials are plain UMaterials with no way to opt out of
> asset enumeration, so they are always visible and this setting does not affect them.

*Material Instance Subfolder*:

> Subfolder, relative to the parent material's folder, where the Material Content Browser creates
> new material instances. Leave empty to create them alongside the parent.

*Sync Source References On Asset Rename*:

> When enabled, renaming or moving an asset in the editor rewrites the .dsm/.dsf/.dsh files that
> reference it, so a source keeps naming the asset rather than the path it used to have. Only files
> under the project source directory are rewritten -- plugin source roots are never touched -- and
> each file is copied to a .bak next to it before it is written. Batched renames such as Fix Up
> Redirectors are coalesced into a single pass. Deleting an asset is not covered: a deletion has no
> new path to write, and the compile error it produces is the correct outcome. Turn this off if you
> would rather the plugin never edited your source files on its own.

*Preprocessor Defines*:

> Preprocessor defines every .dsm/.dsf/.dsh source compiles with -- what its #if / #elif conditions
> read. The name answers defined(); a value that parses as an integer compares as a number, anything
> else as a string; an empty value still counts as defined; a name absent from this table evaluates to
> 0, as in C. Conditions are evaluated at GENERATION time and the losing branch is cut before the
> parser sees it, so a condition can select a Domain, a ShadingModel or a whole Outputs block -- none
> of which a StaticSwitch can reach, because they describe what the material IS rather than what it
> computes. Editing this table rebuilds only the generated assets whose sources actually read a name
> that changed. Names are case-sensitive and must match [A-Za-z_][A-Za-z0-9_]*. The DS_ prefix is
> reserved for the read-only builtins; an entry using it is dropped with a log warning rather than
> failing the compile, since a settings mistake has no source line to report against.

The builtin names this tooltip alludes to are `DS_ENGINE_MAJOR`, `DS_ENGINE_MINOR`,
`DS_ENGINE_PATCH`, `DS_PLATFORM`, `DS_PLUGIN_VERSION` and `DS_SUBSTRATE`; they are listed out in
[the preprocessor page](../language/preprocessor.md). The tooltip names them only by their prefix
because UHT caps a metadata string at 1024 characters, and spelling all six out went over it.

## The mapping maps

The three `Mappings` entries extend the value spellings accepted by the three enum settings. They are
**empty by default**: the built-in alias tables are rebuilt on demand during resolution and are never
materialized into these maps, so an empty panel does not mean "no aliases".

| Behaviour | Detail |
| :-- | :-- |
| Precedence | the project map is scanned first; the first normalized-key match returns immediately |
| Shadowing | an entry whose key normalizes to a built-in alias replaces it |
| Disabling | an entry mapped to `MSM_MAX` / `BLEND_MAX` / `MD_MAX` makes that spelling fail to resolve, and does not fall through to the built-in |
| Key matching | trimmed, lowercased, and stripped of spaces, `_` and `-` |
| Ambiguity | two entries whose keys normalize identically are resolved in unspecified order |

The complete built-in tables are on [Material enums](material-enums.md).

## Other places these settings are surfaced

| Setting | Also reachable from |
| :-- | :-- |
| `bShowEphemeralMaterials` | *Tools ▸ DreamShader ▸ Show Ephemeral Materials*, and the Project page of the [Material Content Browser](../tools/material-browser.md). Both write the ini and re-broadcast asset creation/removal for every memory-only instance. |
| `DefaultBackend`, the three mapping maps, `PreprocessorDefines` | Changing one in the panel rebuilds the project's sources at once and logs `DreamShader setting '{Setting}' changed; regenerating all source files.` Each of them is part of the build key, so a source the change does not affect is skipped. A notification follows when persisted generated assets shadow the result. |
| `SourceDirectory`, `GeneratedShaderDirectory` | Consumed by the module's directory helpers; see [DreamSource layout](#dreamsource-layout), [Generated HLSL](../generation/generated-hlsl.md) and [Packages](../tools/packages.md). |
| `bSyncSourceReferencesOnAssetRename` | Read on every asset rename by the [asset rename sync service](../tools/asset-rename-sync.md), and again when the coalesced batch is flushed. There is no menu entry for it. |
| `PreprocessorDefines` | One of five tiers that make up the define table a compile sees, and the lowest-precedence one that a person edits. C++ registration and providers outrank it, and `-Define=` on the [commandlet](../tools/commandlet.md) outranks those; only the builtin `DS_` names outrank everything. See [Preprocessor ▸ Where defines come from](../language/preprocessor.md#where-defines-come-from). |

## Notes

- The class is `Config=Engine, DefaultConfig`, so values live in the **project's**
  `Config/DefaultEngine.ini`, not in a per-user file. They are shared by everyone who checks the
  project out.
- There is **no persistence on/off toggle**. A ThinCustom product is Ephemeral — source files are
  the authoring surface — and materialization to disk happens at cook, through the
  [commandlet](../tools/commandlet.md), or through an explicit action. *Default Compiler Backend*
  replaced the old In-Memory toggle in 1.5.0. **Removed in `2.0.0`:** *Lay Out In-Memory Graphs*
  (`bLayoutInMemoryGraphs`). Graph layout now always runs; only the large-graph performance guard
  can skip it. The *Show Ephemeral Materials* key was `bShowInMemoryMaterialsInContentBrowser`
  before `2.0.0` and is migrated on load.
- `GeneratedShaderDirectory` is only consulted while the virtual shader directory is unmapped. If a
  mapping already exists for this project, **the existing mapping wins over the setting** until the
  editor restarts.
- The built-in shader library path setting was **removed in 1.3.8**; no replacement exists.
- The C++ surface of this object — the three `TryResolve*` methods, `NormalizeMappingKey` and the
  three `BuildDefault*Mappings` helpers — is documented in [Settings API](../api/settings.md).

## Example

`<Project>/Config/DefaultEngine.ini`, showing every scalar property at its default value (the deprecated
`SourceDirectory` is left out — its default is empty):

```ini
[/Script/DreamShader.DreamShaderSettings]
GeneratedShaderDirectory=(Path="Intermediate/DreamSource/Shader/GeneratedShaders")
DefaultBackend=ThinCustom
bShowEphemeralMaterials=False
bAutoCompileOnSave=True
SaveDebounceSeconds=0.250000
bVerboseLogs=False
bExportDecompiledLayout=True
bOpenInNewWindow=True
InstanceSubfolder=Instances
bSyncSourceReferencesOnAssetRename=True
```

The ini keys are the raw C++ identifiers, including the `b` prefix on booleans — `bAutoCompileOnSave`,
not `AutoCompileOnSave`. The three mapping maps and *Preprocessor Defines* are container properties;
edit them in the Project Settings panel and let the editor write them back. A hand-written entry uses
the `+Key=((…))` form:

```ini
+PreprocessorDefines=(("MOONTOON_LEGACY_TOON", "1"))
```

## DreamSource layout

Every Dream plugin keeps its text sources under one project folder, `DreamSource/`, and the data it
rebuilds by itself under `Intermediate/DreamSource/`. For DreamShader that means:

| What | Path | Before the DreamSource layout |
| :-- | :-- | :-- |
| Project sources | `<Project>/DreamSource/Shader/` (configurable) | `<Project>/DShader/` |
| `Packages/`, `.dreampass/`, `dreamshader.lock.json`, `DreamShader.code-workspace` | inside the project source directory | inside `DShader/` |
| A plugin's sources | `<Plugin>/DreamSource/Shader/` (not configurable) | `<Plugin>/DShader/` |
| Generated `.ush` includes | `<Project>/Intermediate/DreamSource/Shader/GeneratedShaders/` | `<Project>/Intermediate/DreamShader/GeneratedShaders/` |
| Diagnostics, manifests, symbol index for editor extensions | `<Project>/Intermediate/DreamSource/shader.db` ([Bridge](../tools/bridge.md#shaderdb)) | `Saved/DreamShader/Bridge/*.json`, `bridge.db`, `Saved/DreamShader/Index/` |
| Bridge request files, `status.json`, `owner.lock` | `<Project>/Intermediate/DreamSource/Shader/Bridge/` | `<Project>/Saved/DreamShader/Bridge/` |
| One-shot preview PNGs | `<Project>/Intermediate/DreamSource/Shader/Preview/` | `<Project>/Saved/DreamShader/Bridge/Preview/` |

`Saved/DreamShader/` keeps the output of explicit commands — migration backups (`Migrated/`),
`dump-graph`, `dump-ir` and `dump-layout` trees, package installs — which the layout does not move.

### The setting

*Project Settings ▸ Dream Source ▸ Shader ▸ Source Directory* — `UDreamShaderSourceSettings`, in
`Config/DefaultDreamSource.ini` ([API](../api/settings.md#udreamshadersourcesettings)):

```ini
[/Script/DreamShader.DreamShaderSourceSettings]
SourceDirectory=(Path="DreamSource/Shader")
```

The path is relative to the project directory; an empty or absolute value reads as the default. A
change takes effect **after an editor restart** — the Custom Pass shader directory mapping
(`/DreamPassUser`) and the source watchers are made at startup.

### Which directory is used

The **configured** directory is the `DefaultDreamSource.ini` value unless it is left at
`DreamSource/Shader`; then the deprecated `DefaultEngine.ini` key
`[/Script/DreamShader.DreamShaderSettings] SourceDirectory`, unless that is empty, absolute or the old
default `DShader` (every `DefaultEngine.ini` that ever saved the settings spells `DShader` out, so it is
not read as a choice); then `DreamSource/Shader`. Then:

| Configured directory exists | `<Project>/DShader` exists | Used | Logged |
| :-- | :-- | :-- | :-- |
| yes | no | the configured one | — |
| yes | yes | the configured one; `DShader` is **ignored** | warning: merge what `DShader` still holds, then delete it |
| no | yes | `DShader` (legacy) | warning: deprecated, move it |
| no | no | the configured one, created at startup | — |

The answer is decided once per configured value, so a directory that appears mid-session does not
move the project's sources. A value read from the deprecated key is logged too. A plugin uses
`<Plugin>/DreamSource/Shader` when it exists and otherwise a `<Plugin>/DShader`, which is logged as
deprecated; a plugin never has both roots.

### Migrating from `DShader`

While the project still uses `DShader/`, or ignores one beside the new folder, the editor that owns the
[bridge](../tools/bridge.md#one-editor-owns-the-bridge) shows a notification once the engine has
loaded — not in a commandlet, an automation run or an unattended editor. The Output Log says the same
in every process.

| Button | Effect |
| :-- | :-- |
| **Migrate** *(only when `DShader` is in use)* | Moves `DShader/` to the configured directory (copy-then-delete when a move fails), rebases the relative `folders` paths of `DreamShader.code-workspace` that lead outside the moved folder (a folder inside it moved along and keeps its path; a workspace file with comments is left as it is, and the Output Log says so), and deletes `Saved/DreamShader/Bridge/`, `Saved/DreamShader/Index/` and `Intermediate/DreamShader/` (the last one kept when *Generated Shader Directory* still points inside it). Refuses when the configured directory already exists — merge by hand. Ends with a **Restart Now** / **Later** notification: until the restart, new sources and the workspace file are written to the new folder, but the watchers and Custom Pass includes still follow the old one. Close VS Code windows that have files in `DShader/` open first. |
| **Don't show again** | Sets `[DreamSource] bHideShaderMigrationNotice=True` in this machine's `EditorPerProjectUserSettings.ini`. The Output Log still says it. |
| **Later** | Closes the notification until the next start. |

To migrate by hand: close the editor, move `DShader/` to `DreamSource/Shader/` (with `git mv` to keep
history), update the plugin's own `DShader/` folders the same way, and delete `Saved/DreamShader/Bridge/`,
`Saved/DreamShader/Index/` and `Intermediate/DreamShader/`. See also
[Source control](../generation/source-control.md).

Either way, every asset generated from a source inside the project directory is rebuilt once after the
move: its metadata spells the source path relative to the project directory
([where the metadata lives](../generation/caching.md#where-the-metadata-lives)), and that path changed.
Commit the rebuilt assets together with the move. A source spelled by root (`Plugin.X:` or `Game:`,
outside the project directory) keeps its spelling and is not rebuilt.

The [VS Code extension](../tools/vscode.md) (2.3.0+) does the same from the command palette:
**DreamShader: Migrate to DreamSource**. It refuses while the Unreal editor is running or when the
target already exists.

## DreamShader Custom Pass

A second settings object sits beside this one: `UDreamPassSettings`, in the `DreamShaderPass` runtime
module, at *Project Settings ▸ DreamPlugin ▸ DreamShader Custom Pass*. It is saved to the same
`DefaultEngine.ini`, section `[/Script/DreamShaderPass.DreamPassSettings]`, and configures the
[Custom Pass runtime](../runtime/index.md). It exists on every engine; below UE 5.8 nothing reads it.

| Category | Config property | Type | Default | Effect |
| :-- | :-- | :-- | :-- | :-- |
| Runtime | `bEnabled` | `bool` | `true` | Off: no pipeline runs anywhere, whatever activates it. `r.DreamPass.Enable 0` does the same for one session. |
| Pipelines | `GlobalPipelines` | array of `FDreamPassGlobalPipeline` — `Pipeline`, `bEnabled`, `Priority`, `Overrides` | empty | Pipelines that apply to every view of every world, at weight 1. Loaded when a world starts, and again when the list is edited. |
| Layers | `LayerNames` | array of `FName`, at most 32 | empty | The pass layers: a `UDreamPassLayerComponent` gives primitives some of them, and a mesh pass's `Filter = Layer(Name)` selects the primitives that have one. The order is the bit order — renaming a layer is safe; moving one re-targets every compiled pipeline that names it until those pipelines are compiled again. |

```ini
[/Script/DreamShaderPass.DreamPassSettings]
bEnabled=True
+GlobalPipelines=(Pipeline="/Game/Effects/CP_Wind.CP_Wind",bEnabled=True,Priority=0.000000)
+LayerNames=Highlight
+LayerNames=XRay
```

## See also

- [Custom Pass runtime](../runtime/index.md) — what `GlobalPipelines` and the layers feed
- [Settings](index.md) — the per-file `Settings` section this page's defaults interact with
- [Preprocessor](../language/preprocessor.md) — what *Preprocessor Defines* feeds, and the four other tiers
- [Backend](backend.md) — how *Default Compiler Backend* is overridden per file
- [Material enums](material-enums.md) — the built-in tables the mapping maps extend
- [Shader settings](material.md) — the reflected `UMaterial` property surface
- [Settings API](../api/settings.md) — `UDreamShaderSettings` in C++
- [Material instance API](../api/material-instance.md) — the `IsAsset()` behaviour driven by the visibility toggle
- [Ephemeral materials](../generation/ephemeral.md) — what "memory-only" means in practice
- [Generated HLSL](../generation/generated-hlsl.md) — what `GeneratedShaderDirectory` receives
- [Material Content Browser](../tools/material-browser.md) — the Project page and the instance factory
- [Decompiler](../tools/decompiler.md) — the layout-export toggle
- [Workspace](../tools/workspace.md) — VSCode launch and the exported settings manifest
- [Bridge](../tools/bridge.md#shaderdb) — `shader.db`, which replaced the bridge's JSON files
- [Asset rename sync](../tools/asset-rename-sync.md) — what *Sync Source References On Asset Rename* switches on
- [Editor integration](../tools/editor-integration.md) — the Tools menu entries
