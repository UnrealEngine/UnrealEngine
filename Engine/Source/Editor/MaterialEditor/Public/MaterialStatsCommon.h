// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "SceneTypes.h"
#include "GBufferInfo.h"
#include "RHIDefinitions.h"
#include "MaterialShared.h"
#include "Styling/SlateColor.h"

#define UE_API MATERIALEDITOR_API

/** custom resource material class used to mark the resource as used for shader stats extraction */
class FMaterialResourceStats : public FMaterialResource
{
public:
	FMaterialResourceStats() {}
	virtual ~FMaterialResourceStats() = default;

	FORCEINLINE UMaterial* GetMaterial()
	{
		return Material;
	}

	/**
	 * Should shaders compiled for this material be saved to disk?
	 */
	virtual bool IsPersistent() const override { return false; }

	/** Use preview settings when compiling material. Used to avoid culling nodes behind landscape weights. */
	virtual bool IsPreview() const override { return true; }

	/** Material resource stats never requires a synchronous compilation, otherwise opening up empty (newly created) material instance will block compiling default mat's shaders. */
	virtual bool RequiresSynchronousCompilation() const override { return false; }

	virtual bool IsUsedForMaterialStats() const override { return true; }

	/**
	 * The stats grid allocates one of these per (platform, quality level, derived material instance) just to report
	 * shader counts, and nothing reads insights back off them -- the code view reads the resource it took the full
	 * source from, which is a real material resource, not one of these.
	 */
	virtual bool ShouldWriteMaterialInsights() const override { return false; }

	/** True only for materials actually used with landscape, so nothing else pays for the landscape vertex
	 *  factory. r.MaterialEditor.IncludeLandscapePermutations forces it on for everything. */
	UE_API virtual bool IsUsedWithLandscape() const override;

	/** this will enable shader source extraction and pass paths to (eventual) offline shader compilers */
	UE_API virtual void SetupExtraCompilationSettings(FExtraShaderCompilerSettings& Settings) const override;
};

/** enumeration used to group shader platforms */
enum class EPlatformCategoryType : int32
{
	Desktop,
	Mobile,
	Console,

	Num
};

/** enumeration containing the "types" of used shaders to display statistics  */
enum class ERepresentativeShader
{
	FirstFragmentShader,
	StationarySurface = FirstFragmentShader,
	StationarySurfaceCSM,
	StationarySurfaceNPointLights,
	DynamicallyLitObject,
	RuntimeVirtualTextureOutput,
	UIDefaultFragmentShader,
	UIDynamicFragmentShader,
	LastFragmentShader = UIDynamicFragmentShader,

	FirstVertexShader,
	StaticMesh = FirstVertexShader,
	SkeletalMesh,
	SkinnedCloth,

	UIDefaultVertexShader,
	UIInstancedVertexShader,
	LastVertexShader = UIInstancedVertexShader,

	NaniteMesh,

	Num
};

/**
 * Which shader the stats report, as an identity that means the same thing on every platform. Not an
 * FShaderId, which pins the shader type and platform, so a row keyed by one would hold data in a single
 * column.
 *
 * Two kinds, distinguished by whether VertexFactoryTypeName is set:
 *
 *   mesh      a vertex factory plus a light map policy, which each column resolves to its own shader
 *             type via GetBasePassShaderTypeNameForPolicy.
 *   non-mesh  NonMeshShaderTypeName names the shader directly. Material shaders that belong to no
 *             vertex factory (Slate/UI, runtime virtual texture output) live on the material shader
 *             map itself, so there is nothing to resolve and the name is the same everywhere.
 */
struct FMaterialStatsPermutation
{
	/** FVertexFactoryType::GetFName of the factory to measure. None for a non-mesh permutation. */
	FName VertexFactoryTypeName;

	/** FShaderType::GetFName, set only when VertexFactoryTypeName is None. The two are alternatives. */
	FName NonMeshShaderTypeName;

	/** The light map policy, named as the base pass shader type macros spell it, for instance
	 *  FNoLightMapPolicy. Means the same thing on every platform, unlike the shader type it resolves to. */
	FName LightMapPolicyName;

	/** EMobileLocalLightSetting as an int, INDEX_NONE where the dimension does not exist. Part of the
	 *  registered mobile pixel shader type name, so it is part of the identity. */
	int32 MobileLocalLightSetting = INDEX_NONE;

	/** Which deferred pixel shader this is. A material can have both layouts compiled, so unlike the
	 *  mobile transmittance variants these cannot be told apart by probing the shader map. */
	EGBufferLayout GBufferLayout = GBL_Default;

	/** FVisualizeDim and friends. Left at 0; nothing distinguishes these yet. */
	int32 PermutationId = 0;

	bool IsNonMesh() const { return VertexFactoryTypeName.IsNone() && !NonMeshShaderTypeName.IsNone(); }

	bool operator==(const FMaterialStatsPermutation& Other) const
	{
		return VertexFactoryTypeName == Other.VertexFactoryTypeName
			&& NonMeshShaderTypeName == Other.NonMeshShaderTypeName
			&& LightMapPolicyName == Other.LightMapPolicyName
			&& MobileLocalLightSetting == Other.MobileLocalLightSetting
			&& GBufferLayout == Other.GBufferLayout
			&& PermutationId == Other.PermutationId;
	}

	friend uint32 GetTypeHash(const FMaterialStatsPermutation& Key)
	{
		return HashCombineFast(
			HashCombineFast(GetTypeHash(Key.VertexFactoryTypeName), GetTypeHash(Key.NonMeshShaderTypeName)),
			HashCombineFast(
				HashCombineFast(GetTypeHash(Key.LightMapPolicyName),
					HashCombineFast((uint32)Key.MobileLocalLightSetting, (uint32)Key.GBufferLayout)),
				(uint32)Key.PermutationId));
	}
};

/** class used for various stats utilities */
class FMaterialStatsUtils
{
public:
	struct FShaderInstructionsInfo
	{
		ERepresentativeShader ShaderType;
		FString ShaderDescription;
		int32 InstructionCount;
	};

	struct FRepresentativeShaderInfo
	{
		ERepresentativeShader ShaderType;
		FName ShaderName;
		FString ShaderDescription;

		FRepresentativeShaderInfo(const ERepresentativeShader _ShaderType, const FName _ShaderName, const FString& _StrDescription) :
			ShaderType(_ShaderType), ShaderName(_ShaderName), ShaderDescription(_StrDescription)
		{}
	};

public:
	/** call this to create an instance to FMaterialStats */
	static TSharedPtr<class FMaterialStats> CreateMaterialStats(class IMaterialEditor* MaterialEditor, const bool bShowMaterialInstancesMenu, const bool bAllowIgnoringCompilationErrors);

	/** utility functions that translate various enum values to strings */
	static FString MaterialQualityToString(const EMaterialQualityLevel::Type Quality);
	static FString MaterialQualityToShortString(const EMaterialQualityLevel::Type Quality);
	static EMaterialQualityLevel::Type StringToMaterialQuality(const FString& StrQuality);

	static FString GetPlatformTypeName(const EPlatformCategoryType InEnumValue);
	static FString ShaderPlatformTypeName(const EShaderPlatform PlatformID);

	/** Whether the Platform Stats panel offers ShaderPlatform: a shader format that compiles binaries is installed and the project targets the platform. */
	static bool CanCompileMaterialsForPlatform(const EShaderPlatform ShaderPlatform);

	/**
	* Gets instruction counts that best represent the likely usage of this material based on shading model and other factors.
	* @param Results - an array of descriptions to be populated
	*/
	MATERIALEDITOR_API static void GetRepresentativeInstructionCounts(TArray<FShaderInstructionsInfo>& Results, const class FMaterialResource* Target);

	MATERIALEDITOR_API static void GetRepresentativeShaderTypesAndDescriptions(TMap<FName, TArray<FRepresentativeShaderInfo>>& OutShaderTypeNameAndDescriptions, const class FMaterial* TargetMaterial);
	MATERIALEDITOR_API static void ExtractMatertialStatsInfo(EShaderPlatform ShaderPlatform, struct FShaderStatsInfo& OutInfo, const FMaterialResource* Target, const bool bShowAllStatistics, const FMaterialStatsPermutation& Permutation);

	/** Static mesh usage as authored on the asset, ignoring the material editor preview override. */
	static bool IsAuthoredUsedWithStaticMesh(const FMaterialResource* MaterialResource);

	static FSlateColor QualitySettingColor(const EMaterialQualityLevel::Type QualityType);
	static FSlateColor PlatformTypeColor(EPlatformCategoryType PlatformType);

	MATERIALEDITOR_API static bool IsPlatformOfflineCompilerAvailable(const EShaderPlatform ShaderPlatform);
	MATERIALEDITOR_API static void GetPlatformOfflineCompilerSettings(const EShaderPlatform ShaderPlatform, FExtraShaderCompilerSettings& SCSettings);
	MATERIALEDITOR_API static bool PlatformNeedsOfflineCompiler(const EShaderPlatform ShaderPlatform);
};

#undef UE_API
