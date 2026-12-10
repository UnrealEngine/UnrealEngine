// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "ImageCore.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "TextureSynthesisModel.h"
#include "TextureSynthesisTypes.h"

#define UE_API TEXTURESYNTHESIS_API

/**
 * The face texture synthesis: Load, then GetTexture with a parameter struct.
 *
 * Call sequence:
 *   1. Load(ConfigFile): reads Resources/Config/texture_synthesis.json (or another file of the same format), the linear
 *      model, the skin palette, the skin tone mask, the picker spaces and the layout signatures.
 *   2. SetHeadMesh(View, Expected): validates the head, detects its layout (FNv1 or FNv2) from the UVs, copies it and
 *      loads the lighting preset and the GPU data of that layout. It does not bake.
 *   3. GetTexture(OutData, Params): bakes the head maps first when they are old, then synthesizes the albedo.
 *   4. After an edit of the head shape: UpdateHeadMesh(View) with the new positions of the same topology; the next
 *      GetTexture bakes again. BakeHeadMaps bakes ahead of a request, for example while the UI waits anyway.
 *
 * A texture request runs, in this order: projection of the skin color onto the model picker palette (nearest color by
 * CIEDE2000); conversion of its position to the skin tone coordinates v_ui; the linear synthesis at 512 x 512 for the character HFIndex; a
 * per-channel offset so that the masked upper-face mean equals the requested skin color; then on the GPU the base
 * stylization, the cubic enlargement to 1024 x 1024, the lip color as given (feather and opacity from the config), the
 * reprojection into the FNv1 atlas for FNv1 heads, the compose with the cached lighting, and the 8-bit output.
 *
 * Caching. The head maps (AO, normals, curvature, the layer masks and the light term) are baked once per head shape and
 * kept on the GPU. They become old when SetHeadMesh or UpdateHeadMesh receives a different shape (other position
 * bytes, or other UVs), when the head layout changes, and when a config reload changes the bake values or the
 * layout entry of the current layout. A mesh call with an unchanged shape keeps them. A texture request reuses them.
 *
 * Config reload. Before each request and each bake the module compares the time stamp of the config file. When it
 * changed, the module reads the file again and drops only what the changed sections feed: the model section reloads the
 * linear model, the palette, the mask and the pickers; the bake section makes the head maps old; a layout section drops
 * the preset and GPU data of that layout; the other sections are read per request. A file that does not load is logged
 * and the previous config stays in use. The console command TextureSynthesis.ReloadConfig (not in Shipping builds) makes every loaded model
 * object read its file again, whatever its time stamp, on its next ReloadConfig, BakeHeadMaps, GetTexture or StartTexture
 * call: the command itself does not touch the objects, which may be loading on another thread.
 *
 * Threads. Every function runs on the game thread. GetTexture and BakeHeadMaps block: the GPU work is submitted and
 * waited for, the path of tests and commandlets. StartTexture and FinishTexture are the same request without a wait on
 * the game thread: StartTexture takes what the request reads and runs the bake (when the head maps are old), the CPU
 * steps and the GPU chain on a task, whose graphs read back asynchronously (GraphSteps.h); FinishTexture takes the
 * result on a later tick (with rendering on the game thread, -onethread, StartTexture blocks instead). Load of a new object may run on a background task. The linear synthesis runs on the thread of
 * the request unless the config sets model.titan_threads. The class is not copyable. Functions marked const only read.
 */
namespace UE::TextureSynthesis
{
class IResourceSource;

/** Parameters of one texture. */
struct FSynthesizeParams
{
	/** The requested mean skin color of the upper face, encoded sRGB; alpha is ignored. Usually a color of the skin tone picker. */
	FColor SkinColor = FColor(0, 0, 0, 255);
	/** The lip color, encoded sRGB, applied as given; alpha is ignored. Usually a color of the lip color picker. */
	FColor LipColor = FColor(0, 0, 0, 255);
	/** The character of the model whose skin detail is used, 0-based: 0 to GetNumCharacters() - 1. */
	int32 HFIndex = 0;
	/** The expected output size. A request fails when it differs from GetTextureSize(). */
	FIntPoint Resolution = FIntPoint::ZeroValue;
};

/** Whether FTextureModel::Load shares the model with the other model objects of the process. */
enum class ETextureModelSharing : uint8
{
	/** The object loads its own model. */
	Private,
	/**
	 * The objects that load the same config of the same model source share one loaded model (the linear model, the
	 * palette, the mask, the pickers, the signatures) and the GPU data of each layout. It is released with the last of
	 * them. The head, the head maps and the request state stay per object.
	 */
	Shared,
};

/** What FTextureModel::ValidateModelSource read. */
struct FModelSourceReport
{
	/** The source as the log names it. */
	FString Description;
	/** ts_version of the linear model's ts_params.json, for example "1.3-F". */
	FString ModelVersion;
	/** Number of characters of the linear model (the HF index range). */
	int32 NumCharacters = 0;
	/** Size of the synthesized albedo before the GPU chain, for example 512. */
	int32 SynthesisSize = 0;
	/** The head layouts of the config with their output size, for example "FNv1 2048x1024". */
	TArray<FString> Layouts;
	/** The output size of the FNv1 and of the FNv2 layout. */
	FIntPoint FNv1TextureSize = FIntPoint::ZeroValue;
	FIntPoint FNv2TextureSize = FIntPoint::ZeroValue;
	/** Every file that was read, relative to the Resources folder, sorted. */
	TArray<FString> Files;
};

/**
 * The queries of the stylized model's UI, as an extension of ITextureSynthesisModel
 * (Model.GetExtension<IStylizedTextureSynthesisModel>()): the two color pickers (slices, swatches, colors, slice values)
 * and the face textures (count and names). FTextureModel implements it; see there for each function.
 */
class IStylizedTextureSynthesisModel
{
public:
	virtual ~IStylizedTextureSynthesisModel() = default;

	static FName GetExtensionName()
	{
		static const FName Name(TEXT("StylizedTextureSynthesisModel"));
		return Name;
	}

	virtual int32 GetNumPickerSlices() const = 0;
	virtual double GetPickerSliceTint(EColorPicker Picker, int32 SliceIndex) const = 0;
	virtual int32 GetPickerSliceForTint(EColorPicker Picker, double Tint) const = 0;
	virtual bool GetPickerSet(EColorPicker Picker, int32 Size, FColorPickerSet& Out, FString& OutError) const = 0;
	virtual bool GetPickerSlice(EColorPicker Picker, int32 SliceIndex, int32 Size, FImage& Out, FString& OutError) const = 0;
	virtual bool GetPickerColor(EColorPicker Picker, int32 SliceIndex, double X, double Y, FColor& OutColor, FString& OutError) const = 0;
	virtual bool GetPickerPosition(EColorPicker Picker, const FColor& Color, FPickerPosition& OutPosition, FString& OutError) const = 0;
	virtual int32 GetNumCharacters() const = 0;
	virtual FString GetCharacterName(int32 HFIndex) const = 0;
};

/**
 * The stylized model of UStylizedTextureSynthesisConfig. ITextureSynthesisModel drives it with
 * FStylizedTextureSynthesisInputs, FStylizedTextureSynthesisOptions and the outputs of EStylizedTextureType; the
 * functions below are the stylized API the interface runs on, for hosts and tests that call it directly.
 */
class FTextureModel : public ITextureSynthesisModel, public IStylizedTextureSynthesisModel
{
public:
	UE_API FTextureModel();
	UE_API virtual ~FTextureModel() override;
	UE_NONCOPYABLE(FTextureModel)

	/**
	 * ITextureSynthesisModel: Load with sharing Shared, then PrepareLayout of the options' head layout (FNv1 for Auto),
	 * whose failure SetHeadMesh reports again. Options: FStylizedTextureSynthesisOptions, or empty for the defaults; its
	 * HeadLayout becomes the Expected layout of SetHeadMesh(Mesh, OutError). Null Source: the default model source.
	 */
	UE_API virtual bool Load(TSharedPtr<const IResourceSource> Source, FConstStructView Options, FString& OutError) override;

	/** ITextureSynthesisModel: SetHeadMesh with the head layout of the options of the last Load (Auto after the other Load overloads). */
	UE_API virtual bool SetHeadMesh(const FHeadMeshView& Mesh, FString& OutError) override;

	/**
	 * ITextureSynthesisModel: StartTexture for FStylizedTextureSynthesisInputs. The picker positions become the colors of
	 * GetPickerColor and FaceTextureIndex the HF index, each clamped to its range first, so that out-of-range values of an
	 * older or hand-edited state still give a texture; the resolution is GetTextureSize(). Outputs: names of
	 * EStylizedTextureType ("Albedo"); an empty list or another name fails.
	 */
	UE_API virtual TSharedPtr<FTextureRequestTask> StartTextureSynthesisRequestAsync(
		FConstStructView Inputs,
		TConstArrayView<FName> Outputs,
		FString& OutError) override;

	/** ITextureSynthesisModel: FinishTexture, its image under "Albedo". */
	UE_API virtual bool FinishRequest(FTextureRequestTask& Task, TMap<FName, FImage>& OutImages, FString& OutError) override;

	/** ITextureSynthesisModel: StartTextureSynthesisRequestAsync whose albedo stays on the GPU when the RHI can write it into a texture (StartTexture). */
	UE_API virtual TSharedPtr<FTextureRequestTask> StartGPUResidentRequestAsync(FConstStructView Inputs, TConstArrayView<FName> Outputs, FString& OutError) override;

	/** ITextureSynthesisModel: FinishTexture, its image under "Albedo" in OutGPUImages when it stayed on the GPU, else in OutImages. */
	UE_API virtual bool FinishGPUResidentRequest(FTextureRequestTask& Task, TMap<FName, FImage>& OutImages, TMap<FName, TSharedRef<const FTextureSynthesisGPUImage>>& OutGPUImages,
		FString& OutError) override;

	/** The output name of the albedo: the name of EStylizedTextureType::Albedo. */
	static UE_API FName GetAlbedoOutputName();

	/** The names of every output of the stylized model, in the order of EStylizedTextureType (UTextureSynthesisConfig::GetOutputNames). */
	static UE_API TArray<FName> GetOutputNames();

	/**
	 * Loads the config and everything it names that does not depend on a head: the linear model (about 136 MB in memory),
	 * the skin palette from the model picker image, the skin tone mask, the two picker spaces and the head layout
	 * signatures. ConfigFile empty selects the config of the model source (Config/texture_synthesis.json); every model file,
	 * the config included, is read through the default resource source of TextureSynthesisCore (ResourceSource.h).
	 * Relative paths in the config resolve against that source: the settings override (a loose folder), else the default
	 * TS config asset of the texture synthesis settings. Clears any earlier state first. On failure the object is not valid.
	 *
	 * Reads files and runs CPU work only, so it may run on any thread for an object that no other thread uses and that
	 * holds no head mesh yet (a new object): a caller can load on a background task and hand the object to the game
	 * thread afterwards. Every other function stays game thread only, except PrepareLayout.
	 *
	 * Sharing Shared takes the model that another live object of the same model source and config file holds, or
	 * loads it for the next ones. Loads of the same model on several threads at once load it once; the others wait for
	 * it. A config reload that changes a section detaches the object: from then on it holds its own copy.
	 */
	UE_API bool Load(const FString& ConfigFile, FString& OutError, ETextureModelSharing Sharing = ETextureModelSharing::Private);

	/**
	 * Load with every model file read from Source, for example the source of a TS config asset other than the default
	 * one (UTextureSynthesisConfig::GetResourceSource, or UE::TextureSynthesis::GetModelSource, which applies the settings
	 * override first). Shared objects share a model per Source and ConfigFile, so a config asset keys its own shared model.
	 */
	UE_API bool Load(const TSharedRef<const IResourceSource>& Source, const FString& ConfigFile, FString& OutError, ETextureModelSharing Sharing = ETextureModelSharing::Private);

	/**
	 * Loads the lighting preset and the GPU data of Layout (FNv1 or FNv2) ahead of SetHeadMesh, which otherwise loads
	 * them. With a shared model the GPU data is shared too. May run on the thread of Load for a new object; its GPU upload
	 * then does not wait on the game thread (GraphSteps.h).
	 */
	UE_API bool PrepareLayout(EHeadLayout Layout, FString& OutError);

	/** Number of shared models that live objects hold, for tests and logs. */
	static UE_API int32 GetNumSharedModels();

	/**
	 * Stops sharing the models whose source is no longer current (IResourceSource::IsCurrent false, as after a re-import
	 * of their config asset): the next shared Load reads the new files. Objects that hold such a model keep it until they
	 * load again. Returns the number of models dropped. The config asset calls it after each import and clear; not
	 * exported, as only this module calls it.
	 */
	static int32 DropStaleSharedModels();

	/**
	 * Cancels the requests of StartTexture (and StartTextureSynthesisRequestAsync) that are still running and waits until each has ended, at
	 * most TimeoutSeconds in all. A canceled request stops at its next step (the bake, the CPU steps, the GPU chain) and
	 * ends with an error that says so; requests started later run normally. The module calls it before the engine exits
	 * and when it shuts down, so that no request still enqueues render commands or holds GPU objects then; also with
	 * bStopNewRequests, so that a StartTexture from then on fails. Returns the number of requests that were running.
	 * Game thread.
	 */
	static UE_API int32 CancelRequestsInFlight(double TimeoutSeconds, bool bStopNewRequests = false);

	/** The requests of StartTexture whose task has not completed. Any thread. */
	static UE_API int32 GetNumRequestsInFlight();

	/**
	 * Bytes of the linear models that the live objects of the process hold, each model counted once however many objects
	 * share it (FLinearModel::GetAllocatedSize). Game thread.
	 */
	static UE_API int64 GetLoadedModelBytes();

	/**
	 * Reads everything that a texture request of either layout needs from Source, on the CPU and with the checks of
	 * Load: the config, the linear model, the skin palette and tone mask, the picker spaces, the head layout signatures,
	 * the lighting presets and curvature kernels of FNv1 and FNv2, the lip coverage and the FNv1 sampling map. The config
	 * asset validates a model with it before an import replaces anything. Holds the linear model (about 136 MB) during
	 * the call. Any thread.
	 */
	static bool ValidateModelSource(const TSharedRef<const IResourceSource>& Source, FModelSourceReport& OutReport, FString& OutError);

	/** ValidateModelSource of the loose Resources folder Directory. Neither overload is exported: only this module calls them. */
	static bool ValidateModelSource(const FString& Directory, FModelSourceReport& OutReport, FString& OutError);

	/** ValidateModelSource of Source, which only needs to live during the call. */
	static bool ValidateModelSource(const IResourceSource& Source, FModelSourceReport& OutReport, FString& OutError);

	UE_API virtual bool IsValid() const override;
	/** Releases the model, the head mesh and every cache, GPU buffers included. */
	UE_API void Clear();

	/**
	 * The name the log lines of this object give it, for example the asset name of the character it makes textures for.
	 * Kept by Load and Clear. Set it before Load to have the load named; empty logs "unnamed".
	 */
	UE_API virtual void SetLogName(const FString& InLogName) override;
	UE_API const FString& GetLogName() const;

	/** The loaded config file: its absolute path, or "<asset path>:Config/texture_synthesis.json" inside a TS config asset. */
	UE_API FString GetConfigFile() const;

	/**
	 * Reads the config file again. Without bForce only when its time stamp changed. Drops what the changed sections feed;
	 * see the class comment. On failure the previous config stays and OutError says why. Called by GetTexture, StartTexture
	 * and BakeHeadMaps. After the console command TextureSynthesis.ReloadConfig the next of these calls reloads as with bForce.
	 */
	UE_API bool ReloadConfig(bool bForce, FString& OutError);

	/** ts_version of the loaded linear model's ts_params.json, for example "1.3-F"; empty when not valid. */
	UE_API virtual FString GetModelVersion() const override;

	/**
	 * ITextureSynthesisModel: "<ts_version>-<config hash>-<files hash>" of Source, read without loading the model: the
	 * linear model's ts_version (ReadModelVersion), the first 16 hex digits of the BLAKE3 of Config/texture_synthesis.json
	 * and the first 16 of the BLAKE3 of every other model file by path and bytes, but the linear model's folder (its
	 * ts_version identifies it) and READMEs. The reference model of the plugin's Resources/, whose version had no files
	 * hash before, keeps "<ts_version>-<config hash>" while none of its files change, so the textures stored for it stay
	 * current. Needs a source that lists its files (IResourceSource::GetFilePaths).
	 */
	UE_API virtual bool ReadContentVersion(const TSharedRef<const IResourceSource>& Source, FString& OutVersion, FString& OutError) const override;

	/**
	 * The ts_version that Load would report for the default model source and its config, read from the config and the
	 * linear model's ts_params.json without loading the model: a few kilobytes, for callers that only need to know which
	 * model is installed (for example to tell a stored texture of another model). Any thread.
	 */
	static UE_API bool ReadModelVersion(FString& OutModelVersion, FString& OutError);

	/** ReadModelVersion of the config and linear model of Source. Any thread. */
	static UE_API bool ReadModelVersion(const TSharedRef<const IResourceSource>& Source, FString& OutModelVersion, FString& OutError);

	/** Number of characters of the model, the HF index range: 153 for the bundled model. */
	UE_API virtual int32 GetNumCharacters() const override;
	/** The character id of an HF index, "chr_0001" for 0. */
	UE_API virtual FString GetCharacterName(int32 HFIndex) const override;
	/** Size of the synthesized albedo before the GPU chain, 512. */
	UE_API int32 GetSynthesisSize() const;

	/**
	 * Sets the head. Validates the view (a multiple of three corners, UVs per corner, finite values), detects the layout
	 * from the UVs, copies the arrays, computes the normals from the positions and loads the lighting preset and the GPU
	 * data of the layout. A layout that is not FNv1 or FNv2, or that differs from Expected when Expected is not Auto, is
	 * an error and nothing changes. The head must have the axes that FHeadMeshView states. Does not bake.
	 */
	UE_API bool SetHeadMesh(const FHeadMeshView& Mesh, EHeadLayout Expected, FString& OutError);

	/**
	 * A new shape of the current head: the same topology, so the same triangle count and corner order. Reads the positions
	 * and computes the normals from them; the UVs of the view are not read. Does not bake.
	 */
	UE_API virtual bool UpdateHeadMesh(const FHeadMeshView& Mesh, FString& OutError) override;

	UE_API bool HasHeadMesh() const;
	/** FNv1 or FNv2 of the current head, Auto without a head. */
	UE_API EHeadLayout GetHeadLayout() const;
	/** The detection result of the last SetHeadMesh call, also of a refused one. */
	UE_API const FHeadLayoutReport& GetHeadLayoutReport() const;
	/** The current head as the module holds it. */
	UE_API const FHeadMesh& GetHeadMesh() const;
	/**
	 * The normals that the bake uses for the current head: one unit normal per corner, in the corner order of the head,
	 * computed from the positions by the rule of FHeadMeshView. Empty without a head.
	 */
	UE_API TConstArrayView<FVector3f> GetHeadNormals() const;
	/** True when the head maps of the current head are baked and current. */
	UE_API bool AreHeadMapsCurrent() const;

	/**
	 * Bakes the head maps when they are old, or always with bForce (for timing). Not needed before GetTexture, which bakes
	 * old maps itself. Fails without a head mesh, and when the head fails the size guard of the bake values.
	 */
	UE_API bool BakeHeadMaps(FString& OutError, bool bForce = false);

	/** Number of bakes this object has run since Load. */
	UE_API int32 GetBakeCount() const;

	/** Output size of the current layout: 2048 x 1024 for FNv1, 1024 x 1024 for FNv2; zero without a head mesh. */
	UE_API FIntPoint GetTextureSize() const;

	/**
	 * Synthesizes the lit face albedo of the current head. OutData: GetTextureSize().X * GetTextureSize().Y pixels,
	 * allocated by the caller; BGRA 8-bit, encoded sRGB, alpha 255, row 0 at V = 0. Each channel is
	 * floor(clamp(x, 0, 1) * 255 + 0.5) of the lit value. Texels outside the head's UV islands hold the unlit albedo
	 * (black outside the FNv1 coverage).
	 * Fails without a head mesh, for an HF index out of range, for a resolution other than GetTextureSize(), for a buffer
	 * of the wrong size, and when the skin color offset cannot reach the requested color (the app fails there too).
	 */
	UE_API bool GetTexture(TArrayView<FColor> OutData, const FSynthesizeParams& Params, FString& OutError);

	/**
	 * GetTexture without a wait on the game thread. Makes the checks of GetTexture, takes what the request reads (the
	 * model, the config, the head maps, or the head for a bake when they are old) and runs the request on a task. Null
	 * with OutError when a check fails. Poll IsDone on later ticks, then call FinishTexture. The result equals
	 * GetTexture's for the same state. A head mesh change meanwhile does not reach the running request; its bake is then
	 * not kept. Without a rendering thread (GIsThreadedRendering false, as with -onethread) the game thread would have to
	 * run the render commands the task waits for, so the request then runs here, blocking as GetTexture does, and the
	 * returned request is already done. bKeepOnGPU leaves the output in a texture (FinishTexture's OutGPUImage) instead of
	 * reading it back, when the RHI can write it (UE::TextureSynthesis::Stylization::CanOutputRequestToTexture).
	 */
	UE_API TSharedPtr<FTextureRequestTask> StartTexture(const FSynthesizeParams& Params, FString& OutError, bool bKeepOnGPU = false);

	/**
	 * Takes the result of a request of this object that IsDone (a request of another object fails): OutImage, GetTextureSize() BGRA8 sRGB as GetTexture's
	 * OutData, and, as GetTexture, the head maps it baked, the report, the timings and the synthesized input. Once per
	 * request. False with the request's error. A request that started before a Clear or another Load of this object
	 * still gives its image, but its head maps, report, timings and input are not taken.
	 */
	UE_API bool FinishTexture(FTextureRequestTask& Task, FImage& OutImage, FString& OutError);

	/** FinishTexture of a request that may have kept its output on the GPU: then OutGPUImage is set and OutImage is empty. */
	UE_API bool FinishTexture(FTextureRequestTask& Task, FImage& OutImage, TSharedPtr<const FTextureSynthesisGPUImage>& OutGPUImage, FString& OutError);

	/** The 512 x 512 RGB bytes of the last request after the skin color offset: the input of the GPU chain, in the DHI layout. */
	UE_API TConstArrayView<uint8> GetLastSynthesizedInput() const;
	/** The color path of the last request. */
	UE_API const FTextureRequestReport& GetLastRequestReport() const;
	/** Steps of the last bake and of the last request. The module's CPU steps come first, then the render steps. */
	UE_API const FSynthesisTimings& GetLastBakeTimings() const;
	UE_API const FSynthesisTimings& GetLastRequestTimings() const;

	/** Slices per picker, 37 for both pickers. */
	UE_API virtual int32 GetNumPickerSlices() const override;
	/** The value of the Tint slider for a slice, in 8-bit levels along the picker's third axis. */
	UE_API virtual double GetPickerSliceTint(EColorPicker Picker, int32 SliceIndex) const override;
	/** The slice whose Tint is nearest to a value, as the app snaps a typed Tint. */
	UE_API virtual int32 GetPickerSliceForTint(EColorPicker Picker, double Tint) const override;
	/**
	 * Every slice of a picker at Size x Size (2 to 8192), BGRA8 sRGB. A size other than 512 renders the slice at that
	 * size; it is not a resampled 512 slice. The color to pass to GetTexture comes from GetPickerColor, which always
	 * evaluates the slice at 512 as the app does, whatever size the UI shows.
	 */
	UE_API virtual bool GetPickerSet(EColorPicker Picker, int32 Size, FColorPickerSet& Out, FString& OutError) const override;
	/** One slice at Size x Size, BGRA8 sRGB. */
	UE_API virtual bool GetPickerSlice(EColorPicker Picker, int32 SliceIndex, int32 Size, FImage& Out, FString& OutError) const override;
	/**
	 * The color at a picker position of a slice: X to the right and Y upward, both 0 to 1, evaluated on the 512 slice with
	 * the app's pixel rule (column = min(511, int(X * 512)), row = round((1 - Y) * 511), halves to even). Alpha 255.
	 */
	UE_API virtual bool GetPickerColor(EColorPicker Picker, int32 SliceIndex, double X, double Y, FColor& OutColor, FString& OutError) const override;
	/**
	 * The inverse of GetPickerColor: the slice and the position of a color, so that a UI that stores only the color can
	 * set its Tint slider and place its marker. The alpha of Color is ignored. The search runs on the 512 slices, as
	 * GetPickerColor evaluates them:
	 *   1. The target is the center of the byte bin, t = (R, G, B) + 0.5 levels, because the byte rule of a slice,
	 *      floor(255 * clip(color, 0, 1)), puts each slice color 0 to 1 level below it.
	 *   2. The center slice is the slice of the target's Tint (its level along the third picker axis), rounded with
	 *      halves to even and limited to the slice range.
	 *   3. The window is the center slice and W slices on each side, W = floor(0.5 (|a3R| + |a3G| + |a3B|) / Step + 0.5) + 1
	 *      with a3 the third picker axis and Step the Tint step of one slice; W is 1 for both pickers.
	 *   4. Every pixel of the window's slices is a candidate. The winner has the smallest squared byte distance to
	 *      (R, G, B); among equal byte distances, the smallest squared distance between 255 times its color before the
	 *      byte rule and t; then the lowest slice, row and column.
	 * X and Y are the center of the winning pixel: X = (column + 0.5) / 512, Y = 1 - row / 511. Color is the winning pixel,
	 * which GetPickerColor returns at SliceIndex, X and Y; bExact is true when it equals the request in R, G and B, and
	 * Distance is the Euclidean distance between the two in 8-bit levels.
	 *
	 * Every color that GetPickerColor returns is found with bExact true: a slice color inside the RGB cube differs from
	 * the bin center by at most half a level per channel, so its Tint differs from the target's by less than W slices.
	 * A color that no slice holds is not an error: the result is the nearest color of the slices nearest to the color's
	 * Tint, with bExact false. It is not always the nearest color of all slices.
	 *
	 * The Tint step of the 37 slices is larger than the width of a byte bin along the third picker axis, so no color is in
	 * two slices: the returned slice of a color that GetPickerColor returns is the slice it came from. Inside that slice,
	 * several neighboring pixels can hold the same color, and the function returns one of them by the rule above; the
	 * position a user picked is not always the one returned. The result is deterministic. A second call with the returned Color
	 * finds that color exactly; when the first request was a color that no slice holds, the second position is not always
	 * the first one, because the target of the second call is the bin of the returned color. Fails when the model is not
	 * loaded, and when no slice of the window has an in-gamut region.
	 */
	UE_API virtual bool GetPickerPosition(EColorPicker Picker, const FColor& Color, FPickerPosition& OutPosition, FString& OutError) const override;

protected:
	/** IStylizedTextureSynthesisModel. */
	UE_API virtual const void* FindExtension(FName InExtensionName) const override;

private:
	/** StartTextureSynthesisRequestAsync and StartGPUResidentRequestAsync: the checks and the parameters of the inputs, then StartTexture. */
	TSharedPtr<FTextureRequestTask> StartRequestFromInputs(FConstStructView Inputs, TConstArrayView<FName> Outputs, bool bKeepOnGPU, FString& OutError);

	struct FImpl;
	TPimplPtr<FImpl> Impl;
};
}

#undef UE_API
