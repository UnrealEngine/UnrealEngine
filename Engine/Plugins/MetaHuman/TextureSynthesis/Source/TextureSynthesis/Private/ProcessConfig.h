// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/IntPoint.h"
#include "Math/IntVector.h"
#include "Misc/DateTime.h"
#include "Misc/SecureHash.h"
#include "ResourceSource.h"
#include "Stylization/BaseStylizationSettings.h"
#include "Baking/HeadBakeSettings.h"
#include "Baking/LayerStackGPU.h"
#include "Stylization/LipColor.h"
#include "PickerSlices.h"
#include "Stylization/StylizationPipeline.h"
#include "Stylization/TextureRequest.h"

/**
 * The process configuration of the texture synthesis: Resources/Config/texture_synthesis.json, format
 * ts-texture-synthesis-config, schema 1. Resources/Config/README.md describes every field with its unit, its valid
 * range and what a change rebuilds.
 *
 * The reader is strict. An unknown format or schema, a missing field, an unknown field, a wrong JSON type and an
 * out-of-range value are errors, and the error names the field by its path, for example "bake.ao.rays". No field has
 * a default. Numbers are read as doubles; a float field takes static_cast<float> of the double, and a whole-number field
 * must hold an integral double. The base stylization
 * and the lip ranges are checked with FBaseStylizationSettings::Validate and FLipColorSettings::Validate.
 *
 * Relative paths in the file are relative to the Resources folder: they name files of a resource source (ResourceSource.h),
 * the loose folder or the TS config asset. They use forward slashes, and the reader refuses absolute paths and the
 * segments "." and "..". Every referenced file or folder must exist in the source.
 *
 * This header is private to the module and not part of the API.
 */
namespace UE::TextureSynthesis
{
/** The sections of the file. Each section has its own hash, so that a reload rebuilds only what a changed section feeds. */
enum class EProcessConfigSection : uint8
{
	/** The session file that the base stylization and lip values come from. Metadata; feeds no cached object. */
	Source,
	/** Linear model folder, skin tone mask, picker spaces. Feeds the model data, the skin palette, the skin tone mask and the picker slices. */
	Model,
	/** Skin color offset. Read per request; feeds no cached object. */
	Skin,
	/** Base stylization. Read per request; feeds no cached object. */
	BaseStylization,
	/** Lip feather and opacity. Read per request; feeds no cached object. The lip coverage stays valid. */
	Lips,
	/** Mesh map bake. Feeds every per-mesh lighting cache of both layouts. */
	Bake,
	/** Atlas, reprojection, lighting preset and curvature kernels of FNv1. Feeds the FNv1 sampling map, the FNv1 preset and the FNv1 per-mesh cache. */
	LayoutFNv1,
	/** The same for FNv2. */
	LayoutFNv2,
	/** Timing mode. Read per request. */
	Timing,
	Count
};

/** Section "source". */
struct FProcessConfigSource
{
	/** File name of the app session file, for example FN_Realism.stylization.json. */
	FString SessionFile;
	/** SHA-256 of that file, 64 lowercase hex digits. */
	FString SessionSha256;
	/** compatibility.processing_version of that file. */
	FString ProcessingVersion;
	/** compatibility.lip_mask_sha256 of that file: the lip mask the feather and opacity were tuned on. Compare with FLipCoverage::MaskSha256. */
	FString LipMaskSha256;
};

/** Section "model". Paths relative to the resource source (FProcessConfig::ResourceSource), as written in the file. */
struct FProcessConfigModel
{
	FString LinearModelDirectory;
	FString SkinToneMaskFile;
	FString PickerSpacesFile;
	/**
	 * Tasks of the linear model's synthesis (config key model.titan_threads): 0 runs it on
	 * the calling thread, as MetaHuman Creator's default; a positive count spreads it over that many ParallelFor tasks.
	 */
	int32 LinearModelThreads = 0;
};

/** Section "skin": the bisection of the per-channel skin color offset, skin_colour.py SkinToneMeasurement.correct. */
struct FProcessConfigSkin
{
	/** MAX_BISECTION_ITERATIONS of the app. */
	int32 OffsetMaxIterations = 0;
	/** MEAN_TOLERANCE of the app, in unit encoded sRGB. */
	double OffsetMeanTolerance = 0.0;
};

/** One entry of section "layouts". Paths relative to the resource source, as written in the file. */
struct FProcessConfigLayout
{
	/** Size of the output albedo and of every mesh map of this layout. */
	FIntPoint AtlasSize = FIntPoint::ZeroValue;
	/** True for FNv1: the DHI albedo is reprojected into the FNv1 atlas. False for FNv2, which uses the DHI layout. */
	bool bReproject = false;
	/** Only when bReproject: the manifest of the four mapping files, and the border passes of the app. */
	FString ReprojectionManifestFile;
	int32 BorderPasses = 0;
	/** A ts-lighting-preset file whose texture_size equals AtlasSize. */
	FString LightingPresetFile;
	/** A ts-curvature-generator-kernels manifest measured at AtlasSize. */
	FString CurvatureGeneratorKernelsFile;
};

struct FProcessConfig
{
	/** The source that the relative paths name files of; every model file is read through it. */
	TSharedPtr<const IResourceSource> ResourceSource;
	/** The file that was read, for logs: an absolute path, or "<asset path>:Config/texture_synthesis.json". */
	FString FileDescription;
	/** Absolute path of the file on disk that was read; empty for a config inside a TS config asset, which is not reloaded. */
	FString FilePath;
	/** Modification time of FilePath when it was read; HasProcessConfigChanged compares with it. */
	FDateTime FileTimeStamp;
	/** True when the config is the source's own Config/texture_synthesis.json, false for a file given by path. */
	bool bFromSource = false;

	FString Name;
	FProcessConfigSource Source;
	FProcessConfigModel Model;
	FProcessConfigSkin Skin;
	/** Validated with FBaseStylizationSettings::Validate. */
	UE::TextureSynthesis::Stylization::FBaseStylizationSettings BaseStylization;
	/**
	 * Feather and opacity, range-checked with FLipColorSettings::Validate. RGB stays 0: the lip color is a request
	 * input. The check of the feather against the maximum core radius of the lip coverage needs the coverage and
	 * happens when the pipeline settings are validated with it (ValidateStylizationSettings).
	 */
	UE::TextureSynthesis::Stylization::FLipColorSettings Lips;
	/**
	 * Section "bake", filled field by field. The lengths are centimeters of the mesh-local head at head_scale 1, the bounds
	 * 1/cm. UE::TextureSynthesis::Baking::ResolveHeadBakeSettings applies head_scale and converts to the shader values, and
	 * UE::TextureSynthesis::Baking::MeasureHeadSize evaluates the size guard on s / head_scale.
	 */
	UE::TextureSynthesis::Baking::FHeadBakeSettings Bake;
	FProcessConfigLayout FNv1;
	FProcessConfigLayout FNv2;
	bool bPerStepDiagnostics = false;

	/** SHA-1 of the values of each section, indexed by EProcessConfigSection. The hash covers the values in a fixed order, not the file text: whitespace and key order do not change it. Paths enter as written in the file. */
	FSHAHash SectionHashes[static_cast<int32>(EProcessConfigSection::Count)];

	const FSHAHash& GetSectionHash(EProcessConfigSection Section) const
	{
		return SectionHashes[static_cast<int32>(Section)];
	}
};

/** The path of the bundled config relative to a resource source: Config/texture_synthesis.json. */
FString GetProcessConfigResourcePath();

/**
 * Reads and validates the config of a resource source (GetProcessConfigResourcePath), with its relative paths resolved
 * against the same source. On success Out holds the new configuration. On failure Out is unchanged and OutError names
 * the file and the field.
 */
bool LoadProcessConfig(const TSharedRef<const IResourceSource>& Source, FProcessConfig& Out, FString& OutError);

/** As above for the config file at Path on disk, with relative paths resolved against Source. */
bool LoadProcessConfig(const FString& Path, const TSharedRef<const IResourceSource>& Source, FProcessConfig& Out, FString& OutError);

/** As above, with relative paths resolved against the default resource source (GetDefaultResourceSource). */
bool LoadProcessConfig(const FString& Path, FProcessConfig& Out, FString& OutError);

/** As above, with relative paths resolved against the loose folder ResourcesDirectory, for tests and for a configuration outside the plugin. */
bool LoadProcessConfig(const FString& Path, const FString& ResourcesDirectory, FProcessConfig& Out, FString& OutError);

/** Reads the config again from where Previous came from (the same file or source), with the same source. */
bool ReloadProcessConfig(const FProcessConfig& Previous, FProcessConfig& Out, FString& OutError);

/**
 * True when the modification time of Config.FilePath differs from Config.FileTimeStamp, also when the file is gone.
 * Always false for a config inside a TS config asset (no file on disk): the hot reload works with loose files only.
 */
bool HasProcessConfigChanged(const FProcessConfig& Config);

/** The sections whose hash differs between two configurations: the cached objects of these sections must be rebuilt. */
TArray<EProcessConfigSection> GetChangedSections(const FProcessConfig& Previous, const FProcessConfig& Current);

/** The layout entry of FNv1 or FNv2. */
const FProcessConfigLayout& GetLayout(const FProcessConfig& Config, bool bFNv2);

/** The layout of a texture request: the atlas size and the reprojection flag of the layout entry. */
UE::TextureSynthesis::Stylization::FTextureRequestLayout MakeTextureRequestLayout(const FProcessConfigLayout& Layout);

/** The folder of the layout's curvature generator kernels relative to the resource source: the folder of its manifest. */
FString GetCurvatureGeneratorKernelsDirectory(const FProcessConfigLayout& Layout);

/**
 * Loads the lighting preset of a layout at its atlas size with the curvature generator kernels of the layout's folder
 * (UE::TextureSynthesis::Baking::LoadCurvatureGeneratorKernels and the ReadLayerStackPreset overload that takes them). OutPresetIdentity
 * is the SHA-1 of the preset file as 40 lowercase hex digits, the value for FHeadLightingCacheOptions::PresetIdentity.
 * OutKernels is null when no visible layer uses the curvature generator. The function does not log.
 */
bool LoadLayoutLightingPreset(const IResourceSource& Source, const FProcessConfigLayout& Layout, UE::TextureSynthesis::Baking::FLayerStackSettings& OutSettings,
	TSharedPtr<const UE::TextureSynthesis::Baking::FCurvatureGeneratorKernels>& OutKernels, FString& OutPresetIdentity, FString& OutError);

/** A lighting preset as LoadLayoutLightingPreset returns it. Immutable; the model objects of a process share it. */
struct FLayoutLightingPreset
{
	UE::TextureSynthesis::Baking::FLayerStackSettings Settings;
	TSharedPtr<const UE::TextureSynthesis::Baking::FCurvatureGeneratorKernels> Kernels;
	/** SHA-1 of the preset file, the value for FHeadLightingCacheOptions::PresetIdentity. */
	FString Identity;
	/**
	 * The GPU copies of the stroke and bitmap images of Settings, made by the first bake and kept with the preset, the
	 * value for FHeadLightingCacheOptions::PresetImages. A cache: it does not change the preset.
	 */
	TSharedRef<UE::TextureSynthesis::Baking::FLayerStackGPUImages> GPUImages = MakeShared<UE::TextureSynthesis::Baking::FLayerStackGPUImages>();
};

/**
 * The lighting preset of a layout, loaded once per process and shared. The key is the source (its folder for loose
 * files; for a TS config asset its identity, and the entry serves only that source while it lives and is dropped after
 * it is freed), the preset file, the kernels manifest and the atlas size. The files are read again when the
 * modification time of the preset file or of the kernels manifest differs from the time at the load (loose files only),
 * and after ClearLayoutLightingPresets. A change of a mask or kernel file alone does not change these two times.
 * Returns null with a reason on failure; a failure is not kept.
 */
TSharedPtr<const FLayoutLightingPreset> GetLayoutLightingPreset(const TSharedRef<const IResourceSource>& Source, const FProcessConfigLayout& Layout, FString& OutError);

/** Drops every preset that GetLayoutLightingPreset holds, so that the next call reads the files again. Presets in use stay alive with their users. */
void ClearLayoutLightingPresets();

/**
 * Reads the two picker spaces of Config/picker_spaces.json of a resource source (format ts-picker-spaces, schema 1, blocks "skin"
 * and "lips"): mean_levels, basis_row_major, u1_levels, u2_levels, u3_levels, slices and app_resolution, which must equal
 * PickerAppSliceSize. Other keys of a block are descriptive and ignored. Numbers are the JSON doubles as written; the slice
 * bytes depend on every bit, so the file stores Python's shortest round-trip text. Each space must pass IsValidPickerSpace.
 */
bool LoadPickerSpaces(const IResourceSource& Source, const FString& RelativePath, FPickerSpace& OutSkin, FPickerSpace& OutLips, FString& OutError);

/** The pipeline settings of one layout: base stylization, lip feather and opacity with the requested color, lips on, reprojection per layout. */
UE::TextureSynthesis::Stylization::FStylizationPipelineSettings MakePipelineSettings(const FProcessConfig& Config, const FProcessConfigLayout& Layout, const FIntVector& LipRGB);
}
