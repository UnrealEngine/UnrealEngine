// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The derived data of skeletal meshes: the key, the render data for the running platform and for cook platforms, and what the cook depends on.

#include "SkeletalMeshBuildData.h"

#if WITH_EDITOR

#include "Animation/AnimSequence.h"
#include "ClothingAssetBase.h"
#include "Cooker/CookDependency.h"
#include "Cooker/CookDependencyContext.h"
#include "Cooker/CookEvents.h"
#include "DerivedDataCacheKey.h"
#include "Editor/IEditorMeshBuilderProvider.h"
#include "Engine/SkeletalMeshLODSettings.h"
#include "Engine/SkinnedAssetAsyncCompileUtils.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/SkinnedAssetExtension.h"
#include "HAL/IConsoleManager.h"
#include "Hash/xxhash.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/App.h"
#include "Misc/SecureHash.h"
#include "NaniteBuilder.h"
#include "NaniteHelper.h"
#include "PlatformInfo.h"
#include "RenderAssetsLogs.h"
#include "RenderUtils.h"
#include "Rendering/MorphTargetBuild.h"
#include "Rendering/NaniteResources.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkeletalMeshRenderDataBuild.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/MemoryHasher.h"
#include "Serialization/MemoryWriter.h"
#include "SkeletalMeshEngineData.h"
#include "SkinnedAssetCompiler.h"
#include "StaticMeshBuildDDCKey.h"
#include "StaticMeshBuildGlobals.h"
#include "UObject/DevObjectVersion.h"
#include "UObject/Object.h"
#include "UObject/Package.h"

extern int32 GStripSkeletalMeshLodsDuringCooking;
extern int32 GSkeletalMeshKeepMobileMinLODSettingOnDesktop;

// Nanite cloth data version: in the derived data key of the meshes with clothing assets, and in the class schema for incremental cooks
static const TCHAR* const GNaniteClothDataVersion = TEXT("_NSKCLOTH_19");

// Nanite deformation data version: in the derived data key of the meshes built with it (BuildsNaniteDeformationData), and in the class
// schema for incremental cooks
static const TCHAR* const GNaniteDeformationDataVersion = TEXT("_NSKDEFORM_8");

// Read by the skeletal mesh build (SkeletalMeshBuilder.cpp) and part of the derived data key of the meshes built with deformation data
static TAutoConsoleVariable<int32> CVarNaniteDeformationUniqueUVs(
	TEXT("r.Nanite.Skinning.MorphTargets.UniqueUVs"),
	1,
	TEXT("How the build of a Nanite skeletal mesh with morph targets or Support Nanite Deformation picks the UV channel of the Nanite deformation atlas.\n")
	TEXT("0: UV channel 0 as it is.\n")
	TEXT("1: UV channel 0 when its triangles are inside 0-1 and don't overlap where the mesh deforms, a generated channel otherwise (default).\n")
	TEXT("2: Always a generated channel."),
	ECVF_ReadOnly);

static const FString& GetSkeletalMeshDerivedDataVersion()
{
	static FString CachedVersionString = FDevSystemGuids::GetSystemGuid(FDevSystemGuids::Get().SkeletalMeshDerivedDataVersion).ToString();
	return CachedVersionString;
}

void FSkeletalMeshBuildData::PostInitProperties()
{
	if (GetOwner().HasAnyFlags(RF_ClassDefaultObject))
	{
		// Ensure modules are loaded and statics are initialized on the main thread before usage in other threads
		GetSkeletalMeshDerivedDataVersion();
		Nanite::IBuilderModule::Get().GetVersionString();
	}
}

// Per-BuildVersion DDC and incremental-cook key suffix. Use this if an issue was discovered for a specific
// build version that affects DDC-stored data that needs invalidating, but only for that build version.
// Both FSkeletalMeshBuildData::BuildDerivedDataKey and HashSkeletalMeshBuildVersionForCook consume this function directly,
// so bumping a version's suffix here updates both the DDC key and incremental-cook invalidation together
// (affecting only meshes built with that ESkeletalMeshBuildVersion).
static FString GetBuildVersionKeySuffix(ESkeletalMeshBuildVersion InBuildVersion)
{
	if (InBuildVersion == ESkeletalMeshBuildVersion::Initial)
	{
		return FString();
	}

	const TCHAR* BumpSuffix = TEXT("");
	switch (InBuildVersion)
	{
	case ESkeletalMeshBuildVersion::DirectMeshDescriptionConversion:
		// Best to pick a series of random numbers to avoid an issue with fixes in branches landing on the
		// same bump suffix.
		BumpSuffix = TEXT("_a7a6a32b");
		break;
	default:
		break;
	}
	return FString::Printf(TEXT("_SKBV%d%s"), static_cast<int32>(InBuildVersion), BumpSuffix);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Cook dependencies

void FSkeletalMeshBuildData::AppendToClassSchema(FAppendToClassSchemaContext& Context)
{
	// Adding this invalidates skeletal mesh cook data when render data serialization changes
	const FString& DerivedDataVersion = GetSkeletalMeshDerivedDataVersion();
	Context.Update(*DerivedDataVersion, DerivedDataVersion.Len() * sizeof(**DerivedDataVersion));

	// Also let changes to Nanite builder version invalidate cook data, as it can invalidate a subset of meshes
	static const FString CachedNaniteVersion = Nanite::IBuilderModule::Get().GetVersionString();
	Context.Update(*CachedNaniteVersion, CachedNaniteVersion.Len() * sizeof(**CachedNaniteVersion));

	Context.Update(GNaniteClothDataVersion, FCString::Strlen(GNaniteClothDataVersion) * sizeof(TCHAR));
	Context.Update(GNaniteDeformationDataVersion, FCString::Strlen(GNaniteDeformationDataVersion) * sizeof(TCHAR));

	// One-time bootstrap token so incremental cooks populate per-instance BuildVersion cook dependencies
	// recorded in OnCookEvent. Future per-BuildVersion bumps belong in GetBuildVersionKeySuffix.
	static const TCHAR* const GSkeletalMeshBuildVersionCookDepBootstrap = TEXT("SKBV_COOKDEP_1");
	Context.Update(GSkeletalMeshBuildVersionCookDepBootstrap, FCString::Strlen(GSkeletalMeshBuildVersionCookDepBootstrap) * sizeof(TCHAR));
}

namespace UE::SkeletalMesh::Private
{
constexpr int32 SkeletalMeshBuildVersionForCookSchemaVersion = 1;

void HashSkeletalMeshBuildVersionForCook(FCbFieldViewIterator Args, UE::Cook::FCookDependencyContext& Context)
{
	FCbFieldViewIterator ArgField(Args);
	const int32 Version = (ArgField++).AsInt32();
	if (Version != SkeletalMeshBuildVersionForCookSchemaVersion)
	{
		Context.LogError(FString::Printf(TEXT("Unsupported version %d."), Version));
		return;
	}
	const ESkeletalMeshBuildVersion MeshBuildVersion = static_cast<ESkeletalMeshBuildVersion>((ArgField++).AsInt32());
	const FString KeySuffix = GetBuildVersionKeySuffix(MeshBuildVersion);
	Context.Update(*KeySuffix, KeySuffix.Len() * sizeof(TCHAR));
}

UE_COOK_DEPENDENCY_FUNCTION(HashSkeletalMeshBuildVersionForCook, HashSkeletalMeshBuildVersionForCook);

void RecordSkeletalMeshBuildVersionForCook(UE::Cook::FCookEventContext& CookContext, ESkeletalMeshBuildVersion MeshBuildVersion)
{
	FCbWriter Writer;
	Writer << SkeletalMeshBuildVersionForCookSchemaVersion;
	Writer << static_cast<int32>(MeshBuildVersion);
	CookContext.AddLoadBuildDependency(UE::Cook::FCookDependency::Function(
		UE_COOK_DEPENDENCY_FUNCTION_CALL(HashSkeletalMeshBuildVersionForCook), Writer.Save()));
}
} // namespace UE::SkeletalMesh::Private

void FSkeletalMeshBuildData::OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext)
{
	if (CookEvent == UE::Cook::ECookEvent::PlatformCookDependencies && CookContext.IsCooking())
	{
		UE::SkeletalMesh::Private::RecordSkeletalMeshBuildVersionForCook(CookContext, GetOwner().GetBuildVersion());

		// The derived data of these meshes depends on a console variable (see the Nanite deformation data version)
		if (GetOwner().BuildsNaniteDeformationData())
		{
			CookContext.AddLoadBuildDependency(UE::Cook::FCookDependency::ConsoleVariable(TEXTVIEW("r.Nanite.Skinning.MorphTargets.UniqueUVs")));
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Derived data key

static void SerializeReductionSettingsForDDC(FArchive& Ar, FSkeletalMeshOptimizationSettings& ReductionSettings, bool bIncludeDirectConversionSettings)
{
	check(Ar.IsSaving());
	// Note: this serializer is only used to build the mesh DDC key, no versioning is required
	if (bIncludeDirectConversionSettings)
	{
		FArchive_Serialize_BitfieldBool(Ar, ReductionSettings.bInterpolateSkinWeights);
	}
	FArchive_Serialize_BitfieldBool(Ar, ReductionSettings.bRemapMorphTargets);
	FArchive_Serialize_BitfieldBool(Ar, ReductionSettings.bRecalcNormals);
	FArchive_Serialize_BitfieldBool(Ar, ReductionSettings.bEnforceBoneBoundaries);
	FArchive_Serialize_BitfieldBool(Ar, ReductionSettings.bMergeCoincidentVertBones);
	FArchive_Serialize_BitfieldBool(Ar, ReductionSettings.bLockEdges);
	FArchive_Serialize_BitfieldBool(Ar, ReductionSettings.bLockColorBounaries);
	FArchive_Serialize_BitfieldBool(Ar, ReductionSettings.bImproveTrianglesForCloth);
	Ar << ReductionSettings.TerminationCriterion;
	Ar << ReductionSettings.NumOfTrianglesPercentage;
	Ar << ReductionSettings.NumOfVertPercentage;
	Ar << ReductionSettings.MaxNumOfTriangles;
	Ar << ReductionSettings.MaxNumOfVerts;

	// Keep old DDC keys if these are not set
	if (ReductionSettings.MaxNumOfTrianglesPercentage != MAX_uint32 ||
		ReductionSettings.MaxNumOfVertsPercentage != MAX_uint32)
	{
		uint32 AvoidCachePoisoningFromOldBug = 0;
		Ar << AvoidCachePoisoningFromOldBug;
		Ar << ReductionSettings.MaxNumOfTrianglesPercentage;
		Ar << ReductionSettings.MaxNumOfVertsPercentage;
	}

	Ar << ReductionSettings.MaxDeviationPercentage;
	Ar << ReductionSettings.ReductionMethod;
	Ar << ReductionSettings.SilhouetteImportance;
	Ar << ReductionSettings.TextureImportance;
	Ar << ReductionSettings.ShadingImportance;
	Ar << ReductionSettings.SkinningImportance;
	Ar << ReductionSettings.WeldingThreshold;
	Ar << ReductionSettings.NormalsThreshold;
	Ar << ReductionSettings.MaxBonesPerVertex;
	Ar << ReductionSettings.VolumeImportance;
	Ar << ReductionSettings.BaseLOD;
}

static void SerializeBuildSettingsForDDC(FArchive& Ar, FSkeletalMeshBuildSettings& BuildSettings)
{
	check(Ar.IsSaving());
	// Note: this serializer is only used to build the mesh DDC key, no versioning is required
	FArchive_Serialize_BitfieldBool(Ar, BuildSettings.bRecomputeNormals);
	FArchive_Serialize_BitfieldBool(Ar, BuildSettings.bRecomputeTangents);
	FArchive_Serialize_BitfieldBool(Ar, BuildSettings.bUseMikkTSpace);
	FArchive_Serialize_BitfieldBool(Ar, BuildSettings.bComputeWeightedNormals);
	FArchive_Serialize_BitfieldBool(Ar, BuildSettings.bRemoveDegenerates);
	FArchive_Serialize_BitfieldBool(Ar, BuildSettings.bUseFullPrecisionUVs);
	FArchive_Serialize_BitfieldBool(Ar, BuildSettings.bUseBackwardsCompatibleF16TruncUVs);
	FArchive_Serialize_BitfieldBool(Ar, BuildSettings.bUseHighPrecisionTangentBasis);
	FArchive_Serialize_BitfieldBool(Ar, BuildSettings.bUseHighPrecisionSkinWeights);
	FArchive_Serialize_BitfieldBool(Ar, BuildSettings.bOptimizeForInstancing);
	Ar << BuildSettings.ThresholdPosition;
	Ar << BuildSettings.ThresholdTangentNormal;
	Ar << BuildSettings.ThresholdUV;
	Ar << BuildSettings.MorphThresholdPosition;
	Ar << BuildSettings.BoneInfluenceLimit;
}

FGuid FSkeletalMeshBuildData::ComputeLODInfoKey(
	FSkeletalMeshLODInfo& LODInfo,
	const FSkeletalMeshLODGroupSettings* SkeletalMeshLODGroupSettings,
	bool bIncludeDirectConversionSettings,
	const ITargetPlatform* TargetPlatform)
{
	// Serialize the LOD info members, the BuildSettings and the ReductionSettings into a temporary array.
	TArray<uint8> TempBytes;
	TempBytes.Reserve(64);
	//The archive is flagged as persistent so that machines of different endianness produce identical binary results.
	FMemoryWriter Ar(TempBytes, /*bIsPersistent=*/ true);

	Ar << LODInfo.BonesToRemove;
	Ar << LODInfo.BonesToPrioritize;
	Ar << LODInfo.SectionsToPrioritize;
	Ar << LODInfo.WeightOfPrioritization;
	Ar << LODInfo.MorphTargetPositionErrorTolerance;
	Ar << LODInfo.ImportedMorphTargetSourceFilename;

	//TODO: Ask the derivedata key of the UObject reference by FSoftObjectPath. So if someone change the UObject, this LODs will get dirty
	//and will be rebuild.
	if (LODInfo.BakePose != nullptr)
	{
		FString BakePosePath = LODInfo.BakePose->GetFullName();
		Ar << BakePosePath;
	}
	if (LODInfo.BakePoseOverride != nullptr)
	{
		FString BakePoseOverridePath = LODInfo.BakePoseOverride->GetFullName();
		Ar << BakePoseOverridePath;
	}

	FArchive_Serialize_BitfieldBool(Ar, LODInfo.bAllowCPUAccess);
	FArchive_Serialize_BitfieldBool(Ar, LODInfo.bBuildHalfEdgeBuffers);
	FArchive_Serialize_BitfieldBool(Ar, LODInfo.bSupportUniformlyDistributedSampling);

	//Use the LOD settings asset if there is one
	FSkeletalMeshOptimizationSettings RealReductionSettings = LODInfo.ReductionSettings;
	if (SkeletalMeshLODGroupSettings != nullptr)
	{
		RealReductionSettings = SkeletalMeshLODGroupSettings->GetReductionSettings();
	}

	SerializeBuildSettingsForDDC(Ar, LODInfo.BuildSettings);
	SerializeReductionSettingsForDDC(Ar, RealReductionSettings, bIncludeDirectConversionSettings);

	int32 NumRenderableAttributes = 0;
	for (const FSkeletalMeshVertexAttributeInfo& VertexAttributeInfo: LODInfo.VertexAttributes)
	{
		const bool bEnabledForRender = (bIncludeDirectConversionSettings && TargetPlatform != nullptr)
			? VertexAttributeInfo.EnabledForRender.GetValueForPlatform(*TargetPlatform->IniPlatformName())
			: VertexAttributeInfo.IsEnabledForRender();
		if (bEnabledForRender)
		{
			FString AttributeName(VertexAttributeInfo.Name.ToString());
			Ar << AttributeName;
			Ar << VertexAttributeInfo.DataType;
			NumRenderableAttributes++;
		}
	}
	Ar << NumRenderableAttributes;

	FSHA1 Sha;
	Sha.Update(TempBytes.GetData(), TempBytes.Num() * TempBytes.GetTypeSize());
	Sha.Final();
	// Retrieve the hash and use it to construct a pseudo-GUID.
	uint32 Hash[5];
	Sha.GetHash((uint8*)Hash);
	FGuid Guid = FGuid(Hash[0] ^ Hash[4], Hash[1], Hash[2], Hash[3]);
	return Guid;
}

// Fold each bound section's cloth render data guid into the derived data key in section order
static void AppendClothingRenderDataToDDCKey(const USkeletalMesh& SkeletalMesh, FString& OutKeySuffix)
{
	// Map each clothing asset's binding guid to its render data guid
	TMap<FGuid, FGuid> BindingToRenderDataGuid;
	for (const UClothingAssetBase* const ClothingAsset : SkeletalMesh.GetPartial<FSkeletalMeshEngineData>().GetMeshClothingAssets())
	{
		if (ClothingAsset)
		{
			if (const FGuid RenderDataKeyGuid = ClothingAsset->GetRenderDataKeyGuid(); RenderDataKeyGuid.IsValid())
			{
				BindingToRenderDataGuid.Add(ClothingAsset->GetAssetGuid(), RenderDataKeyGuid);
			}
		}
	}
	if (BindingToRenderDataGuid.IsEmpty())
	{
		return;
	}

	// Append each bound section's LOD index, imported section index, and render data guid, so moving a cloth to another section re-keys.
	// Bone chunking makes the section order platform dependent, so the imported section index identifies the section.
	const TIndirectArray<FSkeletalMeshLODModel>& LODModels = SkeletalMesh.GetImportedModel()->LODModels;
	for (int32 LODIndex = 0; LODIndex < LODModels.Num(); ++LODIndex)
	{
		for (const FSkelMeshSection& Section : LODModels[LODIndex].Sections)
		{
			if (Section.ChunkedParentSectionIndex == INDEX_NONE && Section.ClothingData.AssetGuid.IsValid())  // Only parent sections own a cloth binding
			{
				if (const FGuid* const RenderDataKeyGuid = BindingToRenderDataGuid.Find(Section.ClothingData.AssetGuid))
				{
					OutKeySuffix += FString::Printf(TEXT("%d_%d_"), LODIndex, Section.OriginalDataSectionIndex);
					OutKeySuffix += RenderDataKeyGuid->ToString(EGuidFormats::Digits);
				}
			}
		}
	}
}

//Serialize the LODInfo and append the result to the KeySuffix to build the LODInfo part of the DDC KEY
//Note: this serializer is only used to build the mesh DDC key, no versioning is required
static void SerializeLODInfoForDDC(USkeletalMesh& SkeletalMesh, const ITargetPlatform* TargetPlatform, bool bUseDirectConversion, FString& KeySuffix)
{
	const bool bIsRunningPlatform = (TargetPlatform == nullptr || TargetPlatform->IsRunningPlatform());
	for (int32 LODIndex = 0; LODIndex < SkeletalMesh.GetLODNum(); ++LODIndex)
	{
		FSkeletalMeshLODInfo& LODInfo = *SkeletalMesh.GetLODInfo(LODIndex);
		bool bValidLODSettings = false;
		if (SkeletalMesh.GetLODSettings() != nullptr)
		{
			const int32 NumSettings = FMath::Min(SkeletalMesh.GetLODSettings()->GetNumberOfSettings(), SkeletalMesh.GetLODNum());
			if (LODIndex < NumSettings)
			{
				bValidLODSettings = true;
			}
		}
		const FSkeletalMeshLODGroupSettings* SkeletalMeshLODGroupSettings = bValidLODSettings ? &SkeletalMesh.GetLODSettings()->GetSettingsForLODLevel(LODIndex) : nullptr;
		const FGuid BuildGUID = FSkeletalMeshBuildData::ComputeLODInfoKey(LODInfo, SkeletalMeshLODGroupSettings, bUseDirectConversion, bUseDirectConversion ? TargetPlatform : nullptr);
		if (bIsRunningPlatform)
		{
			LODInfo.BuildGUID = BuildGUID;
		}
		KeySuffix += BuildGUID.ToString(EGuidFormats::Digits);

		KeySuffix += SkeletalMesh.HasHalfEdgeBuffer(LODIndex) ? "1" : "0";
	}
}

bool FSkeletalMeshBuildData::IsNaniteFallbackPotentiallyReduced() const
{
	const USkeletalMesh& Mesh = GetOwner();
	const bool bHasClothing = Mesh.GetPartial<FSkeletalMeshEngineData>().GetMeshClothingAssets().Num() > 0;
	const bool bHasMorphTargets = Mesh.GetNumMorphTargets() > 0;

	// A mesh deformed over the vertices of its LOD 0 (morph targets, clothing, and the mesh deformers Support Nanite Deformation is for,
	// whose deltas are indexed by those vertices) can't have that LOD replaced by a reduced fallback
	const bool bIsDeformedByVertex = bHasClothing || bHasMorphTargets || Mesh.BuildsNaniteDeformationData();
	const bool bFallbackAllowed = Mesh.IsNaniteAssembly() || !bIsDeformedByVertex;
	return Mesh.IsNaniteEnabled() && bFallbackAllowed && Mesh.GetNaniteSettings().IsFallbackPotentiallyReduced();
}

TOptional<FSkinnedAssetBuildSettings> FSkeletalMeshBuildData::FindBuildSettings(const ITargetPlatform& TargetPlatform) const
{
	const USkeletalMesh& Mesh = GetOwner();
	TOptional<FSkinnedAssetBuildSettings> Settings = Mesh.GetPartial<FSkinnedAssetExtension>().GetBuildSettings(TargetPlatform);
	if (!Settings)
	{
		UE_LOGF(LogSkeletalMesh, Error, "%ls can't be built for %ls: the FSkinnedAssetExtension of its class %ls doesn't return the build settings.",
			*Mesh.GetPathName(), *TargetPlatform.PlatformName(), *Mesh.GetClass()->GetName());
	}
	return Settings;
}

FString FSkeletalMeshBuildData::BuildDerivedDataKey(const ITargetPlatform* TargetPlatform, int32 DirectConversionOverride)
{
	USkeletalMesh& Mesh = GetOwner();
	const TOptional<FSkinnedAssetBuildSettings> EngineSettings = FindBuildSettings(*TargetPlatform);
	if (!EngineSettings)
	{
		return FString();
	}

	const bool bUseDirectConversion = (DirectConversionOverride == 0)
		? false
		: ((DirectConversionOverride > 0) ? true : (Mesh.GetBuildVersion() >= ESkeletalMeshBuildVersion::DirectMeshDescriptionConversion));
	TArray<uint8> TempBytes;
	TempBytes.Reserve(64);

	FString KeySuffix;

	FString TmpPartialKeySuffix;
	//Synchronize the user data that are part of the key
	GetImportedModel()->SyncronizeLODUserSectionsData();
	TmpPartialKeySuffix = GetImportedModel()->GetIdString();
	KeySuffix += TmpPartialKeySuffix;
	TmpPartialKeySuffix = GetImportedModel()->GetLODModelIdString();
	KeySuffix += TmpPartialKeySuffix;

	AppendClothingRenderDataToDDCKey(Mesh, KeySuffix);

	// Only part of the key; the build doesn't read it
	KeySuffix += FString::FromInt(EngineSettings->MaxGPUSkinBones);

	TmpPartialKeySuffix = TEXT("");
	SerializeLODInfoForDDC(Mesh, TargetPlatform, bUseDirectConversion, TmpPartialKeySuffix);
	KeySuffix += TmpPartialKeySuffix;
	KeySuffix += Mesh.GetHasVertexColors() ? "1" : "0";
	KeySuffix += Mesh.GetVertexColorGuid().ToString(EGuidFormats::Digits);

	if (Mesh.GetEnableLODStreaming(TargetPlatform))
	{
		const int32 MaxStreamedLODs = Mesh.GetMaxNumStreamedLODs(TargetPlatform);
		const int32 MaxOptionalLODs = Mesh.GetMaxNumOptionalLODs(TargetPlatform);
		KeySuffix += *FString::Printf(TEXT("1%08x%08x"), MaxStreamedLODs, MaxOptionalLODs);
	}
	else
	{
		KeySuffix += TEXT("0zzzzzzzzzzzzzzzz");
	}

	if (TargetPlatform->GetPlatformInfo().PlatformGroupName == TEXT("Desktop")
		&& GStripSkeletalMeshLodsDuringCooking != 0
		&& GSkeletalMeshKeepMobileMinLODSettingOnDesktop != 0)
	{
		KeySuffix += TEXT("_MinMLOD");
	}

	GetEditorMeshBuilderProvider()->AppendToDDCKey(TargetPlatform, KeySuffix, EMeshBuilderDDCKeyFlags::Skeletal);
	KeySuffix += EngineSettings->bUnlimitedBoneInfluences ? "1" : "0";

	// Include the global default bone influences limit in case any LODs don't set an explicit limit (highly likely)
	KeySuffix += FString::FromInt(EngineSettings->DefaultBoneInfluenceLimit);

	// Include the Nanite version and settings only when the cached payload depends on it, meaning the target uses the Nanite
	// resources, or the fallback is built by Nanite reduction. Unreduced fallbacks simply use the input mesh data, so we can
	// reduce churn of unaffected assets by excluding the Nanite part of the key for those platforms/assets.
	const bool bNaniteRequired = DoesTargetPlatformSupportNanite(TargetPlatform) || IsNaniteFallbackPotentiallyReduced();
	const bool bUsesNaniteBuild = Mesh.IsNaniteEnabled() && bNaniteRequired;

	if (bUsesNaniteBuild)
	{
		TempBytes.Reset();
		FMemoryWriter Ar(TempBytes, /*bIsPersistent=*/ true);
		UE::MeshBuild::SerializeNaniteSettingsForDDC(Ar, Mesh.NaniteSettings, false /* Is force enabled */);

		if (Mesh.IsNaniteAssembly() && NaniteAssembliesSupported())
		{
			// include a hash of the references' DDC keys to invalidate the assembly when its references change
			check(Mesh.HasCachedNaniteAssemblyReferences());

			TMemoryHasher<FXxHash64Builder, FXxHash64> HashAr;
			HashAr.SetIsPersistent(true);

			for (USkeletalMesh* Reference : Mesh.AssemblyReferenceCache)
			{
				if (Reference != nullptr)
				{
					FString RefKey = Reference->BuildDerivedDataKey(TargetPlatform);
					HashAr << RefKey;
				}
				else
				{
					static FString MissingKey = "!!!MISSING!!!";
					HashAr << MissingKey;
				}
			}

			uint64 AssemblyDataHash = HashAr.Finalize().Hash;
			Ar << AssemblyDataHash;
		}

		const uint8* SettingsAsBytes = TempBytes.GetData();
		KeySuffix.Reserve(KeySuffix.Len() + TempBytes.Num() + 1);
		for (int32 ByteIndex = 0; ByteIndex < TempBytes.Num(); ++ByteIndex)
		{
			ByteToHex(SettingsAsBytes[ByteIndex], KeySuffix);
		}

		if (UE::MeshBuild::FNaniteBuildSettings::ShouldUseSourceMeshForUVDensity(Mesh.NaniteSettings))
		{
			KeySuffix += TEXT("_SMUVD_");
		}

		// Nanite skeletal mesh version
		KeySuffix += TEXT("_NSK_WIP_3");

		// Nanite cloth data version. Only meshes with clothing assets are affected, so other meshes keep their key.
		if (Mesh.GetPartial<FSkeletalMeshEngineData>().GetMeshClothingAssets().Num() > 0)
		{
			KeySuffix += GNaniteClothDataVersion;
		}

		// Nanite deformation data version. Only meshes built with it get the UV rectangles of their cluster groups, so other meshes keep
		// their key.
		if (Mesh.BuildsNaniteDeformationData())
		{
			KeySuffix += GNaniteDeformationDataVersion;
			KeySuffix += FString::Printf(TEXT("_UV%d"), CVarNaniteDeformationUniqueUVs.GetValueOnAnyThread());
			if (Mesh.bSupportNaniteDeformation)
			{
				KeySuffix += TEXT("_ALL");
			}
		}

		// Now that we take vertex colors into account, add it to the key
		if (Mesh.GetHasVertexColors())
		{
			KeySuffix += TEXT("_NSK_VC");
		}

		static const FString CachedNaniteVersion = Nanite::IBuilderModule::Get().GetVersionString();
		KeySuffix += *CachedNaniteVersion;
	}

	KeySuffix += EngineSettings->bStoreDuplicatedVertices ? TEXT("_SDV_1") : TEXT("_SDV_0");

	// Include the render mesh build version, if set to non-default (shared with incremental-cook dependency hashing).
	KeySuffix += GetBuildVersionKeySuffix(Mesh.GetBuildVersion());

	// Invalidate the DDC for meshes that use the "Optimize For Instancing" (unified bone map)
	// path so they rebuild with the unified-bone-map-aware RequiredBones/reparent-target fixes.
	// Only append when the setting is enabled on any LOD so existing meshes that don't use
	// unified bone maps keep their current DDC key and aren't forced to rebuild.
	{
		bool bAnyLODOptimizeForInstancing = false;

		for (int32 LODIndex = 0; LODIndex < Mesh.GetLODNum(); ++LODIndex)
		{
			if (const FSkeletalMeshLODInfo* LODInfo = Mesh.GetLODInfo(LODIndex))
			{
				if (LODInfo->BuildSettings.bOptimizeForInstancing)
				{
					bAnyLODOptimizeForInstancing = true;
					break;
				}
			}
		}

		if (bAnyLODOptimizeForInstancing)
		{
			KeySuffix += TEXT("_UBM_REPARENT_02");

			// Skin weight profile data is built in unified bone indices.
			if (!Mesh.GetSkinWeightProfiles().IsEmpty())
			{
				KeySuffix += TEXT("_SWP_BONES_01");
			}
		}
	}

#if PLATFORM_CPU_ARM_FAMILY
	// Separate out arm keys as x64 and arm64 clang do not generate the same data for a given
	// input. Add the arm specifically so that a) we avoid rebuilding the current DDC and
	// b) we can remove it once we get arm64 to be consistent.
	KeySuffix.Append(TEXT("_arm64"));
#endif

	// When the global direct-conversion override CVar is active, alter the DDC key so overridden builds
	// do not collide with or pollute the normal per-asset DDC entries.
	if (DirectConversionOverride == 0)
	{
		KeySuffix += TEXT("_DCOVR0");
	}
	else if (DirectConversionOverride > 0)
	{
		KeySuffix += TEXT("_DCOVR1");
	}

	static UE::DerivedData::FCacheBucket LegacyBucket(TEXTVIEW("LegacySKELETALMESH"), TEXTVIEW("SkeletalMesh"));
	return UE::DerivedData::BuildLegacyCacheKeyString(
		TEXT("SKELETALMESH"),
		GetSkeletalMeshDerivedDataVersion(),
		KeySuffix
	);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Render data of cook platforms

void FSkeletalMeshBuildData::CachePlatform(const ITargetPlatform* TargetPlatform, FSkeletalMeshRenderData& PlatformRenderData, bool bIsSerializeSaving)
{
	//Cache the platform, dcc should be valid so it will be fast
	check(TargetPlatform);

	USkeletalMesh& Mesh = GetOwner();
	if (!Mesh.HasCachedNaniteAssemblyReferences() &&
		ensureMsgf(IsInGameThread(), TEXT("Nanite Assembly references were not pre-cached on the game thread. Build will likely fail")))
	{
		Mesh.RecacheNaniteAssemblyReferences();
	}

	FSkinnedAssetBuildContext Context;
	Context.bIsSerializeSaving = bIsSerializeSaving;
	UE::SkeletalMeshRenderData::Cache(PlatformRenderData, TargetPlatform, &Mesh, &Context);
	if (Context.FinishBuildMorphTargetData.IsValid())
	{
		// Morph target is only supported on USkeletalMesh
		Context.FinishBuildMorphTargetData->ApplyEditorData(&Mesh, Context.bIsSerializeSaving);
	}
}

FSkeletalMeshRenderData& FSkeletalMeshBuildData::GetPlatformRenderData(const ITargetPlatform* TargetPlatform, bool bIsSerializeSaving)
{
	USkeletalMesh& Mesh = GetOwner();
	const FString PlatformDerivedDataKey = Mesh.BuildDerivedDataKey(TargetPlatform);
	FSkeletalMeshRenderData* PlatformRenderData = Mesh.GetResourceForRendering();
	if (Mesh.GetOutermost()->bIsCookedForEditor)
	{
		check(PlatformRenderData);
		return *PlatformRenderData;
	}

	const bool bTargetRequiresCPUMorphTangents = TargetPlatform != nullptr
		&& !TargetPlatform->IsServerOnly()
		&& UE::MorphTargetBuild::DoesCookTargetRequireCPUMorphTangents(*TargetPlatform);
	const EShaderPlatform TargetMorphShaderPlatform = TargetPlatform != nullptr
		? UE::MorphTargetBuild::GetCookTargetMorphShaderPlatform(*TargetPlatform)
		: GMaxRHIShaderPlatform;

	auto IsMorphBufferCompatibleForPlatform = [&Mesh, bTargetRequiresCPUMorphTangents, TargetMorphShaderPlatform](const FSkeletalMeshRenderData& Candidate) -> bool
	{
		if (Mesh.GetNumMorphTargets() == 0)
		{
			return true;
		}
		for (const FSkeletalMeshLODRenderData& LODData : Candidate.LODRenderData)
		{
			if (!LODData.MorphTargetVertexInfoBuffers.IsMorphResourcesInitialized())
			{
				continue;
			}
			if (bTargetRequiresCPUMorphTangents)
			{
				if (LODData.MorphTargetVertexInfoBuffers.IsRHIInitialized()
					|| !LODData.MorphTargetVertexInfoBuffers.IsMorphCPUDataValid()
					|| !LODData.MorphTargetVertexInfoBuffers.HasCookedCPUMorphTangentsForShaderPlatform(TargetMorphShaderPlatform))
				{
					return false;
				}
			}
			else if (LODData.MorphTargetVertexInfoBuffers.HasEncodedTangentsForAllVertices()
				&& FMorphTargetVertexInfoBuffers::IsPlatformShaderSupported(TargetMorphShaderPlatform))
			{
				return false;
			}
		}
		return true;
	};

	while (PlatformRenderData && (PlatformRenderData->DerivedDataKey != PlatformDerivedDataKey || !IsMorphBufferCompatibleForPlatform(*PlatformRenderData)))
	{
		PlatformRenderData = PlatformRenderData->NextCachedRenderData.Get();
	}

	if (PlatformRenderData == nullptr)
	{
		// Cache render data for this platform and insert it in to the linked list.
		PlatformRenderData = new FSkeletalMeshRenderData();
		CachePlatform(TargetPlatform, *PlatformRenderData, bIsSerializeSaving);
		check(PlatformRenderData->DerivedDataKey == PlatformDerivedDataKey);
		Swap(PlatformRenderData->NextCachedRenderData, Mesh.GetResourceForRendering()->NextCachedRenderData);
		Mesh.GetResourceForRendering()->NextCachedRenderData = TUniquePtr<FSkeletalMeshRenderData>(PlatformRenderData);
	}
	check(PlatformRenderData->DerivedDataKey == PlatformDerivedDataKey);
	check(PlatformRenderData);
	return *PlatformRenderData;
}

FScopedSkeletalMeshRenderData::FScopedSkeletalMeshRenderData(USkeletalMesh* InMesh)
{
	Mesh = InMesh;
	if (Mesh)
	{
		// Lock the skeletal mesh properties, since getting the render data of a platform can cache it (GetPlatformRenderData -> CachePlatform -> Cache),
		// which could be called by other threads at the same time
		Lock = Mesh->LockPropertiesUntil();
	}
}

FScopedSkeletalMeshRenderData::~FScopedSkeletalMeshRenderData()
{
	if (Lock)
	{
		check(Mesh);
		Lock->Trigger();
		//After we trigger the event we must tick the FSkinnedAssetCompilingManager so it clear the skeletal mesh AsyncTask and call
		//FinishAsyncTaskInternal to terminate the LockPropertiesUntil
		FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
	}

	Data = nullptr;
	Mesh = nullptr;
	Lock = nullptr;
}

const FSkeletalMeshRenderData* FScopedSkeletalMeshRenderData::GetData() const
{
	return Data;
}

void FSkeletalMeshBuildData::GetPlatformSkeletalMeshRenderData(const ITargetPlatform* TargetPlatform, FScopedSkeletalMeshRenderData& Out)
{
	if (Out.Mesh && Out.Lock)
	{
		constexpr bool bIsSerializeSaving = false;
		Out.Data = &Out.Mesh->GetPartial<FSkeletalMeshBuildData>().GetPlatformRenderData(TargetPlatform, bIsSerializeSaving);
	}
}

void FSkeletalMeshBuildData::PrepareDerivedDataForActiveTargetPlatforms()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(USkeletalMesh::PrepareDerivedDataForActiveTargetPlatforms);

	ITargetPlatformManagerModule& TargetPlatformManager = GetTargetPlatformManagerRef();
	ITargetPlatform* RunningPlatform = TargetPlatformManager.GetRunningTargetPlatform();
	const TArray<ITargetPlatform*>& TargetPlatforms = TargetPlatformManager.GetActiveTargetPlatforms();
	for (int32 PlatformIndex = 0; PlatformIndex < TargetPlatforms.Num(); ++PlatformIndex)
	{
		ITargetPlatform* Platform = TargetPlatforms[PlatformIndex];
		if (Platform != RunningPlatform)
		{
			// Make sure to cache platform data so it doesn't happen lazily during serialization of the skeletal mesh
			constexpr bool bIsSerializeSaving = false;
			GetPlatformRenderData(Platform, bIsSerializeSaving);
		}
	}
}

bool FSkeletalMeshBuildData::IsCachedCookedPlatformDataLoaded(const ITargetPlatform* TargetPlatform)
{
	// Make sure to cache platform data so it doesn't happen lazily during serialization of the skeletal mesh
	constexpr bool bIsSerializeSaving = false;
	GetPlatformRenderData(TargetPlatform, bIsSerializeSaving);
	ValidateBoneWeights(TargetPlatform);
	return true;
}

void FSkeletalMeshBuildData::ClearAllCachedCookedPlatformData()
{
	FSkeletalMeshRenderData& RenderData = *GetOwner().GetResourceForRendering();
	RenderData.NextCachedRenderData.Reset();
	Nanite::DropBulkData(*RenderData.NaniteResourcesPtr);

	if (FApp::CanEverRender())
	{
		// We need to keep the ddc editor data LODModel for rendering; it can be different (The number of sections, the number of vertices, the number of morphtargets) because of chunking, build or reduction setting that are or will be per platform.
		//Normally this call should be able to read values out of ddc rather than rebuilding, because the ddc for the running platform was cached when we loaded the asset.
		ITargetPlatform* RunningPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
		check(RunningPlatform != nullptr);
		FSkeletalMeshRenderData RunningPlatformSkeletalMeshRenderData;
		constexpr bool bIsSerializeSaving = false;
		CachePlatform(RunningPlatform, RunningPlatformSkeletalMeshRenderData, bIsSerializeSaving);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Render data of the running platform

namespace InternalSkeletalMeshHelper
{
	/**
	 * We want to recreate the LODMaterialMap correctly. The hypothesis is the original section will always be the same when we build the skeletalmesh
	 * Max GPU bone per section which drive the chunking which can generate different number of section but the number of original section will always be the same.
	 * So we simply reset the LODMaterialMap and rebuild it with the backup we took before building the skeletalmesh.
	 */
	static void CreateLodMaterialMapBackup(const USkeletalMesh& SkeletalMesh, TMap<int32, TArray<int16>>& BackupSectionsPerLOD)
	{
		BackupSectionsPerLOD.Reset();
		const FSkeletalMeshModel* ImportedModel = SkeletalMesh.GetImportedModel();
		if (!ImportedModel)
		{
			return;
		}
		//Create the backup
		for (int32 LODIndex = 0; LODIndex < SkeletalMesh.GetLODNum(); ++LODIndex)
		{
			const FSkeletalMeshLODInfo* LODInfoEntry = SkeletalMesh.GetLODInfo(LODIndex);
			//Do not backup/restore LODMaterialMap if...
			if (!ImportedModel->LODModels.IsValidIndex(LODIndex)
				|| LODInfoEntry == nullptr
				|| LODInfoEntry->LODMaterialMap.Num() == 0 //If there is no LODMaterialMap we have nothing to backup
				|| SkeletalMesh.GetPartial<FSkeletalMeshBuildData>().IsReductionActive(LODIndex) //Reduction will manage the LODMaterialMap, avoid backup restore
				|| !SkeletalMesh.HasMeshDescription(LODIndex)) //Legacy asset are not build, avoid backup restore
			{
				continue;
			}
			const FSkeletalMeshLODModel& LODModel = ImportedModel->LODModels[LODIndex];
			TArray<int16>& BackupSections = BackupSectionsPerLOD.FindOrAdd(LODIndex);
			const int32 SectionCount = LODModel.Sections.Num();
			BackupSections.Reserve(SectionCount);

			bool bHasIndexedParentSection = false;
			for (int32 SectionIndex = 0; SectionIndex < SectionCount; ++SectionIndex)
			{
				const FSkelMeshSection& Section = LODModel.Sections[SectionIndex];
				if (Section.ChunkedParentSectionIndex == INDEX_NONE && Section.OriginalDataSectionIndex >= 0)
				{
					bHasIndexedParentSection = true;
					break;
				}
			}

			for (int32 SectionIndex = 0; SectionIndex < SectionCount; ++SectionIndex)
			{
				const FSkelMeshSection& Section = LODModel.Sections[SectionIndex];
				if (Section.ChunkedParentSectionIndex == INDEX_NONE)
				{
					const int16 MaterialMapValue = LODInfoEntry->LODMaterialMap.IsValidIndex(SectionIndex)
						? static_cast<int16>(LODInfoEntry->LODMaterialMap[SectionIndex])
						: static_cast<int16>(INDEX_NONE);
					if (bHasIndexedParentSection)
					{
						if (Section.OriginalDataSectionIndex >= 0)
						{
							// Index BackupSections by OriginalDataSectionIndex so RestoreLodMaterialMapBackup matches
							// each section's override even when physical parent-section order differs from OriginalDataSectionIndex.
							if (BackupSections.Num() <= Section.OriginalDataSectionIndex)
							{
								const int32 OldNum = BackupSections.Num();
								BackupSections.SetNum(Section.OriginalDataSectionIndex + 1);
								for (int32 FillIndex = OldNum; FillIndex < BackupSections.Num(); ++FillIndex)
								{
									BackupSections[FillIndex] = INDEX_NONE;
								}
							}
							BackupSections[Section.OriginalDataSectionIndex] = MaterialMapValue;
						}
					}
					else
					{
						BackupSections.Add(MaterialMapValue);
					}
				}
			}
		}
	}

	static void RestoreLodMaterialMapBackup(USkeletalMesh& SkeletalMesh, const TMap<int32, TArray<int16>>& BackupSectionsPerLOD)
	{
		const FSkeletalMeshModel* ImportedModel = SkeletalMesh.GetImportedModel();
		if (!ImportedModel)
		{
			return;
		}

		for (int32 LODIndex = 0; LODIndex < SkeletalMesh.GetLODNum(); ++LODIndex)
		{
			FSkeletalMeshLODInfo* LODInfoEntry = SkeletalMesh.GetLODInfo(LODIndex);
			if (!ImportedModel->LODModels.IsValidIndex(LODIndex) || LODInfoEntry == nullptr)
			{
				continue;
			}
			const TArray<int16>* BackupSectionsPtr = BackupSectionsPerLOD.Find(LODIndex);
			if (!BackupSectionsPtr || BackupSectionsPtr->IsEmpty())
			{
				continue;
			}

			const TArray<int16>& BackupSections = *BackupSectionsPtr;
			const FSkeletalMeshLODModel& LODModel = ImportedModel->LODModels[LODIndex];
			LODInfoEntry->LODMaterialMap.Reset();
			const int32 SectionCount = LODModel.Sections.Num();
			for (int32 SectionIndex = 0; SectionIndex < SectionCount; ++SectionIndex)
			{
				const FSkelMeshSection& Section = LODModel.Sections[SectionIndex];
				int16 NewLODMaterialMapValue = INDEX_NONE;
				if (BackupSections.IsValidIndex(Section.OriginalDataSectionIndex))
				{
					NewLODMaterialMapValue = BackupSections[Section.OriginalDataSectionIndex];
				}
				LODInfoEntry->LODMaterialMap.Add(NewLODMaterialMapValue);
			}
		}
	}
} //namespace InternalSkeletalMeshHelper

void FSkeletalMeshBuildData::CacheDerivedData(FSkinnedAssetCompilationContext& Context)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(USkeletalMesh::CacheDerivedData);

	// Cache derived data for the running platform.
	ITargetPlatform* RunningPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	check(RunningPlatform);

	USkeletalMesh& Mesh = GetOwner();
	Mesh.AllocateResourceForRendering();

	// Warn if the platform support minimal number of per vertex bone influences
	ValidateBoneWeights(RunningPlatform);

	//LODMaterialMap from LODInfo is store in the uasset and not in the DDC, so we want to fix it here
	//to cover the post load and the post edit change. The build can change the number of section and LODMaterialMap is index per section
	//TODO, move LODMaterialmap functionality into the LODModel UserSectionsData which are index per original section (imported section).
	TMap<int32, TArray<int16>> BackupSectionsPerLOD;
	InternalSkeletalMeshHelper::CreateLodMaterialMapBackup(Mesh, BackupSectionsPerLOD);

	UE::SkeletalMeshRenderData::Cache(*Mesh.GetSkeletalMeshRenderData(), RunningPlatform, &Mesh, &Context);

	if (Mesh.IsNaniteAssembly())
	{
		Mesh.CalculateExtendedBounds(); // Recaching the render data may mean our bounds have changed
	}

	InternalSkeletalMeshHelper::RestoreLodMaterialMapBackup(Mesh, BackupSectionsPerLOD);
}

void FSkeletalMeshBuildData::ValidateBoneWeights(const ITargetPlatform* TargetPlatform) const
{
	if (TargetPlatform->SupportsFeature(ETargetPlatformFeatures::MobileRendering))
	{
		const USkeletalMesh& Mesh = GetOwner();
		const FSkeletalMeshModel* Model = GetImportedModel();
		if (!Model)
		{
			return;
		}
		for (int32 LODIndex = 0; LODIndex < Mesh.GetLODNum(); ++LODIndex)
		{
			if (!Model->LODModels.IsValidIndex(LODIndex))
			{
				continue;
			}

			int32 MaxBoneInfluences = Model->LODModels[LODIndex].GetMaxBoneInfluences();
			if (MaxBoneInfluences > 12 )
			{
				UE_LOGF(LogSkeletalMesh, Warning, "Mesh: %ls has more than 12 max bone influences, it has: %d", *Mesh.GetFullName(), MaxBoneInfluences);
			}
		}
	}
}

#endif // WITH_EDITOR
