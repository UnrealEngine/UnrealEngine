// Copyright Epic Games, Inc. All Rights Reserved.

#include "Volume/InterchangeSparseVolumeTextureFactory.h"

#include "InterchangeAssetImportData.h"
#include "InterchangeImportCommon.h"
#include "InterchangeResult.h"
#include "InterchangeSparseVolumeTextureFactoryNode.h"
#include "InterchangeTranslatorBase.h"
#include "InterchangeVolumeNode.h"
#include "Nodes/InterchangeBaseNode.h"
#include "Volume/InterchangeVolumeDefinitions.h"
#include "Volume/InterchangeVolumePayloadData.h"
#include "Volume/InterchangeVolumePayloadInterface.h"

#include "Async/ParallelFor.h"
#include "Async/TaskGraphInterfaces.h"
#include "Misc/CoreStats.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/EditorBulkData.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "UDIMUtilities.h"
#include "UObject/ObjectMacros.h"
#if WITH_EDITORONLY_DATA
#include "EditorFramework/AssetImportData.h"
#endif	  // WITH_EDITORONLY_DATA

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeSparseVolumeTextureFactory)

#define LOCTEXT_NAMESPACE "InterchangeSparseVolumeTextureFactory"

namespace UE::InterchangeSparseVolumeTextureFactory::Private
{
	// Returns the UInterchangeVolumeNodes referenced as targets by the provided UInterchangeSparseVolumeTextureFactoryNode
	TArray<const UInterchangeVolumeNode*> GetVolumeNodes(
		const UInterchangeSparseVolumeTextureFactoryNode* FactoryNode,
		const UInterchangeBaseNodeContainer* NodeContainer
	)
	{
		if (!FactoryNode || !NodeContainer)
		{
			return {};
		}

		TArray<const UInterchangeVolumeNode*> VolumeNodes;

		TArray<FString> TargetNodeUids;
		FactoryNode->GetTargetNodeUids(TargetNodeUids);

		for (int32 TargetNodeIndex = TargetNodeUids.Num() - 1; TargetNodeIndex >= 0; --TargetNodeIndex)
		{
			const UInterchangeBaseNode* BaseNode = NodeContainer->GetNode(TargetNodeUids[TargetNodeIndex]);
			if (const UInterchangeVolumeNode* VolumeNode = Cast<UInterchangeVolumeNode>(BaseNode))
			{
				VolumeNodes.Add(VolumeNode);
			}
		}

		return VolumeNodes;
	}

	// Returns the UInterchangeVolumeGridNodes referenced as dependencies by the provided UInterchangeVolumeNode
	TArray<const UInterchangeVolumeGridNode*> GetGridNodes(
		const UInterchangeVolumeNode* VolumeNode,
		const UInterchangeBaseNodeContainer* NodeContainer
	)
	{
		if (!VolumeNode || !NodeContainer)
		{
			return {};
		}

		TArray<FString> GridNodeUids;
		VolumeNode->GetGridDependencies(GridNodeUids);

		TArray<const UInterchangeVolumeGridNode*> Result;
		Result.Reserve(GridNodeUids.Num());
		for (const FString& GridNodeUid : GridNodeUids)
		{
			Result.Add(Cast<UInterchangeVolumeGridNode>(NodeContainer->GetNode(GridNodeUid)));
		}

		return Result;
	}

#if WITH_EDITOR
	void HashSourceFiles(TArray<FAssetImportInfo::FSourceFile>& SourceFiles)
	{
		// References:
		// - GenerateHashSourceFilesTasks from InterchangeTextureFactory.cpp

		struct FHashTask
		{
			FHashTask(FAssetImportInfo::FSourceFile* InSourceFile)
				: SourceFile(InSourceFile)
			{
			}

			ENamedThreads::Type GetDesiredThread()
			{
				return ENamedThreads::AnyBackgroundThreadNormalTask;
			}

			TStatId GetStatId() const
			{
				return GET_STATID(STAT_TaskGraph_OtherTasks);
			}

			static ESubsequentsMode::Type GetSubsequentsMode()
			{
				return ESubsequentsMode::TrackSubsequents;
			}

			void DoTask(ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
			{
				SourceFile->FileHash = FMD5Hash::HashFile(*SourceFile->RelativeFilename);
				SourceFile->Timestamp = IFileManager::Get().GetTimeStamp(*SourceFile->RelativeFilename);
			}

		private:
			FAssetImportInfo::FSourceFile* SourceFile;
		};

		FGraphEventArray TasksToDo;
		for (FAssetImportInfo::FSourceFile& SourceFile : SourceFiles)
		{
			TasksToDo.Add(TGraphTask<FHashTask>::CreateTask().ConstructAndDispatchWhenReady(&SourceFile));
		}

		ENamedThreads::Type NamedThread = IsInGameThread() ? ENamedThreads::GameThread : ENamedThreads::AnyThread;
		FTaskGraphInterface::Get().WaitUntilTasksComplete(TasksToDo, NamedThread);
	}
#endif	  // WITH_EDITOR

	// Actually fills in the provided SVT asset with the payload / source data
	void SetupSparseVolumeTexture(
		USparseVolumeTexture* SparseVolumeTexture,
		TArray<TOptional<UE::Interchange::FVolumePayloadData>>& ProcessedPayloads,
		bool bIsReimport
	)
	{
		UStreamableSparseVolumeTexture* Streamable = Cast<UStreamableSparseVolumeTexture>(SparseVolumeTexture);
		int32 NumPayloads = ProcessedPayloads.Num();
		if (!Streamable || NumPayloads < 1)
		{
			return;
		}

		bool bSucess = Streamable->BeginInitialize(NumPayloads);
		if (!bSucess)
		{
			return;
		}

		for (TOptional<UE::Interchange::FVolumePayloadData>& ProcessedPayload : ProcessedPayloads)
		{
			if (!ProcessedPayload.IsSet())
			{
				continue;
			}

			bSucess = Streamable->AppendFrame(ProcessedPayload->TextureData, ProcessedPayload->Transform);
			if (!bSucess)
			{
				return;
			}
		}

		bSucess = Streamable->EndInitialize();
		if (!bSucess)
		{
			return;
		}
	}

	// We have to convert the assignment info we spread out into individual string attributes on the factory node back into an
	// index-based description of assignment info via FAssignmentInfo, which will ultimately be converted into an
	// FOpenVDBImportOptions by the translator when retrieving the payload, as that is what the OpenVDB utils expect.
	//
	// It's probably for the best though, as this can just live in here and instead users would only interact with the string attributes
	// on the factory nodes
	TOptional<UE::Interchange::Volume::FAssignmentInfo> GetAssignmentInfo(
		UInterchangeSparseVolumeTextureFactoryNode* FactoryNode,
		TArray<const UInterchangeVolumeNode*>& VolumeNodes,
		const UInterchangeBaseNodeContainer* NodeContainer
	)
	{
		using namespace UE::Interchange::Volume;

		if (!FactoryNode || !NodeContainer || VolumeNodes.Num() == 0)
		{
			return {};
		}

		FAssignmentInfo Result;
		Result.bIsSequence = VolumeNodes.Num() > 1;

		TArray<const UInterchangeVolumeGridNode*> OrderedGridNodes;
		{
			// The grid dependency order still matches the grid order in the OpenVDB file.
			//
			// If we're importing multiple volume nodes, it's implied that they're separate frames of the same animated SparseVolumeTexture,
			// and that means they should have the same grid and assignment, so picking any volume node should do
			TArray<FString> GridNodeUids;
			VolumeNodes[0]->GetGridDependencies(GridNodeUids);

			OrderedGridNodes.Reserve(GridNodeUids.Num());
			for (const FString& GridNodeUid : GridNodeUids)
			{
				const UInterchangeVolumeGridNode* GridNode = Cast<UInterchangeVolumeGridNode>(NodeContainer->GetNode(GridNodeUid));
				ensure(GridNode);

				OrderedGridNodes.Add(GridNode);
			}
		}

		TMap<FString, int32> GridNameToIndex;
		GridNameToIndex.Reserve(OrderedGridNodes.Num());
		for (int32 Index = 0; Index < OrderedGridNodes.Num(); ++Index)
		{
			const UInterchangeVolumeGridNode* GridNode = OrderedGridNodes[Index];
			GridNameToIndex.Add(GridNode->GetDisplayLabel(), Index);
		}

		// Convert formats
		{
			EInterchangeSparseVolumeTextureFormat Format;

			Result.Attributes[0].Format = EInterchangeSparseVolumeTextureFormat::Float16;
			if (FactoryNode->GetCustomAttributesADataType(Format))
			{
				Result.Attributes[0].Format = Format;
			}

			Result.Attributes[1].Format = EInterchangeSparseVolumeTextureFormat::Float16;
			if (FactoryNode->GetCustomAttributesBDataType(Format))
			{
				Result.Attributes[1].Format = Format;
			}
		}

		// Convert channels
		using GetterFunc = decltype(&UInterchangeSparseVolumeTextureFactoryNode::GetCustomAttributesAChannelX);
		static const TArray<GetterFunc> AttributeChannelGetters = {
			&UInterchangeSparseVolumeTextureFactoryNode::GetCustomAttributesAChannelX,
			&UInterchangeSparseVolumeTextureFactoryNode::GetCustomAttributesAChannelY,
			&UInterchangeSparseVolumeTextureFactoryNode::GetCustomAttributesAChannelZ,
			&UInterchangeSparseVolumeTextureFactoryNode::GetCustomAttributesAChannelW,
			&UInterchangeSparseVolumeTextureFactoryNode::GetCustomAttributesBChannelX,
			&UInterchangeSparseVolumeTextureFactoryNode::GetCustomAttributesBChannelY,
			&UInterchangeSparseVolumeTextureFactoryNode::GetCustomAttributesBChannelZ,
			&UInterchangeSparseVolumeTextureFactoryNode::GetCustomAttributesBChannelW,
		};
		for (int32 ChannelIndex = 0; ChannelIndex < AttributeChannelGetters.Num(); ++ChannelIndex)
		{
			// e.g. "temperature_6"
			FString GridNameAndComponentIndex;
			bool bGetResult = (FactoryNode->*AttributeChannelGetters[ChannelIndex])(GridNameAndComponentIndex);
			if (!bGetResult || GridNameAndComponentIndex.IsEmpty())
			{
				continue;
			}

			FString GridName;
			FString ComponentIndexStr;
			bool bSplit = GridNameAndComponentIndex.Split(
				GridNameAndComponentIndexSeparator,
				&GridName,
				&ComponentIndexStr,
				ESearchCase::CaseSensitive,
				ESearchDir::FromEnd
			);
			if (!bSplit || GridName.IsEmpty() || ComponentIndexStr.IsEmpty())
			{
				continue;
			}

			int32* FoundGridIndex = GridNameToIndex.Find(GridName);
			if (!FoundGridIndex)
			{
				continue;
			}

			int32 ComponentIndex = INDEX_NONE;
			bool bLexed = LexTryParseString(ComponentIndex, *ComponentIndexStr);
			if (!bLexed)
			{
				continue;
			}

			int32 TextureIndex = ChannelIndex / 4;
			int32 ChannelComponentIndex = ChannelIndex % 4;

			FTextureInfo& TextureInfo = Result.Attributes[TextureIndex];
			FComponentMapping& Mapping = TextureInfo.Mappings[ChannelComponentIndex];
			Mapping.SourceGridIndex = *FoundGridIndex;
			Mapping.SourceComponentIndex = ComponentIndex;
		}

		return Result;
	}

	// Computes the combined AABB bounds for all the volume grids in the provided nodes.
	// The OpenVDB utils need this when retrieving the final payload data.
	void ComputeExpandedVolumeBounds(
		TArray<const UInterchangeVolumeNode*>& InVolumeNodes,
		const UInterchangeBaseNodeContainer* InNodeContainer,
		FIntVector3& OutVolumeBoundsMin,
		FIntVector3& OutVolumeBoundsMax
	)
	{
		FIntVector3 VolumeBoundsMin = FIntVector3(INT32_MAX, INT32_MAX, INT32_MAX);
		FIntVector3 VolumeBoundsMax = FIntVector3(INT32_MIN, INT32_MIN, INT32_MIN);

		for (const UInterchangeVolumeNode* VolumeNode : InVolumeNodes)
		{
			for (const UInterchangeVolumeGridNode* GridNode : GetGridNodes(VolumeNode, InNodeContainer))
			{
				if (!GridNode)
				{
					continue;
				}

				FIntVector Min;
				if (GridNode->GetCustomGridActiveAABBMin(Min))
				{
					FIntVector3 GridMin{Min};
					VolumeBoundsMin.X = FMath::Min(VolumeBoundsMin.X, GridMin.X);
					VolumeBoundsMin.Y = FMath::Min(VolumeBoundsMin.Y, GridMin.Y);
					VolumeBoundsMin.Z = FMath::Min(VolumeBoundsMin.Z, GridMin.Z);
				}

				FIntVector Max;
				if (GridNode->GetCustomGridActiveAABBMax(Max))
				{
					FIntVector3 GridMax{Max};
					VolumeBoundsMax.X = FMath::Min(VolumeBoundsMax.X, GridMax.X);
					VolumeBoundsMax.Y = FMath::Min(VolumeBoundsMax.Y, GridMax.Y);
					VolumeBoundsMax.Z = FMath::Min(VolumeBoundsMax.Z, GridMax.Z);
				}
			}
		}

		OutVolumeBoundsMin = VolumeBoundsMin;
		OutVolumeBoundsMax = VolumeBoundsMax;
	}

	// Sanity check that all the provided volume nodes have the same grid arrangement, with the same number
	// of components and data types. If this passes, we can make a single animated SVT from those volume frames.
	bool CheckForGridConsistency(const TArray<const UInterchangeVolumeNode*>& VolumeNodes, const UInterchangeBaseNodeContainer* NodeContainer)
	{
		if (VolumeNodes.Num() < 2)
		{
			// A single volume is always "consistent"
			return true;
		}

		struct FGridInfo
		{
			EVolumeGridElementType GridType = EVolumeGridElementType::Unknown;
			int32 NumComponents = 0;
		};

		// Get info from the first volume
		TMap<FString, FGridInfo> GridNameToInfo;
		{
			const UInterchangeVolumeNode* FirstVolume = VolumeNodes[0];
			for (const UInterchangeVolumeGridNode* GridNode : GetGridNodes(FirstVolume, NodeContainer))
			{
				FString DisplayLabel = GridNode->GetDisplayLabel();

				int32 NumComponents = 0;
				GridNode->GetCustomNumComponents(NumComponents);

				EVolumeGridElementType GridType = EVolumeGridElementType::Unknown;
				GridNode->GetCustomElementType(GridType);

				if (GridNameToInfo.Contains(DisplayLabel))
				{
					// Grid names should be unique within a volume
					return false;
				}
				GridNameToInfo.Add(DisplayLabel, FGridInfo{GridType, NumComponents});
			}
		}

		// Compare it with the other volumes
		for (int32 Index = 0; Index < VolumeNodes.Num(); ++Index)
		{
			const UInterchangeVolumeNode* OtherVolume = VolumeNodes[Index];

			TArray<const UInterchangeVolumeGridNode*> GridNodes = GetGridNodes(OtherVolume, NodeContainer);
			if (GridNodes.Num() != GridNameToInfo.Num())
			{
				// Should have the same number of grids as the first volume
				return false;
			}

			for (const UInterchangeVolumeGridNode* GridNode : GridNodes)
			{
				FString DisplayLabel = GridNode->GetDisplayLabel();

				int32 NumComponents = 0;
				GridNode->GetCustomNumComponents(NumComponents);

				EVolumeGridElementType GridType = EVolumeGridElementType::Unknown;
				GridNode->GetCustomElementType(GridType);

				const FGridInfo* FoundInfo = GridNameToInfo.Find(DisplayLabel);
				if (!FoundInfo)
				{
					// Grid is not present on the first volume
					return false;
				}

				if (FoundInfo->NumComponents != NumComponents || FoundInfo->GridType != GridType)
				{
					// Grid is different from the corresponding grid of the first volume
					return false;
				}
			}
		}

		return true;
	}
}	 // namespace UE::InterchangeSparseVolumeTextureFactory::Private

UClass* UInterchangeSparseVolumeTextureFactory::GetFactoryClass() const
{
	return USparseVolumeTexture::StaticClass();
}

UInterchangeFactoryBase::FImportAssetResult UInterchangeSparseVolumeTextureFactory::BeginImportAsset_GameThread(
	const FImportAssetObjectParams& Arguments
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeSparseVolumeTextureFactory::BeginImportAsset_GameThread);

	using namespace UE::Interchange;
	using namespace UE::InterchangeSparseVolumeTextureFactory::Private;

	FImportAssetResult ImportAssetResult;
	USparseVolumeTexture* SparseVolumeTexture = nullptr;

	auto HandleFailure = [this, &Arguments, &ImportAssetResult](const FText& Info)
	{
		UInterchangeResultError_Generic* Message = AddMessage<UInterchangeResultError_Generic>();
		Message->SourceAssetName = Arguments.SourceData->GetFilename();
		Message->DestinationAssetName = Arguments.AssetName;
		Message->AssetType = GetFactoryClass();
		Message->Text = FText::Format(
			LOCTEXT(
				"SparseVolumeTextureFactory_Failure",
				"UInterchangeSparseVolumeTextureFactory: Could not create SparseVolumeTexture asset '{0}'. Reason: {1}"
			),
			FText::FromString(Arguments.AssetName),
			Info
		);
		bSkipImport = true;
		ImportAssetResult.bIsFactorySkipAsset = true;
	};

	UInterchangeSparseVolumeTextureFactoryNode* FactoryNode = Cast<UInterchangeSparseVolumeTextureFactoryNode>(Arguments.AssetNode);
	if (!FactoryNode)
	{
		HandleFailure(
			LOCTEXT("SparseVolumeTextureFactory_AssetNodeNull", "Asset node parameter is not an UInterchangeSparseVolumeTextureFactoryNode.")
		);
		return ImportAssetResult;
	}

	const UClass* ObjectClass = Arguments.AssetNode->GetObjectClass();
	if (!ObjectClass || !ObjectClass->IsChildOf(USparseVolumeTexture::StaticClass()))
	{
		HandleFailure(
			LOCTEXT("SparseVolumeTextureFactory_NodeClassMissmatch", "Asset node parameter class doesn't derive the USparseVolumeTexture class.")
		);
		return ImportAssetResult;
	}

	// Get the source translated nodes for this volume (could have multiple if this is an animated SVT and we have multiple frames)
	TArray<const UInterchangeVolumeNode*> VolumeNodes = GetVolumeNodes(FactoryNode, Arguments.NodeContainer);
	if (VolumeNodes.Num() == 0)
	{
		HandleFailure(LOCTEXT("SparseVolumeTextureFactory_NoVolumes", "Asset node parameter class doesn't target any UInterchangeVolumeNode."));
		return ImportAssetResult;
	}

	// If we're trying to import an animation, the available grids must be identical for each volume frame
	if (VolumeNodes.Num() > 1)
	{
		bool bConsistentGrids = CheckForGridConsistency(VolumeNodes, Arguments.NodeContainer);
		if (!bConsistentGrids)
		{
			HandleFailure(LOCTEXT(
				"SparseVolumeTextureFactory_InconsistentGrids",
				"UInterchangeVolumeNodes provided for animated SparseVolumeTexture import don't have consistent volume grids"
			));
			return ImportAssetResult;
		}
	}

	UObject* ExistingAsset = Arguments.ReimportObject;
	if (!ExistingAsset)
	{
		FSoftObjectPath ReferenceObject;
		if (FactoryNode->GetCustomReferenceObject(ReferenceObject))
		{
			ExistingAsset = ReferenceObject.TryLoad();
		}

		// If we're not reimporting this asset directly, and are instead importing/reimporting some other asset type and just
		// ran into this asset as a "dependency" (e.g. importing USD and found a volume already in the folder, or reimporting
		// a material and found the SVT already in the folder), then mark this as a "FactorySkipAsset" and just reuse it.
		// With bSkipImport == true the further stages won't modify the asset, just carry it along
		if (ExistingAsset && ExistingAsset->IsA(USparseVolumeTexture::StaticClass())
			&& Arguments.Translator->GetSupportedAssetTypes() != EInterchangeTranslatorAssetType::Textures)
		{
			bSkipImport = true;
			ImportAssetResult.bIsFactorySkipAsset = true;
			ImportAssetResult.ImportedObject = ExistingAsset;
		}
	}

	// Actually create a new asset
	if (!bSkipImport)
	{
		// Pick between static and animated SVT
		//
		// Note that SVT assets cannot be reused for reimport: They have an internal InitState flag that only lets
		// them ever receive their "source data" exactly once. The legacy factory reimports by calling NewObject with the
		// same class, name and outer, which resets the SVT. We'll do this here too, we just have to be careful to
		// pick the same class as the existing asset if we have one (during reimports): We will crash if we try
		// overwriting an animated SVT asset with a static one, for example.
		UClass* ClassToUse = ExistingAsset			  ? ExistingAsset->GetClass()
							 : VolumeNodes.Num() == 1 ? UStaticSparseVolumeTexture::StaticClass()
													  : UAnimatedSparseVolumeTexture::StaticClass();

		// If we have a mismatch we should return now before we stomp the existing asset for no reason.
		// Note that it's fine to try and stuff a single frame payload into an animated SVT: It will just be a one-frame-animation
		if (ClassToUse == UStaticSparseVolumeTexture::StaticClass() && VolumeNodes.Num() != 1)
		{
			HandleFailure(LOCTEXT("SparseVolumeTextureFactory_Mismatch", "Cannot import multiple volume frames into a StaticSparseVolumeTexture."));
			return ImportAssetResult;
		}

		SparseVolumeTexture = NewObject<USparseVolumeTexture>(Arguments.Parent, ClassToUse, *Arguments.AssetName, RF_Public | RF_Standalone);
		if (!SparseVolumeTexture)
		{
			HandleFailure(LOCTEXT("SparseVolumeTextureFactory_TextureCreateFail", "SparseVolumeTexture creation failed."));
			return ImportAssetResult;
		}

		ImportAssetResult.ImportedObject = SparseVolumeTexture;
	}

	return ImportAssetResult;
}

UInterchangeFactoryBase::FImportAssetResult UInterchangeSparseVolumeTextureFactory::ImportAsset_Async(const FImportAssetObjectParams& Arguments)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeSparseVolumeTextureFactory::ImportAsset_Async);

	using namespace UE::Interchange;
	using namespace UE::Interchange::Volume;
	using namespace UE::InterchangeSparseVolumeTextureFactory::Private;

	FImportAssetResult ImportAssetResult;
	ImportAssetResult.bIsFactorySkipAsset = bSkipImport;

	auto HandleFailure = [this, &Arguments](const FText& Info)
	{
		UInterchangeResultError_Generic* Message = AddMessage<UInterchangeResultError_Generic>();
		Message->SourceAssetName = Arguments.SourceData->GetFilename();
		Message->DestinationAssetName = Arguments.AssetName;
		Message->AssetType = GetFactoryClass();
		Message->Text = Info;
	};

	if (!Arguments.AssetNode)
	{
		HandleFailure(
			LOCTEXT("SparseVolumeTextureFactory_Async_AssetNodeNull", "UInterchangeSparseVolumeTextureFactory: Asset node parameter is null.")
		);
		return ImportAssetResult;
	}

	UInterchangeSparseVolumeTextureFactoryNode* FactoryNode = Cast<UInterchangeSparseVolumeTextureFactoryNode>(Arguments.AssetNode);
	if (!FactoryNode)
	{
		HandleFailure(LOCTEXT(
			"SparseVolumeTextureFactory_Async_NodeWrongClass",
			"UInterchangeSparseVolumeTextureFactory: Asset node parameter is not a child of UInterchangeSparseVolumeTextureFactoryNode."
		));
		return ImportAssetResult;
	}

	UObject* CreatedAsset = nullptr;
	FSoftObjectPath ReferenceObject;
	if (Arguments.AssetNode->GetCustomReferenceObject(ReferenceObject))
	{
		CreatedAsset = ReferenceObject.TryLoad();
	}

	// Do not override an asset we skip
	if (bSkipImport)
	{
		ImportAssetResult.ImportedObject = CreatedAsset;
		return ImportAssetResult;
	}

	USparseVolumeTexture* SparseVolumeTexture = Cast<USparseVolumeTexture>(CreatedAsset);
	if (!SparseVolumeTexture)
	{
		HandleFailure(LOCTEXT(
			"SparseVolumeTextureFactory_Async_CannotCreateAsync",
			"UInterchangeSparseVolumeTextureFactory: Could not create an USparseVolumeTexture asset."
		));
		return ImportAssetResult;
	}

	const IInterchangeVolumePayloadInterface* TranslatorInterface = Cast<IInterchangeVolumePayloadInterface>(Arguments.Translator);
	if (!TranslatorInterface)
	{
		HandleFailure(LOCTEXT(
			"SparseVolumeTextureFactory_Async_TranslatorPayloadInterface",
			"UInterchangeSparseVolumeTextureFactory: The translator does not implement the Interchange volume payload interface."
		));
		return ImportAssetResult;
	}

	// Get the source translated nodes for this volume (could have multiple if this is an animated SVT and we have multiple frames)
	TArray<const UInterchangeVolumeNode*> VolumeNodes = GetVolumeNodes(FactoryNode, Arguments.NodeContainer);
	if (VolumeNodes.Num() == 0)
	{
		HandleFailure(
			LOCTEXT("SparseVolumeTextureFactory_Async_NoTranslatedNode", "Asset node parameter class doesn't target any UInterchangeVolumeNode.")
		);
		return ImportAssetResult;
	}

	// Produce an FAssignmentInfo we'll reuse for all payload keys below
	TOptional<FAssignmentInfo> AssignmentInfo = GetAssignmentInfo(FactoryNode, VolumeNodes, Arguments.NodeContainer);
	if (!AssignmentInfo.IsSet())
	{
		HandleFailure(LOCTEXT(
			"SparseVolumeTextureFactory_Async_NoAssignmentInfo",
			"Failed to extract a valid grid assignment info from UInterchangeVolumeNode."
		));
		return ImportAssetResult;
	}

	// Get a single volume bounds we'll share across all payloads
	FIntVector3 VolumeBoundsMin;
	FIntVector3 VolumeBoundsMax;
	ComputeExpandedVolumeBounds(VolumeNodes, Arguments.NodeContainer, VolumeBoundsMin, VolumeBoundsMax);

	// Collect the payload keys from each volume node
	bool bAtLeastOneValidPayload = false;
	TArray<FVolumePayloadKey> PayloadKeys;
	PayloadKeys.Reserve(VolumeNodes.Num());
	for (const UInterchangeVolumeNode* VolumeNode : VolumeNodes)
	{
		// Emplace even if we fail so that we keep a one-to-one match with the VolumeNodes array
		FVolumePayloadKey& Key = PayloadKeys.Emplace_GetRef();

		FString FileName;
		bool bSuccess = VolumeNode->GetCustomFileName(FileName);
		if (!bSuccess || FileName.IsEmpty())
		{
			continue;
		}

		bAtLeastOneValidPayload = true;
		Key.FileName = FileName;
		Key.AssignmentInfo = AssignmentInfo.GetValue();
		Key.VolumeBoundsMin = VolumeBoundsMin;
	}
	if (!bAtLeastOneValidPayload)
	{
		HandleFailure(
			LOCTEXT("SparseVolumeTextureFactory_InvalidPayloadKey", "None of the translated UInterchangeVolumeGridNodes has a valid payload key.")
		);
		return ImportAssetResult;
	}

	// TODO: Handle this properly when implementing the USD translator's usage of the OpenVDB translator
	AlternateTexturePath.Reset();

	// Fetch the actual payloads in parallel (presumably they're all different files, but it should work even in the edge case
	// that the same file shows up more than once somehow)
	TArray<TOptional<FVolumePayloadData>> PayloadData;
	PayloadData.SetNum(VolumeNodes.Num());
	const int32 NumBatches = PayloadKeys.Num();
	ParallelFor(
		NumBatches,
		[&PayloadKeys, &PayloadData, TranslatorInterface](int32 Index)
		{
			PayloadData[Index] = TranslatorInterface->GetVolumePayloadData(PayloadKeys[Index]);
		}
	);

	bool bAtLeastOnePayloadIsValid = false;
	for (const TOptional<FVolumePayloadData>& PayloadDataEntry : PayloadData)
	{
		if (PayloadDataEntry.IsSet())
		{
			bAtLeastOnePayloadIsValid = true;
			break;
		}
	}
	if (!bAtLeastOnePayloadIsValid)
	{
		HandleFailure(LOCTEXT(
			"SparseVolumeTextureFactory_Async_CannotRetrievePayload",
			"UInterchangeSparseVolumeTextureFactory: The factory couldn't retrieve any valid payload from the translator."
		));
		return ImportAssetResult;
	}

	// Check if the payload is valid for the Texture
	bool bCanSetup = bAtLeastOnePayloadIsValid;
	if (UStaticSparseVolumeTexture* StaticVolumeTexture = Cast<UStaticSparseVolumeTexture>(SparseVolumeTexture))
	{
		bCanSetup = bCanSetup && PayloadKeys.Num() == 1;
	}
	else if (UAnimatedSparseVolumeTexture* AnimatedVolumeTexture = Cast<UAnimatedSparseVolumeTexture>(SparseVolumeTexture))
	{
		bCanSetup = bCanSetup && PayloadKeys.Num() >= 1;
	}
	if (!bCanSetup)
	{
		HandleFailure(LOCTEXT(
			"SparseVolumeTextureFactory_Async_CannotSetup",
			"UInterchangeSparseVolumeTextureFactory: The factory cannot setup the created asset with the provided payload data."
		));
		return ImportAssetResult;
	}

#if WITH_EDITOR
	// Create SourceFile hashes while we're still in an async thread (we'll move this into AssetImportData later)
	{
		SourceFiles.Empty(VolumeNodes.Num());

		for (const UInterchangeVolumeNode* VolumeNode : VolumeNodes)
		{
			FString FileName;
			VolumeNode->GetCustomFileName(FileName);

			FAssetImportInfo::FSourceFile& SourceFile = SourceFiles.Emplace_GetRef();
			SourceFile.RelativeFilename = FileName;
		}

		HashSourceFiles(SourceFiles);
	}
#endif	  // WITH_EDITOR

	ProcessedPayloads = MoveTemp(PayloadData);
	return ImportAssetResult;
}

UInterchangeFactoryBase::FImportAssetResult UInterchangeSparseVolumeTextureFactory::EndImportAsset_GameThread(
	const FImportAssetObjectParams& Arguments
)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeSparseVolumeTextureFactory::ImportAsset_Async);

	using namespace UE::InterchangeSparseVolumeTextureFactory::Private;

	FImportAssetResult ImportAssetResult;
	ImportAssetResult.bIsFactorySkipAsset = bSkipImport;

	if (!Arguments.AssetNode)
	{
		return ImportAssetResult;
	}

	UObject* ExistingAsset = nullptr;
	FSoftObjectPath ReferenceObject;
	if (Arguments.AssetNode->GetCustomReferenceObject(ReferenceObject))
	{
		ExistingAsset = ReferenceObject.TryLoad();
	}
	if (!ExistingAsset)
	{
		return ImportAssetResult;
	}

	if (USparseVolumeTexture* SparseVolumeTexture = Cast<USparseVolumeTexture>(ExistingAsset))
	{
		ImportAssetResult.ImportedObject = SparseVolumeTexture;

		if (!HasValidPayloads())
		{
			if (!Arguments.ReimportObject)
			{
				// Abandon asset
				ImportAssetResult.ImportedObject = nullptr;
				SparseVolumeTexture->RemoveFromRoot();
				SparseVolumeTexture->MarkAsGarbage();
				Arguments.AssetNode->SetCustomReferenceObject(nullptr);
			}

			Arguments.AssetNode->SetEnabled(false);
			bSkipImport = true;
			ImportAssetResult.bIsFactorySkipAsset = bSkipImport;
		}
	}

	return ImportAssetResult;
}

void UInterchangeSparseVolumeTextureFactory::SetupObject_GameThread(const FSetupObjectParams& Arguments)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeSparseVolumeTextureFactory::SetupObject_GameThread);

	using namespace UE::InterchangeSparseVolumeTextureFactory::Private;

	if (bSkipImport)
	{
		return;
	}

	UInterchangeSparseVolumeTextureFactoryNode* SparseVolumeTextureFactoryNode = Cast<UInterchangeSparseVolumeTextureFactoryNode>(
		Arguments.FactoryNode
	);

	USparseVolumeTexture* SparseVolumeTexture = Cast<USparseVolumeTexture>(Arguments.ImportedObject);

	if (SparseVolumeTexture && SparseVolumeTextureFactoryNode && HasValidPayloads())
	{
		SetupSparseVolumeTexture(SparseVolumeTexture, ProcessedPayloads, Arguments.bIsReimport);

#if WITH_EDITOR
		if (!Arguments.bIsReimport)
		{
			SparseVolumeTextureFactoryNode->ApplyAllCustomAttributeToObject(SparseVolumeTexture);
		}
		else
		{
			UInterchangeAssetImportData* InterchangeAssetImportData = nullptr;
			{
				UStreamableSparseVolumeTexture* Streamable = Cast<UStreamableSparseVolumeTexture>(SparseVolumeTexture);
				InterchangeAssetImportData = Cast<UInterchangeAssetImportData>(Streamable->AssetImportData);
			}

			UInterchangeFactoryBaseNode* PreviousNode = nullptr;
			if (InterchangeAssetImportData)
			{
				PreviousNode = InterchangeAssetImportData->GetStoredFactoryNode(InterchangeAssetImportData->NodeUniqueID);
			}

			UInterchangeFactoryBaseNode* CurrentNode = NewObject<UInterchangeSparseVolumeTextureFactoryNode>(GetTransientPackage());
			UInterchangeBaseNode::CopyStorage(SparseVolumeTextureFactoryNode, CurrentNode);
			CurrentNode->FillAllCustomAttributeFromObject(SparseVolumeTexture);

			UE::Interchange::FFactoryCommon::ApplyReimportStrategyToAsset(
				SparseVolumeTexture,
				PreviousNode,
				CurrentNode,
				SparseVolumeTextureFactoryNode
			);
		}
#endif	  // WITH_EDITOR
	}
	else if (!Arguments.bIsReimport)
	{
		// Import failed, so let's abandon the asset
		SparseVolumeTexture->RemoveFromRoot();
		SparseVolumeTexture->MarkAsGarbage();
	}

	Super::SetupObject_GameThread(Arguments);

#if WITH_EDITOR
	// Setup asset import data
	//
	// The Streamable derived class is the one that stores the AssetImportData, but all SVT classes that are actual assets
	// derive it, so it should be safe to assume we have a Streamable here
	UStreamableSparseVolumeTexture* Streamable = Cast<UStreamableSparseVolumeTexture>(SparseVolumeTexture);
	if (Streamable && Arguments.SourceData && HasValidPayloads())
	{
		// We must call the Update of the asset source file in the main thread because UAssetImportData::Update execute some delegate we do not
		// control
		UE::Interchange::FFactoryCommon::FSetImportAssetDataParameters SetImportAssetDataParameters(
			Streamable,
			Streamable->AssetImportData,
			Arguments.SourceData,
			Arguments.NodeUniqueID,
			Arguments.NodeContainer,
			Arguments.OriginalPipelines,
			Arguments.Translator
		);
		SetImportAssetDataParameters.SourceFiles = MoveTemp(SourceFiles);

		Streamable->AssetImportData = UE::Interchange::FFactoryCommon::SetImportAssetData(SetImportAssetDataParameters);

		if (AlternateTexturePath.IsSet())
		{
			// A file different from the source data has been used to create the texture.
			// Set this file's path as the first file name
			Streamable->AssetImportData->AddFileName(AlternateTexturePath.GetValue(), 0);
		}
	}
#endif	  // WITH_EDITOR
}

bool UInterchangeSparseVolumeTextureFactory::GetSourceFilenames(const UObject* Object, TArray<FString>& OutSourceFilenames) const
{
#if WITH_EDITOR
	if (const UStreamableSparseVolumeTexture* Streamable = Cast<UStreamableSparseVolumeTexture>(Object))
	{
		return UE::Interchange::FFactoryCommon::GetSourceFilenames(Streamable->AssetImportData.Get(), OutSourceFilenames);
	}
#endif

	return false;
}

bool UInterchangeSparseVolumeTextureFactory::SetSourceFilename(const UObject* Object, const FString& SourceFilename, int32 SourceIndex) const
{
#if WITH_EDITOR
	if (const UStreamableSparseVolumeTexture* Streamable = Cast<UStreamableSparseVolumeTexture>(Object))
	{
		return UE::Interchange::FFactoryCommon::SetSourceFilename(Streamable->AssetImportData.Get(), SourceFilename, SourceIndex);
	}
#endif

	return false;
}

void UInterchangeSparseVolumeTextureFactory::BackupSourceData(const UObject* Object) const
{
#if WITH_EDITOR
	if (const UStreamableSparseVolumeTexture* Streamable = Cast<UStreamableSparseVolumeTexture>(Object))
	{
		UE::Interchange::FFactoryCommon::BackupSourceData(Streamable->AssetImportData.Get());
	}
#endif
}

void UInterchangeSparseVolumeTextureFactory::ReinstateSourceData(const UObject* Object) const
{
#if WITH_EDITOR
	if (const UStreamableSparseVolumeTexture* Streamable = Cast<UStreamableSparseVolumeTexture>(Object))
	{
		UE::Interchange::FFactoryCommon::ReinstateSourceData(Streamable->AssetImportData.Get());
	}
#endif
}

void UInterchangeSparseVolumeTextureFactory::ClearBackupSourceData(const UObject* Object) const
{
#if WITH_EDITOR
	if (const UStreamableSparseVolumeTexture* Streamable = Cast<UStreamableSparseVolumeTexture>(Object))
	{
		UE::Interchange::FFactoryCommon::ClearBackupSourceData(Streamable->AssetImportData.Get());
	}
#endif
}

bool UInterchangeSparseVolumeTextureFactory::HasValidPayloads() const
{
	for (const TOptional<UE::Interchange::FVolumePayloadData>& Payload : ProcessedPayloads)
	{
		if (Payload.IsSet())
		{
			return true;
		}
	}

	return false;
}

#undef LOCTEXT_NAMESPACE
