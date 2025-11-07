// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialValidationLibrary.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialLayersFunctions.h"
#include "MaterialShared.h"
#include "MaterialValidationConfig.h"
#include "MaterialValidationGroup.h"
#include "MaterialValidationModule.h"
#include "Misc/ScopedSlowTask.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialValidationLibrary)

#define LOCTEXT_NAMESPACE "MaterialValidation"

namespace MaterialValidationLibrary {

/** Base material data necessary to calculate permutation id. */
struct FMaterialPermutationData
{
	/** Infos required to request per material instance static switch values. */
	TArray<FMaterialParameterInfo> StaticSwitchParameterInfo;
	/** Infos required to request per material instance component mask values. */
	TArray<FMaterialParameterInfo> ComponentMaskParameterInfo;
	/** Hash of all static switch and component mask GUIDs. */
	uint32 StaticPropertyLayoutHash;
};

/** Build the FMaterialPermutationData for a UMaterial. */
static void BuildPermutationData(UMaterial const& InBaseMaterial, FMaterialPermutationData& OutPermutationData)
{
	TArray<FGuid> StaticSwitchGuids;
	InBaseMaterial.GetAllStaticSwitchParameterInfo(OutPermutationData.StaticSwitchParameterInfo, StaticSwitchGuids);
	
	TArray<FGuid> ComponentMaskGuids;
	InBaseMaterial.GetAllStaticComponentMaskParameterInfo(OutPermutationData.ComponentMaskParameterInfo, ComponentMaskGuids);

	OutPermutationData.StaticPropertyLayoutHash = HashCombine(GetTypeHash(StaticSwitchGuids), GetTypeHash(ComponentMaskGuids));
}

/** 
 * Initialize the FMaterialInstanceBasePropertyOverrides values (but not override flags) from a material.
 * We only consider the parts of FMaterialInstanceBasePropertyOverrides that trigger shader permutations.
 * We could use a more compact struct with only these parts, but we just reuse a sparse part of this existing struct.
 */
static FMaterialInstanceBasePropertyOverrides InitRelevantBaseProperties(UMaterialInterface const& InMaterial)
{
	FMaterialInstanceBasePropertyOverrides BaseProperties;
	BaseProperties.OpacityMaskClipValue = InMaterial.GetOpacityMaskClipValue();
	BaseProperties.BlendMode = InMaterial.GetBlendMode();
	BaseProperties.ShadingModel = InMaterial.GetShadingModels().GetFirstShadingModel();
	BaseProperties.DitheredLODTransition = InMaterial.IsDitheredLODTransition();
	BaseProperties.bCastDynamicShadowAsMasked = InMaterial.GetCastDynamicShadowAsMasked();
	BaseProperties.TwoSided = InMaterial.IsTwoSided();
	BaseProperties.bIsThinSurface = InMaterial.IsThinSurface();
	BaseProperties.bOutputTranslucentVelocity = InMaterial.IsTranslucencyWritingVelocity();
	BaseProperties.bHasPixelAnimation = InMaterial.HasPixelAnimation();
	BaseProperties.bEnableTessellation = InMaterial.IsTessellationEnabled();
	BaseProperties.UsageFlags = InMaterial.GetUsageFlags();
	return BaseProperties;
}

/** Copy the relevant parts of the FMaterialInstanceBasePropertyOverrides struct from the value stored on the Material Instance. */
static FMaterialInstanceBasePropertyOverrides InitRelevantBasePropertyOverrides(UMaterialInstance const& InMaterialInstance)
{
	FMaterialInstanceBasePropertyOverrides BasePropertyOverrides;
	BasePropertyOverrides.bOverride_OpacityMaskClipValue = InMaterialInstance.BasePropertyOverrides.bOverride_OpacityMaskClipValue;
	BasePropertyOverrides.OpacityMaskClipValue = InMaterialInstance.BasePropertyOverrides.OpacityMaskClipValue;
	BasePropertyOverrides.bOverride_BlendMode = InMaterialInstance.BasePropertyOverrides.bOverride_BlendMode;
	BasePropertyOverrides.BlendMode = InMaterialInstance.BasePropertyOverrides.BlendMode;
	BasePropertyOverrides.bOverride_ShadingModel = InMaterialInstance.BasePropertyOverrides.bOverride_ShadingModel;
	BasePropertyOverrides.ShadingModel = InMaterialInstance.BasePropertyOverrides.ShadingModel;
	BasePropertyOverrides.bOverride_DitheredLODTransition = InMaterialInstance.BasePropertyOverrides.bOverride_DitheredLODTransition;
	BasePropertyOverrides.DitheredLODTransition = InMaterialInstance.BasePropertyOverrides.DitheredLODTransition;
	BasePropertyOverrides.bCastDynamicShadowAsMasked = InMaterialInstance.BasePropertyOverrides.bCastDynamicShadowAsMasked;
	BasePropertyOverrides.bOverride_CastDynamicShadowAsMasked = InMaterialInstance.BasePropertyOverrides.bOverride_CastDynamicShadowAsMasked;
	BasePropertyOverrides.bOverride_TwoSided = InMaterialInstance.BasePropertyOverrides.bOverride_TwoSided;
	BasePropertyOverrides.TwoSided = InMaterialInstance.BasePropertyOverrides.TwoSided;
	BasePropertyOverrides.bOverride_bIsThinSurface = InMaterialInstance.BasePropertyOverrides.bOverride_bIsThinSurface;
	BasePropertyOverrides.bIsThinSurface = InMaterialInstance.BasePropertyOverrides.bIsThinSurface;
	BasePropertyOverrides.bOverride_OutputTranslucentVelocity = InMaterialInstance.BasePropertyOverrides.bOverride_OutputTranslucentVelocity;
	BasePropertyOverrides.bOutputTranslucentVelocity = InMaterialInstance.BasePropertyOverrides.bOutputTranslucentVelocity;
	BasePropertyOverrides.bOverride_bHasPixelAnimation = InMaterialInstance.BasePropertyOverrides.bOverride_bHasPixelAnimation;
	BasePropertyOverrides.bHasPixelAnimation = InMaterialInstance.BasePropertyOverrides.bHasPixelAnimation;
	BasePropertyOverrides.bOverride_bEnableTessellation = InMaterialInstance.BasePropertyOverrides.bOverride_bEnableTessellation;
	BasePropertyOverrides.bEnableTessellation = InMaterialInstance.BasePropertyOverrides.bEnableTessellation;
	BasePropertyOverrides.bOverride_UsageFlags = InMaterialInstance.BasePropertyOverrides.bOverride_UsageFlags;
	BasePropertyOverrides.UsageFlags = InMaterialInstance.BasePropertyOverrides.UsageFlags;
	return BasePropertyOverrides;
}

/** Return a hash built from the relevant FMaterialInstanceBasePropertyOverrides values (but not override flags). */
static uint32 BuildBasePropertiesHash(FMaterialInstanceBasePropertyOverrides const& InBaseProperties)
{
	const uint8 PackedBools = 
		(InBaseProperties.TwoSided ? 1 << 0 : 0) |
		(InBaseProperties.bIsThinSurface ? 1 << 1 : 0) |
		(InBaseProperties.DitheredLODTransition ? 1 << 2 : 0) |
		(InBaseProperties.bCastDynamicShadowAsMasked ? 1 << 3 : 0) |
		(InBaseProperties.bOutputTranslucentVelocity ? 1 << 4 : 0) |
		(InBaseProperties.bHasPixelAnimation ? 1 << 5 : 0) |
		(InBaseProperties.bEnableTessellation ? 1 << 6 : 0);

	uint32 Hash = GetTypeHash(PackedBools);
	Hash = HashCombineFast(Hash, GetTypeHash(InBaseProperties.OpacityMaskClipValue));
	Hash = HashCombineFast(Hash, GetTypeHash(InBaseProperties.BlendMode));
	Hash = HashCombineFast(Hash, GetTypeHash(InBaseProperties.ShadingModel));
	Hash = HashCombineFast(Hash, GetTypeHash(InBaseProperties.UsageFlags));
	return Hash;
}

/** Return a hash built from any material layer settings on a material. */
static uint32 BuildLayerHash(UMaterialInterface const& InMaterial)
{
	FMaterialLayersFunctions MaterialLayers;
	if (InMaterial.GetMaterialLayers(MaterialLayers))
	{
		return GetTypeHash(MaterialLayers.GetStaticPermutationString());
	}
	return 0;
}

/** Return a hash built for a material or material instance which will match for all instances that generate the same shader permutations. */
static uint32 BuildPermutationHash(FMaterialInstanceBasePropertyOverrides const& InBaseProperties, TConstArrayView<uint32> InStaticSwitchValues, TConstArrayView<uint32> InComponentMaskValues, uint32 InMaterialLayerHash)
{
	uint32 Hash = BuildBasePropertiesHash(InBaseProperties);
	for (uint32 Value : InStaticSwitchValues)
	{
		Hash = HashCombineFast(Hash, GetTypeHash(Value));
	} 
	for (uint32 Value : InComponentMaskValues)
	{
		Hash = HashCombineFast(Hash, GetTypeHash(Value));
	}
	Hash = HashCombineFast(Hash, InMaterialLayerHash);
	return Hash;
}

/** 
 * Get the (non-deduplicated) number of shaders that a single material will generat. 
 * Note: This is only calculated for the current (editor) platform and probably contains debug shaders that aren't cooked.
 */
static int32 GetShaderCount(UMaterialInterface const& InMaterial)
{
	// todo: GetShaderTypes() isn't const, but maybe could be?
	TArray<FDebugShaderTypeInfo> ShaderInfos;
	(const_cast<UMaterialInterface&>(InMaterial)).GetShaderTypes(GMaxRHIShaderPlatform, nullptr, ShaderInfos);

	int NumShaders = 0;
	for (FDebugShaderTypeInfo const& ShaderInfo : ShaderInfos)
	{
		NumShaders += ShaderInfo.ShaderTypes.Num();
		for (FDebugShaderPipelineInfo const& PipelineInfo : ShaderInfo.Pipelines)
		{
			NumShaders += PipelineInfo.ShaderTypes.Num();
		}
	}
	return NumShaders;
}

/** Extract AssetData from a UMaterial object. */
static void GetAssetData(
	UMaterial const& InMaterial, 
	FMaterialPermutationData const& InPermutationData, 
	FMaterialValidationAssetData_Material& OutAssetData)
{
	// Gather static switches.
	{
		const uint32 StaticSwitchNum = InPermutationData.StaticSwitchParameterInfo.Num();
		const uint32 StaticSwitchBitArrayDwordNum = (StaticSwitchNum + 31) / 32;
		OutAssetData.StaticSwitchValues.AddZeroed(StaticSwitchBitArrayDwordNum);

		for (uint32 Index = 0; Index < StaticSwitchNum; ++Index)
		{
			FMaterialParameterMetadata Meta;
			const bool bValid = InMaterial.GetParameterValue(EMaterialParameterType::StaticSwitch, InPermutationData.StaticSwitchParameterInfo[Index], Meta);
			const bool bValue = bValid && Meta.Value.AsStaticSwitch();
			if (bValue)
			{
				const uint32 BitArrayIndex = Index / 32;
				const uint32 BitIndex = Index % 32;
				OutAssetData.StaticSwitchValues[BitArrayIndex] |= 1 << BitIndex;
			}
		}
	}

	// Gather static component masks.
	{
		const uint32 ComponentMaskNum = InPermutationData.ComponentMaskParameterInfo.Num();
		const uint32 ComponentMaskBitArrayDwordNum = ((ComponentMaskNum * 4) + 31) / 32;
		OutAssetData.ComponentMaskValues.AddZeroed(ComponentMaskBitArrayDwordNum);

		for (uint32 Index = 0; Index < ComponentMaskNum; ++Index)
		{
			FMaterialParameterMetadata Meta;
			const bool bValid = InMaterial.GetParameterValue(EMaterialParameterType::StaticComponentMask, InPermutationData.ComponentMaskParameterInfo[Index], Meta);
			const FStaticComponentMaskValue Value = bValid ? Meta.Value.AsStaticComponentMask() : FStaticComponentMaskValue();
			const uint32 ValueMask = (Value.R ? 1 : 0) | (Value.G ? 2 : 0) | (Value.B ? 4 : 0) | (Value.A ? 8 : 0);

			if (ValueMask)
			{
				const uint32 BitArrayIndex = Index / 8;
				const uint32 BitIndex = (Index * 4) % 32;
				OutAssetData.ComponentMaskValues[BitArrayIndex] |= ValueMask << BitIndex;
			}
		}
	}

	OutAssetData.BaseProperties = InitRelevantBaseProperties(InMaterial);

	OutAssetData.MaterialLayerHash = BuildLayerHash(InMaterial);
	
	OutAssetData.StaticPropertyLayoutHash = InPermutationData.StaticPropertyLayoutHash;
	OutAssetData.PermutationHash = BuildPermutationHash(OutAssetData.BaseProperties, OutAssetData.StaticSwitchValues, OutAssetData.ComponentMaskValues, OutAssetData.MaterialLayerHash);
	OutAssetData.ShaderCount = GetShaderCount(InMaterial);
}

/** Extract AssetData from a UMaterialInstance object. */
static void GetAssetData(
	UMaterialInstance const& InMaterialInstance, 
	UMaterialInterface const& InParentMaterial, 
	FMaterialPermutationData const& InPermutationData,
	FMaterialValidationAssetData_MaterialInstance& OutAssetData)
{
	// We collect the static switch and component mask values to create the
	// permutation hash but only store the overridden values to the asset data.
	TArray<uint32> StaticSwitchValues;
	TArray<uint32> ComponentMaskValues;

	// Gather static switches.
	{
		const uint32 StaticSwitchNum = InPermutationData.StaticSwitchParameterInfo.Num();
		const uint32 StaticSwitchBitArrayDwordNum = (StaticSwitchNum + 31) / 32;
		OutAssetData.StaticSwitchOverrideMask.AddZeroed(StaticSwitchBitArrayDwordNum);
		OutAssetData.StaticSwitchOverrideValues.AddZeroed(StaticSwitchBitArrayDwordNum);
		StaticSwitchValues.AddZeroed(StaticSwitchBitArrayDwordNum);

		for (uint32 Index = 0; Index < StaticSwitchNum; ++Index)
		{
			FMaterialParameterMetadata InstanceMeta;
			const bool bInstanceValid = InMaterialInstance.GetParameterValue(EMaterialParameterType::StaticSwitch, InPermutationData.StaticSwitchParameterInfo[Index], InstanceMeta);
			const bool Value = bInstanceValid && InstanceMeta.Value.AsStaticSwitch();

			FMaterialParameterMetadata ParentMeta;
			const bool bBaseValid = InParentMaterial.GetParameterValue(EMaterialParameterType::StaticSwitch, InPermutationData.StaticSwitchParameterInfo[Index], ParentMeta);
			const bool ParentValue = bBaseValid && ParentMeta.Value.AsStaticSwitch();

			const uint32 BitArrayIndex = Index / 32;
			const uint32 BitIndex = Index % 32;

			if (Value)
			{
				StaticSwitchValues[BitArrayIndex] |= Value << BitIndex;
			}
			if (Value != ParentValue)
			{
				OutAssetData.StaticSwitchOverrideMask[BitArrayIndex] |= 1 << BitIndex;
				OutAssetData.StaticSwitchOverrideValues[BitArrayIndex] |= Value << BitIndex;
			}
		}
	}

	// Gather static component masks.
	{
		const uint32 ComponentMaskNum = InPermutationData.ComponentMaskParameterInfo.Num();
		const uint32 ComponentMaskBitValueArrayDwordNum = ((ComponentMaskNum * 4) + 31) / 32;
		OutAssetData.ComponentMaskOverrideValues.AddZeroed(ComponentMaskBitValueArrayDwordNum);
		OutAssetData.ComponentMaskOverrideMask.AddZeroed(ComponentMaskBitValueArrayDwordNum);
		ComponentMaskValues.AddZeroed(ComponentMaskBitValueArrayDwordNum);

		for (uint32 Index = 0; Index < ComponentMaskNum; ++Index)
		{
			FMaterialParameterMetadata InstanceMeta;
			const bool bInstanceValid = InMaterialInstance.GetParameterValue(EMaterialParameterType::StaticComponentMask, InPermutationData.ComponentMaskParameterInfo[Index], InstanceMeta);
			const FStaticComponentMaskValue Value = bInstanceValid ? InstanceMeta.Value.AsStaticComponentMask() : FStaticComponentMaskValue();
			const uint32 ValueMask = (Value.R ? 1 : 0) | (Value.G ? 2 : 0) | (Value.B ? 4 : 0) | (Value.A ? 8 : 0);

			FMaterialParameterMetadata ParentMeta;
			const bool bParentValid = InParentMaterial.GetParameterValue(EMaterialParameterType::StaticComponentMask, InPermutationData.ComponentMaskParameterInfo[Index], ParentMeta);
			const FStaticComponentMaskValue ParentValue = bParentValid ? ParentMeta.Value.AsStaticComponentMask() : FStaticComponentMaskValue();

			const uint32 BitArrayIndex = Index / 8;
			const uint32 BitIndex = (Index * 4) % 32;

			if (ValueMask)
			{
				ComponentMaskValues[BitArrayIndex] |= ValueMask << BitIndex;
			}
			if (Value != ParentValue)
			{
				OutAssetData.ComponentMaskOverrideMask[BitArrayIndex] |= 0xf << BitIndex;
				OutAssetData.ComponentMaskOverrideValues[BitArrayIndex] |= ValueMask << BitIndex;
			}
		}
	}

	FMaterialInstanceBasePropertyOverrides BaseProperties = InitRelevantBaseProperties(InMaterialInstance);
	OutAssetData.BasePropertyOverrides = InitRelevantBasePropertyOverrides(InMaterialInstance);

	OutAssetData.MaterialLayerHash = BuildLayerHash(InMaterialInstance);
	
	OutAssetData.PermutationHash = BuildPermutationHash(BaseProperties, StaticSwitchValues, ComponentMaskValues, OutAssetData.MaterialLayerHash);
	OutAssetData.ShaderCount = GetShaderCount(InMaterialInstance);
}

/** Build hash for a material instance which will match for all instances that generate the same shader permutations. */
static uint32 BuildPermutationHash(UMaterialInstanceConstant const& InMaterialInstance, UMaterial const& InBaseMaterial)
{
	FMaterialPermutationData PermutationData;
	BuildPermutationData(InBaseMaterial, PermutationData);

	FMaterialValidationAssetData_MaterialInstance InstanceAssetData;
	GetAssetData(InMaterialInstance, *InMaterialInstance.Parent, PermutationData, InstanceAssetData);

	return InstanceAssetData.PermutationHash;
}

/** Apply overrides for bit mask arrays such as those used by static switch and component masks. */
static void ApplyBitMaskOverrides(TConstArrayView<uint32> InParentValues, TConstArrayView<uint32> InChildOverridesMasks, TConstArrayView<uint32> InChildOverrideValues, TArrayView<uint32> OutValues)
{
	const int32 NumDwords = InParentValues.Num();
	check(NumDwords == InChildOverridesMasks.Num() && NumDwords == InChildOverrideValues.Num() && NumDwords == OutValues.Num());

	for (int32 Index = 0; Index < NumDwords; ++Index)
	{
		OutValues[Index] = (InParentValues[Index] & ~InChildOverridesMasks[Index]) | (InChildOverridesMasks[Index] & InChildOverrideValues[Index]);
	}
}

/** Apply material base property overrides to generate the child base property values from the parent values and the child overrides. */
static void ApplyBasePropertyOverrides(FMaterialInstanceBasePropertyOverrides const& InParentBaseProperties, FMaterialInstanceBasePropertyOverrides const& InChildBasePropertyOverrides, FMaterialInstanceBasePropertyOverrides& OutBaseProperties)
{
	OutBaseProperties.TwoSided = InChildBasePropertyOverrides.bOverride_TwoSided ? InChildBasePropertyOverrides.TwoSided : InParentBaseProperties.TwoSided;
	OutBaseProperties.bIsThinSurface = InChildBasePropertyOverrides.bOverride_bIsThinSurface ? InChildBasePropertyOverrides.bIsThinSurface : InParentBaseProperties.bIsThinSurface;
	OutBaseProperties.DitheredLODTransition = InChildBasePropertyOverrides.bOverride_DitheredLODTransition ? InChildBasePropertyOverrides.DitheredLODTransition : InParentBaseProperties.DitheredLODTransition;
	OutBaseProperties.bCastDynamicShadowAsMasked = InChildBasePropertyOverrides.bOverride_CastDynamicShadowAsMasked ? InChildBasePropertyOverrides.bCastDynamicShadowAsMasked : InParentBaseProperties.bCastDynamicShadowAsMasked;
	OutBaseProperties.bOutputTranslucentVelocity = InChildBasePropertyOverrides.bOverride_OutputTranslucentVelocity ? InChildBasePropertyOverrides.bOutputTranslucentVelocity : InParentBaseProperties.bOutputTranslucentVelocity;
	OutBaseProperties.bHasPixelAnimation = InChildBasePropertyOverrides.bOverride_bHasPixelAnimation ? InChildBasePropertyOverrides.bHasPixelAnimation : InParentBaseProperties.bHasPixelAnimation;
	OutBaseProperties.bEnableTessellation = InChildBasePropertyOverrides.bOverride_bEnableTessellation ? InChildBasePropertyOverrides.bEnableTessellation : InParentBaseProperties.bEnableTessellation;
	OutBaseProperties.BlendMode = InChildBasePropertyOverrides.bOverride_BlendMode ? InChildBasePropertyOverrides.BlendMode : InParentBaseProperties.BlendMode;
	OutBaseProperties.ShadingModel = InChildBasePropertyOverrides.bOverride_ShadingModel ? InChildBasePropertyOverrides.ShadingModel : InParentBaseProperties.ShadingModel;
	OutBaseProperties.OpacityMaskClipValue = InChildBasePropertyOverrides.bOverride_OpacityMaskClipValue ? InChildBasePropertyOverrides.OpacityMaskClipValue : InParentBaseProperties.OpacityMaskClipValue;
	OutBaseProperties.UsageFlags = (InParentBaseProperties.UsageFlags & ~InChildBasePropertyOverrides.bOverride_UsageFlags) | (InChildBasePropertyOverrides.bOverride_UsageFlags & InChildBasePropertyOverrides.UsageFlags);
}

/** Gather all search and exclude directory paths for a group. */
static void GetSearchPaths(UMaterialValidationGroup const& InGroup, TArray<FString>& OutPaths, TArray<FString>& OutExcludePaths)
{
	for (FDirectoryPath Path : InGroup.MaterialPaths)
	{
		OutPaths.Add(Path.Path);
	}

	for (FDirectoryPath Path : InGroup.MaterialExcludePaths)
	{
		OutExcludePaths.Add(Path.Path);
	}

	if (InGroup.bAddProjectPath)
	{
		OutPaths.Add(TEXT("/Game/"));

		//todo: Expose UEditorValidatorSubsystem::ExcludedDirectories and skip them all.
		OutExcludePaths.Add(TEXT("/Game/Developers/"));
	}

	if (InGroup.bAddProjectPluginPaths)
	{
		IPluginManager& PluginManager = IPluginManager::Get();
		TArray<TSharedRef<IPlugin>> Plugins = PluginManager.GetDiscoveredPlugins();
		for (TSharedRef<IPlugin> const& Plugin : Plugins)
		{
			if (Plugin->CanContainContent())
			{
				if (FPaths::IsUnderDirectory(Plugin->GetContentDir(), FPaths::ProjectDir()))
				{
					OutPaths.Add(FString::Printf(TEXT("/%s/"), *Plugin->GetName()));
				}
			}
		}
	}
}

/** Returns true if the PackagePath is found under any of the paths in the InPaths array. */
static bool IsPackageInPaths(FString const& PackagePath, TConstArrayView<FString> InPaths)
{
	for (FString const& Path : InPaths)
	{
		if (PackagePath.StartsWith(Path))
		{
			return true;
		}
	}
	return false;
}

/** Gather all assets of a given class using the given search and exclued paths. */
static void GetAssetsFromSearchPaths(UClass* InClass, TConstArrayView<FString> InSearchPaths, TConstArrayView<FString> InExcludePaths, TArray<FAssetData>& OutAssetDatas)
{
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");

	for (FString const& SearchPath : InSearchPaths)
	{
		FARFilter Filter;
		Filter.PackagePaths.Add(*SearchPath);
		Filter.ClassPaths.Add(InClass->GetClassPathName());
		Filter.bRecursivePaths = true;

		const int32 BaseAddedIndex = OutAssetDatas.Num();
		AssetRegistryModule.Get().GetAssets(Filter, OutAssetDatas);

		// FARFilter doesn't support exclude paths. So we have to manually prune :(
		TArray<FString> RelevantExcludePaths;
		for (FString const& ExcludePath : InExcludePaths)
		{
			if (ExcludePath.StartsWith(SearchPath))
			{
				RelevantExcludePaths.Add(ExcludePath);
			}
		}
		if (RelevantExcludePaths.Num() > 0)
		{
			for (int32 Index = OutAssetDatas.Num() - 1; Index >= BaseAddedIndex; --Index)
			{
				FAssetData const& AssetData = OutAssetDatas[Index];
				FString PackagePath = AssetData.PackagePath.ToString();
				if (IsPackageInPaths(PackagePath, RelevantExcludePaths))
				{
					OutAssetDatas.RemoveAtSwap(Index, 1, EAllowShrinking::No);
				}
			}
		}
	}
}

/** Convert a string path to a FSoftObjectPath taking into account any asset redirectors. */
static FSoftObjectPath ConvertStringPathToSoftObjectPath(FString const& InAssetPath)
{
	FSoftObjectPath CurrentPath(InAssetPath);

	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	const int32 MaxRedirects = 10;
	for (int32 RedirectDepth = 0; RedirectDepth < MaxRedirects; ++RedirectDepth)
	{
		FAssetData AssetData = AssetRegistry.GetAssetByObjectPath(CurrentPath);
		if (!AssetData.IsValid())
		{
			break;
		}

		if (!AssetData.IsRedirector())
		{
			break;
		}

		FString RedirectedPath;
		if (!AssetData.GetTagValue("DestinationObject", RedirectedPath))
		{
			break;
		}

		CurrentPath = FSoftObjectPath(RedirectedPath);
	}

	return CurrentPath;
}

/** 
 * Load the instance hierarchy for a material and add all permutations to the FMaterialValidationDesc. 
 * This is potentially very slow for a material with many references that may also load/compile textures etc.
 */
static void LoadMaterialInstanceConstants(UMaterial const& InMaterial, TArray<UMaterialInstanceConstant*>& OutMaterialInstances)
{
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	const FAssetData MaterialAssetData = AssetRegistry.GetAssetByObjectPath(InMaterial.GetPathName());
	if (!MaterialAssetData.IsValid())
	{
		return;
	}

	TQueue<FName> ToVisit;
	ToVisit.Enqueue(MaterialAssetData.PackageName);
	TSet<FName> VisitedPackages;

	while (!ToVisit.IsEmpty())
	{
		FName CurrentPackageName;
		ToVisit.Dequeue(CurrentPackageName);

		TArray<FName> ReferencerPackageNames;
		AssetRegistry.GetReferencers(CurrentPackageName, ReferencerPackageNames);

		for (const FName& PackageName : ReferencerPackageNames)
		{
			TArray<FAssetData> AssetDatas;
			AssetRegistry.GetAssetsByPackageName(PackageName, AssetDatas, true);

			for (FAssetData const& AssetData : AssetDatas)
			{
				if (!AssetData.IsValid())
				{
					continue;
				}
				if (!AssetData.IsInstanceOf(UMaterialInstanceConstant::StaticClass()))
				{
					continue;
				}
				if (VisitedPackages.Contains(PackageName))
				{
					continue;
				}

				VisitedPackages.Add(PackageName);
				ToVisit.Enqueue(PackageName);
				break;
			}
		}
	}

	UE_LOG(LogMaterialValidation, Display, TEXT("Found %d material instances for %s."), VisitedPackages.Num(), *InMaterial.GetName());

	FScopedSlowTask SlowTask(static_cast<float>(VisitedPackages.Num()), LOCTEXT("LoadingMaterialInstances", "Loading Material Instances..."));

	for (FName PackageName : VisitedPackages)
	{
		SlowTask.EnterProgressFrame();

		TArray<FAssetData> AssetDatas;
		AssetRegistry.GetAssetsByPackageName(PackageName, AssetDatas, true);
		for (FAssetData const& AssetData : AssetDatas)
		{
			if (!AssetData.IsValid())
			{
				continue;
			}
			if (!AssetData.IsInstanceOf(UMaterialInstanceConstant::StaticClass()))
			{
				continue;
			}
			if (UMaterialInstanceConstant* MaterialInstance = Cast<UMaterialInstanceConstant>(AssetData.GetAsset()))
			{
				if (MaterialInstance->GetMaterial() == &InMaterial)
				{
					OutMaterialInstances.Add(MaterialInstance);
				}
			}
		}
	}
}

/** Load the instance hierarchy for a material and add all permutations to the FMaterialValidationDesc. */
static void UpdateValidMaterialInstances(UMaterial const& InMaterial, FMaterialValidationDesc& OutDesc)
{
	TArray<UMaterialInstanceConstant*> MaterialInstances;
	LoadMaterialInstanceConstants(InMaterial, MaterialInstances);

	FMaterialPermutationData PermutationData;
	BuildPermutationData(InMaterial, PermutationData);

	FMaterialValidationAssetData_Material AssetData;
	GetAssetData(InMaterial, PermutationData, AssetData);
	OutDesc.BaseMaterialHash = AssetData.PermutationHash;

	OutDesc.ApprovedPermutationHashes.Reset();

	for (UMaterialInstanceConstant* MaterialInstance : MaterialInstances)
	{
		FMaterialValidationAssetData_MaterialInstance InstanceAssetData;
		GetAssetData(*MaterialInstance, *MaterialInstance->Parent, PermutationData, InstanceAssetData);

		const uint32 Hash = InstanceAssetData.PermutationHash;
		if (Hash != OutDesc.BaseMaterialHash && !OutDesc.ApprovedPermutationHashes.Contains(Hash))
		{
			UE_LOG(LogMaterialValidation, Log, TEXT("Add material instance '%s' to approved list."), *MaterialInstance->GetName());
			OutDesc.ApprovedPermutationHashes.Add(Hash);
		}
 	}
}

/** Load the instance hierarchy for a material and find permutations that are not in the FMaterialValidationDesc. */
static void GetNonValidMaterialInstances(UMaterial const& InMaterial, FMaterialValidationDesc const& InDesc, TArray<UMaterialInstance*>& OutMaterialInstances)
{
	TArray<UMaterialInstanceConstant*> MaterialInstances;
	LoadMaterialInstanceConstants(InMaterial, MaterialInstances);

	FMaterialPermutationData PermutationData;
	BuildPermutationData(InMaterial, PermutationData);

	for (UMaterialInstanceConstant* MaterialInstance : MaterialInstances)
	{
		FMaterialValidationAssetData_MaterialInstance InstanceAssetData;
		GetAssetData(*MaterialInstance, *MaterialInstance->Parent, PermutationData, InstanceAssetData);

		const uint32 Hash = InstanceAssetData.PermutationHash;
		if (Hash != InDesc.BaseMaterialHash && !InDesc.ApprovedPermutationHashes.Contains(Hash))
		{
			OutMaterialInstances.Add(MaterialInstance);
		}
	}
}

/** Returns false if the material instance's parent material is in the validation group, but the material instance isn't in the approved list. */
static bool IsValidationSuccess(UMaterialValidationGroup const& InGroup, UMaterialInstanceConstant const& InMaterialInstance)
{
	UMaterial const* Material = InMaterialInstance.GetMaterial();
	const FSoftObjectPath SoftPackagePath(Material);
	const FString PackagePath = SoftPackagePath.ToString();

	FMaterialValidationDesc const* Settings = InGroup.Materials.Find(PackagePath);
	if (Settings == nullptr)
	{
		return true;
	}

	const uint32 Hash = BuildPermutationHash(InMaterialInstance, *Material);
	return Hash == Settings->BaseMaterialHash || Settings->ApprovedPermutationHashes.Contains(Hash);
}

} //namespace MaterialValidationLibrary


UMaterialValidationLibrary::UMaterialValidationLibrary(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UMaterialValidationLibrary::GetAllGroups(TArray<UMaterialValidationGroup*>& OutGroups, bool bInSyncLoad)
{
	UMaterialValidationConfig const* Config = GetDefault<UMaterialValidationConfig>();
	if (!Config->bEnable)
	{
		return;
	}

	for (TSoftObjectPtr<UMaterialValidationGroup> GroupSoftPtr : Config->Groups)
	{
		if (bInSyncLoad)
		{
			if (UMaterialValidationGroup* Group = GroupSoftPtr.LoadSynchronous())
			{
				OutGroups.Add(Group);
			}
		}
		else
		{
			if (GroupSoftPtr.IsValid())
			{
				if (UMaterialValidationGroup* Group = GroupSoftPtr.Get())
				{
					OutGroups.Add(Group);
				}
			}
			else if (!GroupSoftPtr.IsNull())
			{
				// Trigger async load in anticipation of being called again.
				GroupSoftPtr.LoadAsync({});
			}
		}
	}
}

void UMaterialValidationLibrary::ResetGroup(UMaterialValidationGroup* InGroup)
{
	if (InGroup != nullptr)
	{
		InGroup->Materials.Reset();
	}
}

void UMaterialValidationLibrary::AddMaterialsToGroup(UMaterialValidationGroup* InGroup, TArray<UMaterial*> const& InMaterials, bool bInUpdatePermutations)
{
	if (InGroup == nullptr)
	{
		return;
	}
	
	UE_LOG(LogMaterialValidation, Display, TEXT("Adding %d materials."), InMaterials.Num());

	FScopedSlowTask SlowTask(static_cast<float>(InMaterials.Num()), LOCTEXT("AddingMaterials", "Adding Materials..."), bInUpdatePermutations);

	for (UMaterial* Material : InMaterials)
	{
		SlowTask.EnterProgressFrame();

		if (Material != nullptr)
		{
			const FSoftObjectPath SoftPackagePath(Material);
			const FString PackagePath = SoftPackagePath.ToString();

			FMaterialValidationDesc& Desc = InGroup->Materials.FindOrAdd(PackagePath);
			if (bInUpdatePermutations)
			{
				MaterialValidationLibrary::UpdateValidMaterialInstances(*Material, Desc);
			}
		}
	}

	InGroup->Modify();
}

void UMaterialValidationLibrary::AddMaterialsFromGroupDirectoryPaths(UMaterialValidationGroup* InGroup)
{
	if (InGroup == nullptr)
	{
		return;
	}

	// Iterate over search paths and gather all UMaterials found in the asset registry.
	TArray<FString> SearchPaths;
	TArray<FString> ExcludePaths;
	MaterialValidationLibrary::GetSearchPaths(*InGroup, SearchPaths, ExcludePaths);

	TArray<FAssetData> AssetDatas;
	MaterialValidationLibrary::GetAssetsFromSearchPaths(UMaterial::StaticClass(), SearchPaths, ExcludePaths, AssetDatas);
		
	UE_LOG(LogMaterialValidation, Display, TEXT("Found %d materials in %d directories."), AssetDatas.Num(), SearchPaths.Num());

	// Iterate over UMaterial assets and add them if not found.
	int32 bNumAdded = 0;
	for (FAssetData const& AssetData : AssetDatas)
	{
		FString MaterialPath = AssetData.ToSoftObjectPath().ToString();

		if (!InGroup->Materials.Contains(MaterialPath))
		{
			UE_LOG(LogMaterialValidation, Log, TEXT("Adding material '%s' to '%s'."), *AssetData.AssetName.ToString(), *InGroup->GetName());
			InGroup->Materials.Add(MaterialPath);
			bNumAdded++;
		}
	}

	if (bNumAdded)
	{
		InGroup->Modify();
	}
}

void UMaterialValidationLibrary::RemoveMissingMaterialsFromGroup(UMaterialValidationGroup* InGroup)
{
	if (InGroup == nullptr)
	{
		return;
	}

	TArray<FString> SearchPaths;
	TArray<FString> ExcludePaths;
	MaterialValidationLibrary::GetSearchPaths(*InGroup, SearchPaths, ExcludePaths);

	TArray<FString> ToRemove;
	for (TPair<FString, FMaterialValidationDesc>& It : InGroup->Materials)
	{
		const FSoftObjectPath SoftPackagePath = MaterialValidationLibrary::ConvertStringPathToSoftObjectPath(It.Key);

		FPackagePath PackagePath;
		if (!FPackagePath::TryFromPackageName(SoftPackagePath.GetLongPackageName(), PackagePath))
		{
			ToRemove.Add(It.Key);
			continue;
		}

		if (!FPackageName::DoesPackageExist(PackagePath))
		{
			ToRemove.Add(It.Key);
			continue;
		}

		const FString PackageName = PackagePath.GetPackageName();
		if (MaterialValidationLibrary::IsPackageInPaths(PackageName, ExcludePaths))
		{
			ToRemove.Add(It.Key);
			continue;
		}

		if (!MaterialValidationLibrary::IsPackageInPaths(PackageName, SearchPaths))
		{
			ToRemove.Add(It.Key);
		}
	}

	UE_LOG(LogMaterialValidation, Display, TEXT("Removing %d materials."), ToRemove.Num());

	for (FString const& Material : ToRemove)
	{
		UE_LOG(LogMaterialValidation, Log, TEXT("Removing material '%s' from '%s'."), *Material, *InGroup->GetName());
		InGroup->Materials.Remove(Material);
	}

	if (ToRemove.Num() > 0)
	{
		InGroup->Modify();
	}
}

void UMaterialValidationLibrary::UpdateAllMaterialsInGroup(UMaterialValidationGroup* InGroup)
{
	if (InGroup == nullptr)
	{
		return;
	}
	
	UE_LOG(LogMaterialValidation, Display, TEXT("Updating %d materials."), InGroup->Materials.Num());

	FScopedSlowTask SlowTask(static_cast<float>(InGroup->Materials.Num()), LOCTEXT("UpdatingMaterials", "Updating Materials..."));
	
	for (TPair<FString, FMaterialValidationDesc>& It : InGroup->Materials)
	{
		SlowTask.EnterProgressFrame();

		TSoftObjectPtr<UMaterial> MaterialSoftPtr(MaterialValidationLibrary::ConvertStringPathToSoftObjectPath(It.Key));
		if (UMaterial const* Material = MaterialSoftPtr.LoadSynchronous())
		{
			MaterialValidationLibrary::UpdateValidMaterialInstances(*Material, It.Value);
		}
	}

	InGroup->Modify();
}

void UMaterialValidationLibrary::ValidateAllMaterialsInGroup(UMaterialValidationGroup* InGroup, TArray<UMaterialInstance*>& OutMaterialInstances)
{
	if (InGroup == nullptr)
	{
		return;
	}

	UE_LOG(LogMaterialValidation, Display, TEXT("Validating %d materials."), InGroup->Materials.Num());

	FScopedSlowTask SlowTask(static_cast<float>(InGroup->Materials.Num()), LOCTEXT("ValidatingMaterials", "Validating Materials..."));
	
	for (TPair<FString, FMaterialValidationDesc>& It : InGroup->Materials)
	{
		SlowTask.EnterProgressFrame();

		TSoftObjectPtr<UMaterial> MaterialSoftPtr(MaterialValidationLibrary::ConvertStringPathToSoftObjectPath(It.Key));
		if (UMaterial const* Material = MaterialSoftPtr.LoadSynchronous())
		{
			MaterialValidationLibrary::GetNonValidMaterialInstances(*Material, It.Value, OutMaterialInstances);
		}
	}
}

void UMaterialValidationLibrary::AddMaterialInstanceToGroup(UMaterialValidationGroup* InGroup, UMaterialInstance* InMaterialInstance)
{
	if (InGroup != nullptr)
	{
		if (UMaterialInstanceConstant* MaterialInstance = Cast<UMaterialInstanceConstant>(InMaterialInstance))
		{
			UMaterial const* BaseMaterial = MaterialInstance->GetMaterial();
			const FSoftObjectPath SoftPackagePath(BaseMaterial);
			const FString PackagePath = SoftPackagePath.ToString();

			if (FMaterialValidationDesc* Settings = InGroup->Materials.Find(PackagePath))
			{
				const uint32 Hash = MaterialValidationLibrary::BuildPermutationHash(*MaterialInstance, *BaseMaterial);
				if (Hash != Settings->BaseMaterialHash && !Settings->ApprovedPermutationHashes.Contains(Hash))
				{
					UE_LOG(LogMaterialValidation, Log, TEXT("Add material instance '%s' to approved list."), *MaterialInstance->GetName());

					Settings->ApprovedPermutationHashes.Add(Hash);
					InGroup->Modify();
				}
			}
		}
	}
}

bool UMaterialValidationLibrary::ValidateMaterialInstanceInGroup(UMaterialValidationGroup const* InGroup, UMaterialInstance* InMaterialInstance)
{
	if (InGroup != nullptr)
	{
		if (UMaterialInstanceConstant* MaterialInstance = Cast<UMaterialInstanceConstant>(InMaterialInstance))
		{
			return MaterialValidationLibrary::IsValidationSuccess(*InGroup, *MaterialInstance);
		}
	}
	
	return true;
}

bool UMaterialValidationLibrary::ValidateMaterialInGroup(UMaterialValidationGroup const* InGroup, UMaterial* InMaterial)
{
	if (InGroup == nullptr || InMaterial == nullptr)
	{
		return true;
	}

	const FSoftObjectPath SoftPackagePath(InMaterial);
	const FString PackagePath = SoftPackagePath.ToString();

	if (InGroup->Materials.Contains(PackagePath))
	{
		return true;
	}

	TArray<FString> SearchPaths;
	TArray<FString> ExcludePaths;
	MaterialValidationLibrary::GetSearchPaths(*InGroup, SearchPaths, ExcludePaths);

	if (MaterialValidationLibrary::IsPackageInPaths(PackagePath, ExcludePaths))
	{
		return true;
	}

	if (MaterialValidationLibrary::IsPackageInPaths(PackagePath, SearchPaths))
	{
		return false;
	}

	return true;
}

int32 UMaterialValidationLibrary::GetApprovedPermutationCount(TSoftObjectPtr<UMaterial> InMaterial)
{
	TArray<UMaterialValidationGroup*> Groups;
	GetAllGroups(Groups, true);

	for (UMaterialValidationGroup* Group : Groups)
	{
		if (FMaterialValidationDesc* Settings = Group->Materials.Find(InMaterial.ToSoftObjectPath().ToString()))
		{
			return Settings->ApprovedPermutationHashes.Num();
		}
	}

	// The Material was not found.
	return 0;
}

#undef LOCTEXT_NAMESPACE
