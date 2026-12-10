// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "UObject/ObjectPtr.h"
#include "Engine/DataAsset.h"
#include "Engine/EngineTypes.h"
#include "Engine/TextureDefines.h"
#include "Materials/MaterialParameters.h"
#include "SceneTypes.h"
#include "MaterialBakeAsset.generated.h"

class UMaterialInterface;
class UTexture;

/** The type of value a parameter override sets. */
UENUM(meta = (PythonType))
enum class EMaterialBakeParameterType : uint8
{
	Scalar,
	Vector,
	Texture,
	StaticSwitch
};

/** Where a texture parameter value comes from. */
UENUM(meta = (PythonType))
enum class EMaterialBakeTextureSource : uint8
{
	/** A texture asset. */
	ExternalTexture,
	/** The output of another bake entry, referenced by its output Name. */
	BakeOutput
};

/** Precision of the baked pixels stored in the output texture's source data. */
UENUM(meta = (PythonType))
enum class EMaterialBakePixelFormat : uint8
{
	/** 8-bit per channel, BGRA. */
	BGRA8,
	/** float16 per channel. Used for normals / data maps to avoid banding. */
	RGBA16F
};

/**
 * A parameter value applied while baking or to a target material instance.
 *
 * Entry overrides take precedence over shared asset overrides for the same parameter.
 *
 * Static switch overrides require the base material's editor-only graph to compile a shader
 * permutation.
 */
USTRUCT(meta = (PythonType))
struct FMaterialBakeParameterOverride
{
	GENERATED_BODY()

	/**
	 * The parameter to set.
	 *
	 * For a parameter inside a material layer or blend, set Association to LayerParameter or
	 * BlendParameter and Index to the layer's position in the stack.
	 */
	UPROPERTY(EditAnywhere, Category = "Parameter")
	FMaterialParameterInfo Parameter;

	UPROPERTY(EditAnywhere, Category = "Parameter")
	EMaterialBakeParameterType Type = EMaterialBakeParameterType::Scalar;

	UPROPERTY(EditAnywhere, Category = "Parameter", meta = (EditCondition = "Type == EMaterialBakeParameterType::Scalar", EditConditionHides))
	float ScalarValue = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Parameter", meta = (EditCondition = "Type == EMaterialBakeParameterType::Vector", EditConditionHides))
	FLinearColor VectorValue = FLinearColor::Black;

	UPROPERTY(EditAnywhere, Category = "Parameter", meta = (EditCondition = "Type == EMaterialBakeParameterType::Texture", EditConditionHides))
	EMaterialBakeTextureSource TextureSource = EMaterialBakeTextureSource::ExternalTexture;

	UPROPERTY(EditAnywhere, Category = "Parameter", meta = (EditCondition = "Type == EMaterialBakeParameterType::Texture && TextureSource == EMaterialBakeTextureSource::ExternalTexture", EditConditionHides))
	TObjectPtr<UTexture> ExternalTexture = nullptr;

	/** The Name of an output produced by another entry. That entry is baked first. */
	UPROPERTY(EditAnywhere, Category = "Parameter", meta = (DisplayName = "Bake Output Name", GetOptions = "GetBakeOutputNames", EditCondition = "Type == EMaterialBakeParameterType::Texture && TextureSource == EMaterialBakeTextureSource::BakeOutput", EditConditionHides))
	FName BakeOutputName;

	UPROPERTY(EditAnywhere, Category = "Parameter", meta = (DisplayName = "Static Switch Value", EditCondition = "Type == EMaterialBakeParameterType::StaticSwitch", EditConditionHides))
	bool bStaticSwitchValue = false;
};

/** The size an output's material is rendered at. */
UENUM(meta = (PythonType))
enum class EMaterialBakeRenderSize : uint8
{
	/**
	 * Render at the output's Size.
	 *
	 * The cheapest mode, but each output texel takes a single sample of the material, so fine detail
	 * and hard mask edges alias, especially when the source textures are much larger than the output.
	 */
	OutputSize UMETA(DisplayName = "Output Size"),
	/** Request twice the output's Size on each axis, then resample down. */
	Supersample2x UMETA(DisplayName = "2x Supersample"),
	/** Request four times the output's Size on each axis, then resample down. */
	Supersample4x UMETA(DisplayName = "4x Supersample"),
	/** Render at RenderSize, whatever the output's Size. */
	Custom
};

/** How an output rendered at a different size from its texture is resampled to the texture's size. */
UENUM(meta = (PythonType))
enum class EMaterialBakeResampleFilter : uint8
{
	/**
	 * Average of the rendered texels each output texel covers, weighted by how much of each one it
	 * covers.
	 *
	 * Works for any pair of sizes; a plain average when the render size is a whole multiple.
	 */
	Box,
	/**
	 * The rendered texel at the center of each output texel.
	 *
	 * Matches how Texture Graph resizes, but aliases when downscaling because most rendered texels
	 * are skipped.
	 */
	Point
};

/** A destination texture channel, or None to leave a material output channel unwritten. */
UENUM(meta = (PythonType))
enum class EMaterialBakeTextureChannel : uint8
{
	None,
	R,
	G,
	B,
	A
};

/**
 * Routes the channels of one source material property into the output's texture channels.
 *
 * Each material output channel (R/G/B/A) selects the single texture channel it is written to,
 * or None.
 *
 * A material output channel may fan out to several texture channels by adding more mappings, but a
 * texture channel must not be written by more than one material output channel. There is no merge
 * function, so validation rejects that as an error.
 *
 * For single-value properties (Roughness, Metallic, Opacity, ...), use RTarget to choose
 * the destination texture channel. The details panel shows this as one "Value" row.
 */
USTRUCT(meta = (PythonType))
struct FMaterialBakeChannelMapping
{
	GENERATED_BODY()

	/** Which material property to sample. */
	UPROPERTY(EditAnywhere, Category = "Channel Mapping")
	TEnumAsByte<EMaterialProperty> SourceProperty = MP_BaseColor;

	/** Texture channel that this property's R output (or its value, for a single-value property) is written to. */
	UPROPERTY(EditAnywhere, Category = "Channel Mapping", meta = (DisplayName = "Material Output R written to Texture Channel"))
	EMaterialBakeTextureChannel RTarget = EMaterialBakeTextureChannel::None;

	/** Texture channel that this property's G output is written to. */
	UPROPERTY(EditAnywhere, Category = "Channel Mapping", meta = (DisplayName = "Material Output G written to Texture Channel"))
	EMaterialBakeTextureChannel GTarget = EMaterialBakeTextureChannel::None;

	/** Texture channel that this property's B output is written to. */
	UPROPERTY(EditAnywhere, Category = "Channel Mapping", meta = (DisplayName = "Material Output B written to Texture Channel"))
	EMaterialBakeTextureChannel BTarget = EMaterialBakeTextureChannel::None;

	/** Texture channel that this property's A output is written to. */
	UPROPERTY(EditAnywhere, Category = "Channel Mapping", meta = (DisplayName = "Material Output A written to Texture Channel"))
	EMaterialBakeTextureChannel ATarget = EMaterialBakeTextureChannel::None;
};

/**
 * A texture packed from material properties, with DefaultColor in unmapped channels.
 *
 * Compression determines the default buffer precision: float compression settings use RGBA16F;
 * other settings use BGRA8.
 *
 * Enable bOverrideBufferFormat to select precision independently of compression, for example
 * to retain float16 samples before compressing a normal map as BC5.
 */
USTRUCT(meta = (PythonType))
struct FMaterialBakeOutput
{
	GENERATED_BODY()

	/** Unique within the asset; referenceable for chaining and used as the created texture's name. */
	UPROPERTY(EditAnywhere, Category = "Output")
	FName Name;

	/**
	 * Size of the source image for the output texture in pixels.
	 *
	 * Note that the size of the final texture can be smaller than the source image, depending on
	 * the compression format and the limits of the target platform.
	 */
	UPROPERTY(EditAnywhere, Category = "Output")
	FIntPoint Size = FIntPoint(1024, 1024);

	/**
	 * The size the material is rendered at before it's resampled to Size.
	 *
	 * Supersampling renders at a whole multiple of Size. The multiple is reduced, with a warning, if
	 * either axis would otherwise exceed 16384.
	 */
	UPROPERTY(EditAnywhere, Category = "Output")
	EMaterialBakeRenderSize RenderSizeMode = EMaterialBakeRenderSize::OutputSize;

	/** The size the material is rendered at when RenderSizeMode is Custom. */
	UPROPERTY(EditAnywhere, Category = "Output", meta = (EditCondition = "RenderSizeMode == EMaterialBakeRenderSize::Custom", EditConditionHides))
	FIntPoint RenderSize = FIntPoint(1024, 1024);

	/** How rendered pixels are resampled to Size. */
	UPROPERTY(EditAnywhere, Category = "Output", meta = (EditCondition = "RenderSizeMode != EMaterialBakeRenderSize::OutputSize", EditConditionHides))
	EMaterialBakeResampleFilter ResampleFilter = EMaterialBakeResampleFilter::Box;

	UPROPERTY(EditAnywhere, Category = "Output")
	bool bSRGB = false;

	UPROPERTY(EditAnywhere, Category = "Output")
	TEnumAsByte<TextureCompressionSettings> Compression = TC_Default;

	/** Enable to set BufferFormat manually instead of deriving it from Compression. */
	UPROPERTY(EditAnywhere, Category = "Output")
	bool bOverrideBufferFormat = false;

	/**
	 * Precision of the baked pixels stored in the output texture's source data.
	 *
	 * Defaults to RGBA16F for float compression settings, otherwise BGRA8.
	 *
	 * Override to retain higher precision, for example RGBA16F before BC5 normal-map compression.
	 */
	UPROPERTY(EditAnywhere, Category = "Output", meta = (EditCondition = "bOverrideBufferFormat"))
	EMaterialBakePixelFormat BufferFormat = EMaterialBakePixelFormat::BGRA8;

	/** Enable to set LODGroup manually instead of deriving it from Compression. */
	UPROPERTY(EditAnywhere, Category = "Texture Settings")
	bool bOverrideLODGroup = false;

	/**
	 * Texture group of the created texture.
	 *
	 * Derived from Compression by default: TC_Normalmap uses CharacterNormalMap;
	 * other settings use Character.
	 */
	UPROPERTY(EditAnywhere, Category = "Texture Settings", meta = (DisplayName = "Texture Group", EditCondition = "bOverrideLODGroup"))
	TEnumAsByte<TextureGroup> LODGroup = TEXTUREGROUP_Character;

	/** Stream the created texture as a virtual texture. Needs virtual texturing enabled in the project. */
	UPROPERTY(EditAnywhere, Category = "Texture Settings")
	bool bVirtualTextureStreaming = false;

	UPROPERTY(EditAnywhere, Category = "Texture Settings")
	TEnumAsByte<TextureMipGenSettings> MipGenSettings = TMGS_FromTextureGroup;

	UPROPERTY(EditAnywhere, Category = "Texture Settings")
	TEnumAsByte<TextureAddress> AddressX = TA_Wrap;

	UPROPERTY(EditAnywhere, Category = "Texture Settings")
	TEnumAsByte<TextureAddress> AddressY = TA_Wrap;

	/**
	 * Keep this output in memory only as a chain intermediate.
	 *
	 * Buffer precision and sRGB still apply. Compression and mip settings are replaced by
	 * uncompressed storage without mips. Other texture settings use their defaults rather than
	 * this output's overrides.
	 */
	UPROPERTY(EditAnywhere, Category = "Output")
	bool bTransient = false;

	/** Fill color for channels that have no mapping. */
	UPROPERTY(EditAnywhere, Category = "Output")
	FColor DefaultColor = FColor(0, 0, 0, 255);

	UPROPERTY(EditAnywhere, Category = "Output")
	TArray<FMaterialBakeChannelMapping> Channels;
};

/**
 * A material instance created after the bake, set up to use the baked textures.
 *
 * Leave Parent empty to not create one.
 *
 * When the bake writes assets, the material instance is created or updated under the bake asset's
 * OutputPath. Otherwise it's a transient object like the in-memory textures.
 */
USTRUCT(meta = (PythonType))
struct FMaterialBakeTargetMaterial
{
	GENERATED_BODY()

	/**
	 * The material or material instance the created instance is a child of. Values that aren't set
	 * here come from it.
	 *
	 * Leave empty to not create an instance.
	 */
	UPROPERTY(EditAnywhere, Category = "Target Material")
	TObjectPtr<UMaterialInterface> Parent = nullptr;

	/**
	 * Name of the created instance.
	 *
	 * Unique among all outputs and target materials.
	 */
	UPROPERTY(EditAnywhere, Category = "Target Material")
	FName Name;

	/**
	 * Copy the values of all scalar and vector parameters from the entry's source material, for the
	 * parameters that Parent also has.
	 *
	 * Useful when Parent uses the baked textures but shares tuning parameters, such as tiling or
	 * intensity, with the source material.
	 *
	 * Values come from the source material itself, not the bake's parameter overrides. A value is set on
	 * the instance only if it differs from Parent's, so the instance keeps following Parent for the rest.
	 *
	 * Texture and static switch parameters are not copied; list any you need in ParametersToCopy.
	 */
	UPROPERTY(EditAnywhere, Category = "Target Material")
	bool bCopyAllNumericalParameters = false;

	/**
	 * Parameters to copy from the entry's source material.
	 *
	 * Scalar, vector, texture, static switch and static component mask parameters are supported.
	 *
	 * A static value is set only if it differs from Parent's, since it compiles a new permutation. That
	 * needs Parent's base material to have its editor-only graph.
	 */
	UPROPERTY(EditAnywhere, Category = "Target Material")
	TArray<FMaterialParameterInfo> ParametersToCopy;

	/**
	 * Values set on the instance, after any copied parameters.
	 *
	 * Static switch values need Parent's base material to have its editor-only graph, to compile the
	 * new permutation.
	 */
	UPROPERTY(EditAnywhere, Category = "Target Material")
	TArray<FMaterialBakeParameterOverride> ParameterValues;
};

/** A source material, its bake-time overrides, and the outputs and optional target instance to create. */
USTRUCT(meta = (PythonType))
struct FMaterialBakeEntry
{
	GENERATED_BODY()

	/** Required and unique within the asset; identifies this entry in selections, material overrides, and diagnostics. */
	UPROPERTY(EditAnywhere, Category = "Entry")
	FName Name;

	/** Material to bake. */
	UPROPERTY(EditAnywhere, Category = "Entry")
	TObjectPtr<UMaterialInterface> Material = nullptr;

	/** Parameter values for this entry. These replace the asset's overrides for the same parameter. */
	UPROPERTY(EditAnywhere, Category = "Entry")
	TArray<FMaterialBakeParameterOverride> ParameterOverrides;

	UPROPERTY(EditAnywhere, Category = "Entry", meta = (TitleProperty = "Name"))
	TArray<FMaterialBakeOutput> Outputs;

	/** Optional material instance to create from the baked textures. */
	UPROPERTY(EditAnywhere, Category = "Entry")
	FMaterialBakeTargetMaterial TargetMaterial;
};

/**
 * Defines source materials, parameter overrides, and packed texture outputs for material baking.
 *
 * Entries may reference each other's outputs by name for chained bakes; execution resolves the
 * order by topological sort.
 *
 * Scripts can create one in memory (unreal.new_object), fill it in and bake it without creating any
 * package; see UMaterialBakeLibrary.
 */
UCLASS(EditInlineNew, MinimalAPI, meta = (PythonType))
class UMaterialBakeAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	/** Content path for output texture assets and target material instances. Uses /Game when empty. */
	UPROPERTY(EditAnywhere, Category = "Material Bake", meta = (ContentDir))
	FDirectoryPath OutputPath;

	/** Parameter values shared by every entry, e.g. a static switch that puts the materials in baking mode. */
	UPROPERTY(EditAnywhere, Category = "Material Bake")
	TArray<FMaterialBakeParameterOverride> ParameterOverrides;

	UPROPERTY(EditAnywhere, Category = "Material Bake", meta = (TitleProperty = "Name"))
	TArray<FMaterialBakeEntry> Entries;

	/** Run the bake now, creating/updating the output textures and target materials. */
	UFUNCTION(CallInEditor, Category = "Material Bake", meta = (PythonCallable))
	void Bake();

	/** Map a compression setting to the buffer format it implies (float classes -> RGBA16F, else BGRA8). */
	static EMaterialBakePixelFormat BufferFormatFromCompression(TextureCompressionSettings Compression);

	/** Map a compression setting to the default texture group (TC_Normalmap -> CharacterNormalMap, else Character). */
	static TextureGroup LODGroupFromCompression(TextureCompressionSettings Compression);

	/**
	 * Number of channels a material property provides.
	 *
	 * A single-value property is copied into R, G and B, so it reports 3 here; use
	 * IsSingleValueProperty to tell it apart from a color.
	 */
	static int32 GetNumReadableChannels(EMaterialProperty Property);

	/** Whether a material property is a single value (Roughness, Metallic, Opacity, ...) rather than a vector. */
	static bool IsSingleValueProperty(EMaterialProperty Property);

	/**
	 * The name the Material Editor shows for a material property, such as "Base Color", or "Clear Coat" for Custom Data 0 with the Clear Coat shading model.
	 *
	 * Without a material, this is the name a new surface material shows.
	 */
	static FText GetPropertyDisplayName(EMaterialProperty Property, const UMaterialInterface* Material);

	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
#endif

private:
	/** The Name of every output of every entry. Found by name as the GetOptions of a parameter override's BakeOutputName. */
	UFUNCTION()
	TArray<FName> GetBakeOutputNames() const;

	/** Refresh every output's derived BufferFormat and LODGroup from its Compression, unless they are overridden. */
	void SyncDerivedOutputSettings();

	/** Clear the G/B/A targets of single-value mappings, which the details panel doesn't show. */
	void ClearHiddenChannelTargets();
};
