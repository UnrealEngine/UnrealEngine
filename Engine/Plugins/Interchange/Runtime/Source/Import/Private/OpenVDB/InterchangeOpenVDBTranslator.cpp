// Copyright Epic Games, Inc. All Rights Reserved.

#include "OpenVDB/InterchangeOpenVDBTranslator.h"

#include "InterchangeImportLog.h"
#include "InterchangeManager.h"
#include "InterchangeSceneNode.h"
#include "InterchangeVolumeNode.h"

#include "Async/ParallelFor.h"
#include "HAL/IConsoleManager.h"

#if WITH_EDITOR
#include "OpenVDBImportOptions.h"
#include "SparseVolumeTextureOpenVDBUtility.h"
#endif	  // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeOpenVDBTranslator)

#define LOCTEXT_NAMESPACE "InterchangeOpenVDBTranslator"

static bool GInterchangeEnableOpenVDBImport = false;
static FAutoConsoleVariableRef CVarInterchangeEnableOpenVDBImport(
	TEXT("Interchange.FeatureFlags.Import.OpenVDB"),
	GInterchangeEnableOpenVDBImport,
	TEXT("Whether OpenVDB support is enabled via Interchange")
);

namespace UE::InterchangeOpenVDBTranslator::Private
{
#if WITH_EDITOR
	struct FOpenVDBFileInfo
	{
		TArray64<uint8> FileBytes;
		TArray<FOpenVDBGridInfo> GridInfo;
	};

	EVolumeGridElementType GridTypeToInterchangeGridType(EOpenVDBGridType Type)
	{
		switch (Type)
		{
			case EOpenVDBGridType::Half:
			case EOpenVDBGridType::Half2:
			case EOpenVDBGridType::Half3:
			case EOpenVDBGridType::Half4:
			{
				return EVolumeGridElementType::Half;
			}
			case EOpenVDBGridType::Float:
			case EOpenVDBGridType::Float2:
			case EOpenVDBGridType::Float3:
			case EOpenVDBGridType::Float4:
			{
				return EVolumeGridElementType::Float;
			}
			case EOpenVDBGridType::Double:
			case EOpenVDBGridType::Double2:
			case EOpenVDBGridType::Double3:
			case EOpenVDBGridType::Double4:
			{
				return EVolumeGridElementType::Double;
			}
			default:
			{
				return EVolumeGridElementType::Unknown;
			}
		}
	}

	class UInterchangeOpenVDBTranslatorImpl
	{
	public:
		TMap<FString, FOpenVDBFileInfo> FileNameToInfo;
	};
#else
	class UInterchangeOpenVDBTranslatorImpl
	{
	};
#endif	  // WITH_EDITOR
}	 // namespace UE::InterchangeOpenVDBTranslator::Private

UInterchangeOpenVDBTranslatorSettings::UInterchangeOpenVDBTranslatorSettings()
	: bTranslateAdjacentNumberedFiles(true)
{
}

UInterchangeOpenVDBTranslator::UInterchangeOpenVDBTranslator()
	: Impl(MakeUnique<UE::InterchangeOpenVDBTranslator::Private::UInterchangeOpenVDBTranslatorImpl>())
{
}

EInterchangeTranslatorType UInterchangeOpenVDBTranslator::GetTranslatorType() const
{
	return EInterchangeTranslatorType::Assets;
}

EInterchangeTranslatorAssetType UInterchangeOpenVDBTranslator::GetSupportedAssetTypes() const
{
	return EInterchangeTranslatorAssetType::Textures;
}

TArray<FString> UInterchangeOpenVDBTranslator::GetSupportedFormats() const
{
	TArray<FString> Extensions;
#if WITH_EDITOR
	if (GInterchangeEnableOpenVDBImport)
	{
		Extensions.Add(TEXT("vdb;OpenVDB files"));
	}
#endif	  // WITH_EDITOR
	return Extensions;
}

bool UInterchangeOpenVDBTranslator::Translate(UInterchangeBaseNodeContainer& NodeContainer) const
{
#if WITH_EDITOR && OPENVDB_AVAILABLE
	using namespace UE::InterchangeOpenVDBTranslator::Private;

	// References:
	// - SparseVolumeTextureFactory.cpp, LoadOpenVDBPreviewData()

	UInterchangeOpenVDBTranslatorImpl* ImplPtr = Impl.Get();
	if (!ImplPtr)
	{
		return false;
	}

	UInterchangeOpenVDBTranslatorSettings* Settings = Cast<UInterchangeOpenVDBTranslatorSettings>(GetSettings());
	if (!Settings)
	{
		return false;
	}

	// Get all relevant VDB filenames to import
	TArray<FString> Filenames;
	{
		const FString MainFilename = GetSourceData()->GetFilename();

		if (Settings->bTranslateAdjacentNumberedFiles)
		{
			Filenames = FindOpenVDBSequenceFileNames(MainFilename);
		}
		else
		{
			Filenames = {MainFilename};
		}
	}

	// Create all the entries we'll need in one thread
	ImplPtr->FileNameToInfo.Reset();
	for (const FString& Filename : Filenames)
	{
		ImplPtr->FileNameToInfo.Add(Filename);
	}

	// Collect all the frame info in parallel
	const int32 NumBatches = Filenames.Num();
	ParallelFor(
		NumBatches,
		[ImplPtr, &Filenames](int32 FilenameIndex)
		{
			const FString& Filename = Filenames[FilenameIndex];
			FOpenVDBFileInfo& FileInfo = ImplPtr->FileNameToInfo[Filename];

			if (!FPaths::FileExists(Filename))
			{
				UE_LOG(LogInterchangeImport, Error, TEXT("OpenVDB file could not be found: %s"), *Filename);
				return;
			}

			if (!FFileHelper::LoadFileToArray(FileInfo.FileBytes, *Filename))
			{
				UE_LOG(LogInterchangeImport, Error, TEXT("OpenVDB file could not be loaded: %s"), *Filename);
				return;
			}

			const bool bCreateStrings = true;
			if (!GetOpenVDBGridInfo(FileInfo.FileBytes, bCreateStrings, &FileInfo.GridInfo))
			{
				UE_LOG(LogInterchangeImport, Error, TEXT("Failed to read OpenVDB file: %s"), *Filename);
				return;
			}
		}
	);

	for (const TPair<FString, FOpenVDBFileInfo>& Pair : ImplPtr->FileNameToInfo)
	{
		const FString& Filename = Pair.Key;
		const FOpenVDBFileInfo& FileInfo = Pair.Value;

		const FString VolumeNodeUid = FPaths::GetBaseFilename(Filename);

		// Generate node for this file
		UInterchangeVolumeNode* VolumeNode = nullptr;
		{
			const UInterchangeVolumeNode* Node = Cast<UInterchangeVolumeNode>(NodeContainer.GetNode(VolumeNodeUid));
			if (Node)
			{
				continue;
			}

			VolumeNode = NewObject<UInterchangeVolumeNode>(&NodeContainer);
			VolumeNode->InitializeNode(VolumeNodeUid, VolumeNodeUid, EInterchangeNodeContainerType::TranslatedAsset);
			VolumeNode->SetAssetName(VolumeNodeUid);
			VolumeNode->SetCustomFileName(Filename);
			NodeContainer.AddNode(VolumeNode);
		}

		// Generate nodes for each volume grid
		for (const FOpenVDBGridInfo& GridInfo : FileInfo.GridInfo)
		{
			const FString& GridName = GridInfo.Name;
			const FString GridNodeUid = VolumeNodeUid + TEXT("_") + GridName;

			const UInterchangeVolumeGridNode* Node = Cast<UInterchangeVolumeGridNode>(NodeContainer.GetNode(VolumeNodeUid));
			if (Node)
			{
				continue;
			}

			UInterchangeVolumeGridNode* GridNode = NewObject<UInterchangeVolumeGridNode>(&NodeContainer);
			GridNode->InitializeNode(GridNodeUid, GridName, EInterchangeNodeContainerType::TranslatedAsset);
			GridNode->SetCustomElementType(GridTypeToInterchangeGridType(GridInfo.Type));
			GridNode->SetCustomNumComponents(GridInfo.NumComponents);
			GridNode->SetCustomGridTransform(GridInfo.Transform);
			GridNode->SetCustomGridActiveAABBMin(GridInfo.VolumeActiveAABBMin);
			GridNode->SetCustomGridActiveAABBMax(GridInfo.VolumeActiveAABBMax);
			GridNode->SetCustomGridActiveDimensions(GridInfo.VolumeActiveDim);

			VolumeNode->AddGridDependencyUid(GridNodeUid);

			NodeContainer.AddNode(GridNode);
			NodeContainer.SetNodeParentUid(GridNodeUid, VolumeNodeUid);
		}
	}

	return true;
#else
	return false;
#endif	  // WITH_EDITOR && OPENVDB_AVAILABLE
}

void UInterchangeOpenVDBTranslator::ReleaseSource()
{
#if WITH_EDITOR
	UE::InterchangeOpenVDBTranslator::Private::UInterchangeOpenVDBTranslatorImpl* ImplPtr = Impl.Get();
	if (!ImplPtr)
	{
		return;
	}

	ImplPtr->FileNameToInfo.Reset();

	if (TranslatorSettings)
	{
		TranslatorSettings->ClearFlags(RF_Standalone);
		TranslatorSettings = nullptr;
	}
#endif	  // WITH_EDITOR
}

UInterchangeTranslatorSettings* UInterchangeOpenVDBTranslator::GetSettings() const
{
#if WITH_EDITOR
	using namespace UE::InterchangeOpenVDBTranslator::Private;

	UInterchangeOpenVDBTranslatorImpl* ImplPtr = Impl.Get();
	if (!ImplPtr)
	{
		return nullptr;
	}

	if (!TranslatorSettings)
	{
		TranslatorSettings = DuplicateObject<UInterchangeOpenVDBTranslatorSettings>(
			UInterchangeOpenVDBTranslatorSettings::StaticClass()->GetDefaultObject<UInterchangeOpenVDBTranslatorSettings>(),
			GetTransientPackage()
		);
		TranslatorSettings->LoadSettings();
		TranslatorSettings->ClearFlags(RF_ArchetypeObject);
		TranslatorSettings->SetFlags(RF_Standalone);
		TranslatorSettings->ClearInternalFlags(EInternalObjectFlags::Async);
	}
	return TranslatorSettings;
#else
	return nullptr;
#endif	  // WITH_EDITOR
}

void UInterchangeOpenVDBTranslator::SetSettings(const UInterchangeTranslatorSettings* InterchangeTranslatorSettings)
{
#if WITH_EDITOR
	using namespace UE::InterchangeOpenVDBTranslator::Private;

	UInterchangeOpenVDBTranslatorImpl* ImplPtr = Impl.Get();
	if (!ImplPtr)
	{
		return;
	}

	if (TranslatorSettings)
	{
		TranslatorSettings->ClearFlags(RF_Standalone);
		TranslatorSettings->ClearInternalFlags(EInternalObjectFlags::Async);
		TranslatorSettings = nullptr;
	}
	if (const UInterchangeOpenVDBTranslatorSettings* OpenVDBTranslatorSettings = Cast<UInterchangeOpenVDBTranslatorSettings>(
			InterchangeTranslatorSettings
		))
	{
		TranslatorSettings = DuplicateObject<UInterchangeOpenVDBTranslatorSettings>(OpenVDBTranslatorSettings, GetTransientPackage());
		TranslatorSettings->ClearInternalFlags(EInternalObjectFlags::Async);
		TranslatorSettings->SetFlags(RF_Standalone);
	}
#endif	  // WITH_EDITOR
}

TOptional<UE::Interchange::FVolumePayloadData> UInterchangeOpenVDBTranslator::GetVolumePayloadData(
	const UE::Interchange::FVolumePayloadKey& PayloadKey
) const
{
#if WITH_EDITOR && OPENVDB_AVAILABLE
	using namespace UE::InterchangeOpenVDBTranslator::Private;

	UInterchangeOpenVDBTranslatorImpl* ImplPtr = Impl.Get();
	if (!ImplPtr)
	{
		return {};
	}

	FOpenVDBFileInfo* FoundInfo = ImplPtr->FileNameToInfo.Find(PayloadKey.FileName);
	if (!FoundInfo)
	{
		return {};
	}

	// Convert our custom struct to the one used by ConvertOpenVDBToSparseVolumeTexture
	FOpenVDBImportOptions ImportOptions;
	{
		ImportOptions.bIsSequence = PayloadKey.AssignmentInfo.bIsSequence;

		for (int32 TextureIndex = 0; TextureIndex < ImportOptions.Attributes.Num(); ++TextureIndex)
		{
			const UE::Interchange::Volume::FTextureInfo& InTextureInfo = PayloadKey.AssignmentInfo.Attributes[TextureIndex];
			FOpenVDBSparseVolumeAttributesDesc& OutTextureInfo = ImportOptions.Attributes[TextureIndex];

			static_assert((int)ESparseVolumeAttributesFormat::Unorm8 == (int)EInterchangeSparseVolumeTextureFormat::Unorm8);
			static_assert((int)ESparseVolumeAttributesFormat::Float16 == (int)EInterchangeSparseVolumeTextureFormat::Float16);
			static_assert((int)ESparseVolumeAttributesFormat::Float32 == (int)EInterchangeSparseVolumeTextureFormat::Float32);
			OutTextureInfo.Format = static_cast<ESparseVolumeAttributesFormat>(InTextureInfo.Format);

			for (int32 ChannelIndex = 0; ChannelIndex < OutTextureInfo.Mappings.Num(); ++ChannelIndex)
			{
				OutTextureInfo.Mappings[ChannelIndex].SourceComponentIndex = InTextureInfo.Mappings[ChannelIndex].SourceComponentIndex;
				OutTextureInfo.Mappings[ChannelIndex].SourceGridIndex = InTextureInfo.Mappings[ChannelIndex].SourceGridIndex;
			}
		}
	}

	UE::Interchange::FVolumePayloadData Result;
	bool bSucess = ConvertOpenVDBToSparseVolumeTexture(
		FoundInfo->FileBytes,
		ImportOptions,
		PayloadKey.VolumeBoundsMin,
		Result.TextureData,
		Result.Transform
	);
	if (bSucess)
	{
		return Result;
	}
#endif	  // WITH_EDITOR && OPENVDB_AVAILABLE

	return {};
}

#undef LOCTEXT_NAMESPACE
