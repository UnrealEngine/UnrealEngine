# TextureSynthesis

The plugin makes the stylized, lit face albedo of a character head:

1. The caller sets the head mesh as plain arrays. The plugin detects the FNv1 or FNv2 UV layout from the UVs.
2. The plugin bakes ambient occlusion, normals and curvature from the mesh on the GPU, once per head shape.
3. A texture request takes a skin color, a lip color and a character index (0 to 152).
4. The linear skin model synthesizes a 512 x 512 albedo; the GPU stylizes it, paints the lips, reprojects it for
   FNv1 and lights it with a Painter-style layer stack.
5. The result is an 8-bit BGRA sRGB image: 2048 x 1024 for FNv1, 1024 x 1024 for FNv2.

`DESIGN.md` explains every design choice, the measured performance and the open points. Read it before the integration.

## 1. Quick start

The API is the class `FTextureModel` in `TextureModel.h`. Every function returns `bool` and writes the reason of a
failure into `OutError`.

```cpp
#include "TextureModel.h"                // module TextureSynthesis
#include "HeadMeshFromSkeletalMesh.h"    // module TextureSynthesisEditor

using namespace UE::TextureSynthesis;

// 1. Once: load the configuration and the linear model (about 136 MB) from the default model source.
FTextureModel Model;
FString Error;
if (!Model.Load(FString(), Error))
{
    UE_LOGF(LogTemp, Error, "%ls", *Error);
    return;
}

// 2. When the face mesh exists: read its head section from the imported model of LOD 0 and set it.
//    FaceMesh is the character's face skeletal mesh. NAME_None selects the slot head_mesh_shader.
FHeadMesh Head;
if (!MakeHeadMeshFromSkeletalMesh(FaceMesh, NAME_None, Head, Error) || !Model.SetHeadMesh(Head.GetView(), EHeadLayout::Auto, Error))
{
    return;
}
// After a committed sculpt edit: read the mesh again and call Model.UpdateHeadMesh(Head.GetView(), Error).

// 3. The pickers for the UI: 37 slices each, here at 256 x 256, with the Tint value of each slice.
FColorPickerSet SkinPickers;
FColorPickerSet LipPickers;
Model.GetPickerSet(EColorPicker::SkinTone, 256, SkinPickers, Error);
Model.GetPickerSet(EColorPicker::LipColor, 256, LipPickers, Error);

// 4. The colors at the picked positions: slice index, X to the right and Y upward, both 0 to 1.
FSynthesizeParams Params;
Model.GetPickerColor(EColorPicker::SkinTone, /*Slice*/ 18, 0.42, 0.61, Params.SkinColor, Error);
Model.GetPickerColor(EColorPicker::LipColor, /*Slice*/ 18, 0.50, 0.50, Params.LipColor, Error);

// The inverse, for a UI that stores only the color: the slice for the Tint slider and X, Y for the marker.
FPickerPosition SkinPosition;
Model.GetPickerPosition(EColorPicker::SkinTone, Params.SkinColor, SkinPosition, Error);

// 5. The texture request: BGRA8 sRGB pixels of GetTextureSize(). The first request after SetHeadMesh or
//    UpdateHeadMesh also bakes (about 0.1 s).
Params.HFIndex = 94;   // character chr_0095
Params.Resolution = Model.GetTextureSize();
TArray<FColor> Albedo;
Albedo.SetNumUninitialized(Params.Resolution.X * Params.Resolution.Y);
if (!Model.GetTexture(Albedo, Params, Error))
{
    return;
}

// 6. The time of each step of the last request; GetLastBakeTimings() gives the steps of the last bake.
for (const FSynthesisStep& Step : Model.GetLastRequestTimings().Steps)
{
    UE_LOGF(LogTemp, Display, "%ls: CPU %.2f ms, GPU %.2f ms%ls", *Step.Name, Step.CPUSeconds * 1000.0,
        Step.GPUSeconds * 1000.0, Step.bCached ? TEXT(", cached") : TEXT(""));
}
```

The host writes the pixels into its own texture.

**Picker position of a color.** `GetPickerPosition` returns the slice and the X, Y position of a color on a picker, and
the picker color there. It searches every pixel of the 512 slices nearest to the color's Tint (at most 3 slices) for the
smallest byte distance, then for the smallest distance to the center of the color's byte bin, then for the lowest slice,
row and column. Every color that `GetPickerColor` returns is found exactly (`bExact` true). For a color that no slice
holds, the result is the nearest color of those slices with `bExact` false and its `Distance` in levels; it is not always
the nearest color of all slices. Each picker has 37 slices, so that no color is in two slices: the returned slice of a
picker color is the slice it was picked on. Inside a slice, several neighboring positions can hold the same color, so
the X and Y a user picked are not always the ones returned. `DESIGN.md` sections 6.1 and 6.3 have the reasons and the rule.

Every call runs on the game thread, except `Load` of a new object (`TextureModel.h`). `GetTexture` and `BakeHeadMaps` block until their GPU work is
done, the path for tests and commandlets. `FTextureModel::StartTexture` runs the same request, with the bake it needs, on a task whose GPU readbacks are asynchronous; poll
`IsDone` on later ticks and take the image with `FinishTexture` (`DESIGN.md` section 16):

```cpp
TSharedPtr<FTextureRequestTask> Task = Model.StartTexture(Params, Error);
// ... on a later tick, when Task->IsDone():
FImage Image;
Model.FinishTexture(*Task, Image, Error);
```

`FTextureModel` objects that load with `Load(FString(), Error, ETextureModelSharing::Shared)` share one model per model source; the
head and the head maps stay per object. A module that uses this code depends on
`TextureSynthesis` and `ImageCore`; the head mesh helper also needs `TextureSynthesisEditor`.

**Axes of the head.** The head must have the Unreal mesh axes of the FNv1 and FNv2 head meshes: Z up, the face along +Y, positions
in centimeters. The lighting has a sun in front of and above the face in these axes. The plugin does not check or change
the orientation of the head. A mesh asset that the Unreal importer made has these axes. A head from a right-handed file
needs a conversion first: `(x, -y, z)` for a file with Z up and the face along -Y, `(x, z, y)` for a file with Y up and
the face along +Z. `DESIGN.md` section 8.7 has the details.

## 2. Modules

| Module | Type, loading phase | Contents |
|---|---|---|
| `TextureSynthesis` | Runtime, Default | The public API: `TextureSynthesisTypes.h`, the model interface `ITextureSynthesisModel` (`TextureSynthesisModel.h`), the stylized model `FTextureModel` with its UI extension `IStylizedTextureSynthesisModel` (`TextureModel.h`), `HeadMeshFromRenderData.h` for the head mesh from a skeletal mesh's render data, and the host session `FTextureSynthesisSession` (`TextureSynthesisSession.h`). The reflected types a host stores: the inputs base `FTextureSynthesisInputsBase` (`TextureSynthesisInputs.h`) and the stylized inputs, options and outputs (`StylizedTextureSynthesisTypes.h`). The abstract TS config data asset `UTextureSynthesisConfig` (`TextureSynthesisConfig.h`), which embeds the model files, its stylized kind `UStylizedTextureSynthesisConfig` (`StylizedTextureSynthesisConfig.h`), and the settings object that names the default one (`TextureSynthesisSettings.h`, read from `Config/DefaultTextureSynthesis.ini`). Private parts: skin color projection and offset, picker slices, head layout detection, configuration reader. |
| `TextureSynthesisCore` | Runtime, Default | The engine-native linear model `FLinearModel`, whose results equal titan's texture synthesis byte for byte (`Private/LinearModel`). The resource source that every model file is read through, and the load order of the default source (`ResourceSource.h`). |
| `TextureSynthesisShaders` | Runtime, PostConfigInit | The GPU stages, in two parts. Baking (`Public/Baking`, namespace `UE::TextureSynthesis::Baking`): AO, normal and curvature bakes, the per-head lighting cache, the layer stack, the curvature generator, the preset reader. Stylization (`Public/Stylization`, namespace `UE::TextureSynthesis::Stylization`): base stylization, cubic enlargement, lip color, FNv1 reprojection, the per-request GPU path. Maps the shader folder to `/Plugin/TextureSynthesis`. |
| `TextureSynthesisEditor` | Editor, Default | `MakeHeadMeshFromSkeletalMesh`: the head mesh from a `USkeletalMesh`. The automation tests. |

TextureSynthesis, TextureSynthesisCore and TextureSynthesisShaders are Runtime modules without a platform restriction
(built and tested on Win64 and Linux); TextureSynthesisEditor is an Editor module. Shipping is opt-in per project: the TS config asset is cooked only for an
AssetManager rule of type TextureSynthesisConfig (`UTextureSynthesisConfig::PrimaryAssetType`) with CookRule=AlwaysCook,
and cooked global shader maps hold the TS shaders only with r.TextureSynthesis.CookShaders=1 in [SystemSettings] of the
project's DefaultEngine.ini (read-only; recook after a change, and run the cooked game with the value it was cooked with;
desktop platforms only). Without the shaders, the bake and the request fail with an error that names the setting. The
setting Default Config does not cook the asset it names (the property is `Untracked`): a
project that points it at an asset outside `/TextureSynthesis` adds that asset's folder to its AssetManager rule. The
setting is read from the plugin's `Config/DefaultTextureSynthesis.ini` (config name `TextureSynthesis`); a project overrides it in its
own ini. A game does not start the default FNv1 map and lip coverage builds at startup: a game-thread `Load` of
the default source starts them, otherwise they are made when first needed; a `Load` of another source reads that
source's lip mask, so it may run on a task before anything resolved the default asset. On the render data path
(`MakeHeadMeshFromRenderData`), a cooked game needs Allow CPU Access on the head LOD. The console command
`TextureSynthesis.ReloadConfig` and the settings override are development tools; the command does not exist in Shipping.
The plugin depends on engine modules only. It depends on no other plugin. The tests that need a head use
an FNv1 test head from content outside the plugin (`TextureSynthesisTestUtils.h`), and skip with a message when that
content is not available.

### Model kinds

A model kind is a subclass of the abstract `UTextureSynthesisConfig`; the stylized model, `UStylizedTextureSynthesisConfig`,
is the only one so far. A host reads what it needs from the config and never names a model's types:

| Config function | Stylized model |
|---|---|
| `GetInputsStruct()`: what a character stores, derived from `FTextureSynthesisInputsBase` | `FStylizedTextureSynthesisInputs` (skin and lip picker positions, face texture index) |
| `GetOptionsStruct()`: what an appearance chooses | `FStylizedTextureSynthesisOptions { HeadLayout: Auto, FNv1, FNv2 }` |
| `GetOutputsEnum()`, `GetOutputNames()`, `GetOutputs(Options)`: the outputs by entry name (hidden entries and `Count` are none), with size, usage (`Color`, `Normal`, `Mask`), format and gamma | `EStylizedTextureType { Albedo }`: a `Color`, BGRA8 sRGB, 2048 x 1024 for FNv1, 1024 x 1024 for FNv2, zero for Auto |
| `CreateModel()`: an `ITextureSynthesisModel` | `FTextureModel` |
| `ValidateModel(Source, OutModelVersion, OutModelInfo, OutError)` (protected): the import's check, which returns the version and the kind's model info | `FTextureModel::ValidateModelSource`; `FStylizedTextureSynthesisModelInfo` |
| `SetModelInfo(ModelInfo)` (protected): applies the model info after an import, empty after Clear | characters, layouts, synthesis size, layout sizes |

`ITextureSynthesisModel` (`TextureSynthesisModel.h`) is what a kind's model implements: `Load(Source, Options, OutError)`,
`SetHeadMesh(View, OutError)`, `UpdateHeadMesh(View, OutError)`, `StartTextureSynthesisRequestAsync(Inputs, Outputs, OutError)` and
`FinishRequest(Task, OutImages, OutError)` with the outputs by name, `GetModelVersion`, `IsValid` and
`ReadContentVersion(Source, OutVersion, OutError)` (a value that changes with anything that changes the outputs; a host
keys its stored textures with it), all pure; `RequiresHeadMesh`, `RequiresRendering` and `SetLogName` have defaults. A
kind's request type derives from `FTextureRequestTask` with a kind tag that only its implementation can name, and its
`FinishRequest` checks `IsOfKind` before it reads a request. What only one kind offers is an extension:
`Model->GetExtension<IStylizedTextureSynthesisModel>()` gives the stylized pickers and face textures, null for another kind.
`DESIGN.md` section 4.4 has the details and the steps of a new kind.

### Hosting a model: the session

`FTextureSynthesisSession` (`TextureSynthesisSession.h`) runs one model for a host, such as the character an editor
edits, without blocking the game thread. All of its functions are called on the game thread, and its futures are set there:

| Function | What it does |
|---|---|
| `Create(LogName)` | A session without a model; `LogName` names it in the log. |
| `StartLoadAsync(Config, Options) -> TFuture<FText>` | Loads the config's model (`CreateModel`, `Load`) with `Options` on a background task, from `GetModelSource`, so the developer override wins. A model already loaded from the same source, config and options is kept. An empty text means it is ready, else the text is the error. A load still running is replaced. |
| `SetHeadMesh(Head, Name)`, `UpdateHeadMesh(Head, Name)`, `ResetHeadMesh(Reason)` | The head as an `FHeadMesh`, given to the model between requests; a model that needs no head gets none. |
| `StartTextureSynthesisRequestAsync(Inputs, Outputs) -> TFuture<FTextureSynthesisResult>` | Copies the inputs and returns at once. One request runs at a time, and only the newest waiting request starts next; a waiting request that a newer one replaces completes with an error. |
| `IsReady`, `GetModelVersion`, `RequiresHeadMesh`, `GetModel`, `GetConfig` | The loaded model; `GetModel()->GetExtension<T>()` gives a kind's UI queries. |
| `ReleaseModel(Reason)`, `Shutdown()` | Release the model; `Shutdown` also waits for a running request, so that its GPU work ends before the host goes away. |

Every future is set exactly once, also when the session is released first. `FTextureSynthesisResult` holds one `FImage`
per requested output, keyed by its name, or the error. `UTextureSynthesisConfig::GetInstalledModelVersion(Options, OutError)`
reads the version a session would report without loading the model, from the same source, for a host that stores
textures and has no session, such as an assembly.

## 3. Resources

The model is the files under `Resources/`. The plugin ships them embedded in the TS config data asset
`Content/DA_StylizedTextureSynthesisConfig.uasset` (`/TextureSynthesis/DA_StylizedTextureSynthesisConfig`, class `UStylizedTextureSynthesisConfig`),
imported from this folder. The modules never open a model file by path: every reader goes through a resource source
(`TextureSynthesisCore`, `ResourceSource.h`), which is the config asset or, for development, the loose folder.

| Folder | Contents |
|---|---|
| `Config/` | `texture_synthesis.json`, the configuration; `picker_spaces.json`, the two picker color spaces; `README.md`, every field |
| `LinearModel/HT_F_512/` | the linear model: 153 characters at 512 x 512, titan's loose-file format, 136 MB; `README.md` |
| `Masks/` | `dhi_skin_tone_1k.png`, the 16-bit upper-face mask of the skin color offset |
| `LipMask/` | `lips_dhi.png`, the 16-bit lip mask, and its manifest |
| `FNv1Reprojection/` | the meshes and correspondences of the DHI to FNv1 reprojection |
| `HeadLayouts/` | `FNv1.txt` and `FNv2.txt`, the layout signatures; `README.md` |
| `LightingPresets/Retro/` | the FNv1 lighting preset: filter, six layers, masks and blur kernels |
| `LightingPresets/Retro_FNv2_1024/` | the FNv2 lighting preset, provisional |
| `CurvatureGenerator/`, `CurvatureGenerator_FNv2_1024/` | the kernels of Painter's curvature generator for FNv1 and FNv2 |

**Version control.** Store the four mapping files of `FNv1Reprojection/` (two `.obj`, two `.json`, without
`manifest.json`) and `LinearModel/HT_F_512/ts_params.json` as binary files. The loader checks the size and the SHA-256
of each mapping file, and a conversion of the line ends changes both. In Perforce: `p4 add -t binary`.

### The TS config data asset

`DA_StylizedTextureSynthesisConfig` holds every file of `Resources/` (80 files, the READMEs included) under its relative path,
each compressed on its own with Oodle Kraken (files above 8 MiB in 4 MiB chunks that decompress in parallel) when that
saves at least 1/16 of the file, and checked by CRC32 on every read
(`TextureSynthesisConfig.h`, `DESIGN.md` section 20). Its details panel shows the model version, the characters, the
layouts, the synthesis size, the entry count, the raw and stored size, and the file table. The modules take the model
from the first of these, and log which one they use (`LogTextureSynthesisCore: Texture synthesis model source: ...`):

1. the settings override, a loose Resources folder: the command line `-TextureSynthesisModel=<folder>`, or the console
   variable `TextureSynthesis.ModelSource` (for example in `DefaultEngine.ini`, section `[ConsoleVariables]`);
2. the TS config asset: the one a host passes as the resource source of `Load`, else the default one
   of the setting `UTextureSynthesisSettings::DefaultConfig` (`Config/DefaultTextureSynthesis.ini`, a plain object, not a project settings page), which is the plugin's asset;
3. nothing: an error that names the asset. There is no fallback to the loose folder.

**After a change under `Resources/`, import the folder into the asset again**, or the change has no effect: the asset
comes before the folder. Open the asset and press **Import Model Directory...**, or from a script:

```python
unreal.load_asset('/TextureSynthesis/DA_StylizedTextureSynthesisConfig').import_model_directory('<plugin>/Resources')
```

then save the asset. The import checks the model first (the configuration, the linear model and every other reader, as
they will read the asset) and leaves the asset unchanged when the check fails. **Export Model Directory...**
(`export_model_directory`) writes the files back, byte for byte; **Clear** empties the asset. Import and Clear are not
undoable (an undo record would hold the whole payload): the details panel buttons ask before they replace or remove a
model, the script functions do not, and reverting the package restores the saved model. A model that is loaded
keeps what it read; the next load after an import reads the new files. To work on loose files, export the model to a
folder and start the editor with `-TextureSynthesisModel=<that folder>`.

### Regenerating resources

The FNv2 UVs are not final. The scripts that regenerate the FNv2 resources and write and check the configuration are
not part of the plugin (they were removed after r807079 of the Lore branch). Run them on an exported model folder and import
the folder into the config asset again afterwards.

## 4. Configuration

`Resources/Config/texture_synthesis.json` holds the base stylization values, the lip feather and opacity, the bake
values in centimeters, the resources of each layout and the thread count of the linear model (`model.titan_threads`). `Resources/Config/README.md` describes
every field. `Load(FString(), Error)` loads this file from the model source (section 3); `Load(Path, Error)` loads another
file of the same format, with its paths resolved against the model source. The module reloads the file before a request
when its time stamp changed. The console command `TextureSynthesis.ReloadConfig` (not in Shipping) makes every loaded model object read
the file again on its next request, bake or `ReloadConfig` call. The reload works with
loose files only: when the configuration comes from the config asset, it is not reloaded, and the log says so. Use the
override `-TextureSynthesisModel=<plugin>/Resources` to edit the configuration live.

## 5. Enable and build

The plugin is disabled by default. Enable it for the editor build and for the editor process:

```bat
Engine\Build\BatchFiles\Build.bat <Project>Editor Win64 DebugGame -Project=<project>.uproject -EnablePlugins=TextureSynthesis -WaitMutex
```

Start the editor with the same `-EnablePlugins` argument. The tests that need the test head also need the plugin that
holds it enabled (section 6). All modules compile with optimization in every configuration.
`DESIGN.md` section 15 lists the build settings that the results depend on.

## 6. Tests

Most automation tests are in `TextureSynthesisEditor/Private/Tests`. `TextureSynthesis.Runtime.Smoke` (`TextureSynthesis/Private/Tests`) runs the default config asset, a head from the render data of the FNv1 Fort face archetype and two requests, also in a cooked game; an editor without the AssetManager rule for the config asset or without that content skips it. `TextureSynthesis.Shaders.CompileGate` and `TextureSynthesis.Shaders.MissingShaders` (`TextureSynthesisShaders/Private/Tests`) check the shader cook switch and the error without the TS shaders. `TextureSynthesis.Baseline` renders the FNv1
archetype for four characters and writes the PNGs to `-TSBaselineDir=<dir>` (default `Saved/TextureSynthesisBaseline`).
`TextureSynthesis.Config` imports the plugin's folder into a transient config asset and exports it back byte for byte,
checks that a failed import leaves the asset unchanged, the load order, that a re-import drops the shared model, the
load time, and that the textures from the default asset equal the ones from the loose folder. `TextureSynthesis.Async`
and `TextureSynthesis.SharedModel` check the started request and the shared model. `TextureSynthesis.Contract` checks the
documented contracts: the strict config reader, the head mesh refusals, the picker pixel rule, the picker slices against the slices of the app, the picker position of a color, the config reload and its
console command, the ownership of a started request, and Clear of a config asset. `TextureSynthesis.Profile` measures
bakes and requests; it is in the performance filter and writes into the same folder as the baseline. The tests that
render skip without a GPU (`-nullrhi`), and the tests that need the test head skip without its content (section 2).
The linear model tests are `TextureSynthesis.Native.*` (`TextureSynthesisEditor/Private/LinearModelTests`) and
`TextureSynthesis.LinearModel.*`; they need no RHI. The timings `TextureSynthesis.Perf.*` and
`TextureSynthesis.LinearModel.Perf` run only when the filter names them, with `-TSPerf` or with `TextureSynthesis.LinearModelPerf=1` (`DESIGN.md` section 7.1).
`DESIGN.md` section 19 lists the checks that were made against the references, with their results.

## 7. Status

| Item | State |
|---|---|
| Head layouts | FNv1, tested with the archetype and six FNv1 heads; FNv2, tested with two FNv2 heads, resources provisional |
| Build | 0 warnings |
| Packaging | Runtime modules, no platform restriction; the config asset and the TS shaders are cooked only when a project opts in (section 2); no `RuntimeDependencies` |
| Version | 0.1 |
