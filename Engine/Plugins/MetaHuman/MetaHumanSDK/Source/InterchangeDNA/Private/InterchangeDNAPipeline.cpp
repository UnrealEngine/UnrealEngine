// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InterchangeDNAPipeline.h"

#include "Animation/Skeleton.h"
#include "DNACommon.h"
#include "DNAReader.h"
#include "DNAUtils.h"
#include "Engine/SkeletalMesh.h"
#include "InterchangeSourceData.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Nodes/InterchangeFactoryBaseNode.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Logging/StructuredLog.h"
#include "Misc/Paths.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeDNAPipeline)

DEFINE_LOG_CATEGORY_STATIC(LogInterchangeDNAPipeline, Log, All);

namespace UE::Interchange::DNAPipeline::Private
{
	// Open a Definition-layer reader; only that layer holds the names we register.
	static TSharedPtr<IDNAReader> OpenDefinitionReader(const TArray<TWeakObjectPtr<const UInterchangeSourceData>>& InSourceDatas)
	{
		for (const TWeakObjectPtr<const UInterchangeSourceData>& WeakSourceData : InSourceDatas)
		{
			const UInterchangeSourceData* SourceData = WeakSourceData.Get();
			if (!SourceData)
			{
				continue;
			}

			const FString Filename = SourceData->GetFilename();
			const FString Extension = FPaths::GetExtension(Filename);
			// .dna (drag-drop) and .mhdna (written by ExecuteGenerateSkelMesh) are both DNA sources.
			if (!Extension.Equals(TEXT("dna"),   ESearchCase::IgnoreCase)
			 && !Extension.Equals(TEXT("mhdna"), ESearchCase::IgnoreCase))
			{
				continue;
			}

			if (!FPaths::FileExists(Filename))
			{
				continue;
			}

			TSharedPtr<IDNAReader> Reader = ReadDNAFromFile(Filename, EDNADataLayer::Definition);
			if (Reader.IsValid())
			{
				return Reader;
			}
		}
		return nullptr;
	}

	// True if a skeletal mesh outside this import references InSkeleton. Meshes from this import are
	// excluded so a normal re-generate of the DNA's own _SKM isn't treated as sharing.
	static bool IsSkeletonSharedByExternalMesh(const UInterchangeBaseNodeContainer* InNodeContainer, const USkeleton* InSkeleton)
	{
		if (!InSkeleton)
		{
			return false;
		}
		// Fail closed: a caller without a container can't verify sharing, so assume shared.
		if (!InNodeContainer)
		{
			return true;
		}

		// Meshes from this import, excluded from the check below. Base-node iterate + class filter avoids
		// depending on the concrete factory-node module.
		TSet<FSoftObjectPath> ImportedMeshPaths;
		InNodeContainer->IterateNodesOfType<UInterchangeFactoryBaseNode>(
			[&ImportedMeshPaths](const FString& /*NodeKey*/, UInterchangeFactoryBaseNode* FactoryNode)
			{
				const UClass* ObjectClass = FactoryNode->GetObjectClass();
				if (!ObjectClass || !ObjectClass->IsChildOf(USkeletalMesh::StaticClass()))
				{
					return;
				}
				FSoftObjectPath MeshPath;
				if (FactoryNode->GetCustomReferenceObject(MeshPath) && MeshPath.IsValid())
				{
					ImportedMeshPaths.Add(MeshPath);
				}
			});

		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
		IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

		FARFilter Filter;
		Filter.ClassPaths.Add(USkeletalMesh::StaticClass()->GetClassPathName());
		// Recursive so subclasses match too, consistent with the IsChildOf check above.
		Filter.bRecursiveClasses = true;
		Filter.TagsAndValues.Add(TEXT("Skeleton"), FAssetData(InSkeleton).GetExportTextName());

		// Fail closed on an unverifiable registry: either the query itself failed, or a scan is still
		// in progress and the result set may be incomplete -- in both cases we can't decide sharing
		// safely, so assume shared.
		TArray<FAssetData> SkeletalMeshAssetData;
		if (!AssetRegistry.GetAssets(Filter, SkeletalMeshAssetData) || AssetRegistry.IsLoadingAssets())
		{
			return true;
		}

		for (const FAssetData& AssetData : SkeletalMeshAssetData)
		{
			if (!ImportedMeshPaths.Contains(AssetData.GetSoftObjectPath()))
			{
				return true;
			}
		}
		return false;
	}

	// Dots -> underscores so names match what AnimNode_RigLogic looks up (see FDNAIndexMapping::MapControlCurves).
	static FName MakeCurveName(FString InDNAName)
	{
		InDNAName.ReplaceCharInline(TEXT('.'), TEXT('_'));
		return FName(*InDNAName);
	}

	// Mirrors ClassifyDriverJointAttribute (RigLogicModule/DNAIndexMapping.cpp): names of the form
	// "<bone>.{x|y|z|w|qx|qy|qz|qw}" where the "<bone>" prefix resolves to a bone in the reference
	// skeleton -- these are joint-transform drivers consumed by FAnimNode_RigLogic's driver-joint
	// pass, not curves.
	static bool IsDriverJointAttribute(const FString& InRawControlName, const FReferenceSkeleton& InRefSkeleton)
	{
		if (!InRawControlName.EndsWith(TEXT(".x"))  && !InRawControlName.EndsWith(TEXT(".qx"))
		 && !InRawControlName.EndsWith(TEXT(".y"))  && !InRawControlName.EndsWith(TEXT(".qy"))
		 && !InRawControlName.EndsWith(TEXT(".z"))  && !InRawControlName.EndsWith(TEXT(".qz"))
		 && !InRawControlName.EndsWith(TEXT(".w"))  && !InRawControlName.EndsWith(TEXT(".qw")))
		{
			return false;
		}
		int32 IndexOfLastDot = INDEX_NONE;
		InRawControlName.FindLastChar('.', IndexOfLastDot);
		if (IndexOfLastDot == INDEX_NONE)
		{
			return false;
		}
		const FString PrefixName = InRawControlName.Mid(0, IndexOfLastDot);
		return InRefSkeleton.FindBoneIndex(FName(*PrefixName)) != INDEX_NONE;
	}
}

void UInterchangeDNAPipeline::ExecutePipeline(
	UInterchangeBaseNodeContainer* InBaseNodeContainer,
	const TArray<UInterchangeSourceData*>& InSourceDatas,
	const FString& InContentBasePath)
{
	// Cache source datas so ExecutePostImportPipeline can re-open the .dna after the Skeleton is created.
	CachedSourceDatas.Reset(InSourceDatas.Num());
	for (const UInterchangeSourceData* SourceData : InSourceDatas)
	{
		CachedSourceDatas.Emplace(SourceData);
	}

	Super::ExecutePipeline(InBaseNodeContainer, InSourceDatas, InContentBasePath);
}

void UInterchangeDNAPipeline::ExecutePostImportPipeline(
	const UInterchangeBaseNodeContainer* InBaseNodeContainer,
	const FString& InNodeKey,
	UObject* InCreatedAsset,
	bool bInIsAReimport)
{
	using namespace UE::Interchange::DNAPipeline::Private;

	Super::ExecutePostImportPipeline(InBaseNodeContainer, InNodeKey, InCreatedAsset, bInIsAReimport);

	USkeleton* Skeleton = Cast<USkeleton>(InCreatedAsset);
	if (!Skeleton)
	{
		return;
	}

	// Fail closed: can't verify sharing without a container, so skip writes.
	if (!InBaseNodeContainer)
	{
		UE_LOGFMT(LogInterchangeDNAPipeline, Log,
			"Skeleton '{Name}': node container unavailable; skipping DNA curve metadata registration as a precaution.",
			Skeleton->GetName());
		return;
	}

	// User-selected existing skeleton (e.g. Face_Archetype_Skeleton): don't mutate it, regardless of
	// current asset-registry references (they can be sparse before other meshes are imported).
	if (CommonSkeletalMeshesAndAnimationsProperties
		&& !CommonSkeletalMeshesAndAnimationsProperties->Skeleton.IsNull())
	{
		UE_LOGFMT(LogInterchangeDNAPipeline, Log,
			"Skeleton '{Name}' was supplied by the user; skipping DNA curve metadata registration.",
			Skeleton->GetName());
		return;
	}

	// Leave shared skeletons untouched: adding curve metadata mutates an asset other meshes depend on.
	if (IsSkeletonSharedByExternalMesh(InBaseNodeContainer, Skeleton))
	{
		UE_LOGFMT(LogInterchangeDNAPipeline, Log,
			"Skeleton '{Name}' is shared by another skeletal mesh; skipping DNA curve metadata registration.",
			Skeleton->GetName());
		return;
	}

	TSharedPtr<IDNAReader> Reader = OpenDefinitionReader(CachedSourceDatas);
	if (!Reader.IsValid())
	{
		UE_LOGFMT(LogInterchangeDNAPipeline, Warning,
			"Skeleton '{Name}' was generated by the DNA pipeline but no definition-layer DNA reader could "
			"be opened from the import source data; DNA curve metadata will not be added.",
			Skeleton->GetName());
		return;
	}

	// Registration is additive: existing metadata is preserved; stale entries are not pruned.
	Skeleton->Modify();

	// Mesh blend-shape channels -> morph-target curves ("{Mesh}__{BlendShape}").
	const uint16 NumChannelMappings = Reader->GetMeshBlendShapeChannelMappingCount();
	for (uint16 MappingIndex = 0; MappingIndex < NumChannelMappings; ++MappingIndex)
	{
		const FMeshBlendShapeChannelMapping Mapping = Reader->GetMeshBlendShapeChannelMapping(MappingIndex);
		const FString MeshName       = Reader->GetMeshName(static_cast<uint16>(Mapping.MeshIndex));
		const FString BlendShapeName = Reader->GetBlendShapeChannelName(static_cast<uint16>(Mapping.BlendShapeChannelIndex));
		const FName   CurveName      = MakeCurveName(FString::Printf(TEXT("%s__%s"), *MeshName, *BlendShapeName));
		Skeleton->AccumulateCurveMetaData(CurveName, /*bMaterialSet=*/false, /*bMorphtargetSet=*/true);
	}

	// Raw controls -> anim curves (CTRL_*), via AddCurveMetaData (AccumulateCurveMetaData early-outs when
	// both type flags are false). Joint-transform drivers are skipped (see IsDriverJointAttribute).
	const FReferenceSkeleton& RefSkeleton = Skeleton->GetReferenceSkeleton();
	const uint16 NumRawControls = Reader->GetRawControlCount();
	int32 NumDriverJointsFiltered = 0;
	for (uint16 ControlIndex = 0; ControlIndex < NumRawControls; ++ControlIndex)
	{
		const FString RawControlName = Reader->GetRawControlName(ControlIndex);
		if (IsDriverJointAttribute(RawControlName, RefSkeleton))
		{
			++NumDriverJointsFiltered;
			continue;
		}
		Skeleton->AddCurveMetaData(MakeCurveName(RawControlName), /*bTransact=*/false);
	}

	// Animated maps -> material curves (AM__*).
	const uint16 NumAnimatedMaps = Reader->GetAnimatedMapCount();
	for (uint16 MapIndex = 0; MapIndex < NumAnimatedMaps; ++MapIndex)
	{
		const FName CurveName = MakeCurveName(Reader->GetAnimatedMapName(MapIndex));
		Skeleton->AccumulateCurveMetaData(CurveName, /*bMaterialSet=*/true, /*bMorphtargetSet=*/false);
	}

	UE_LOGFMT(LogInterchangeDNAPipeline, Log,
		"DNA curve metadata applied to Skeleton '{Name}': {Raw} raw control(s) registered "
		"({Filtered} joint-driver attribute(s) filtered), {Maps} animated map(s), "
		"{Blend} blend-shape channel mapping(s).",
		Skeleton->GetName(),
		static_cast<int32>(NumRawControls) - NumDriverJointsFiltered,
		NumDriverJointsFiltered,
		NumAnimatedMaps,
		NumChannelMappings);
}
