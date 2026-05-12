// Copyright Epic Games, Inc. All Rights Reserved.

#include "DNAAsset.h"
#include "DNAUtils.h"

#include "ArchiveMemoryStream.h"
#include "DNAAssetCustomVersion.h"
#include "DNAReaderAdapter.h"
#include "DNAUtils.h"
#include "DNAIndexMapping.h"
#include "FMemoryResource.h"
#include "LegacyDNAReaderAdapter.h"
#include "RigLogicMemoryStream.h"
#include "SharedRigRuntimeContext.h"

#if WITH_EDITORONLY_DATA
    #include "EditorFramework/AssetImportData.h"
#endif
#include "Engine/AssetUserData.h"
#include "Serialization/BufferArchive.h"
#include "Serialization/MemoryReader.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "UObject/UObjectGlobals.h"
#include "HAL/LowLevelMemTracker.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"

#include "riglogic/RigLogic.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DNAAsset)

DEFINE_LOG_CATEGORY(LogDNAAsset);

namespace DNAAsset_Helpers
{
	static constexpr uint32 AVG_EMPTY_SIZE = 4 * 1024;
	static constexpr uint32 AVG_DNA_SIZE = 55 * 1024 * 1024;
	static constexpr uint32 AVG_MACHINE_LEARNED_BEHAVIOR_SIZE = 5 * 1024 * 1024;

	static TSharedPtr<IDNAReader> CopyDNALayer(const IDNAReader* Source, EDNADataLayer DNADataLayer, uint32 PredictedSize)
	{
		// To avoid lots of reallocations in `FRigLogicMemoryStream`, reserve an approximate size
		// that we know would cause at most one reallocation in the worst case (but none for the average DNA)
		TArray<uint8> MemoryBuffer;
		MemoryBuffer.Reserve(PredictedSize);

		FRigLogicMemoryStream MemoryStream(&MemoryBuffer);
		SaveDNAToStream(Source, DNADataLayer, &MemoryStream);

		MemoryStream.seek(0ul);

		FDNAConfig DNAConfig;
		DNAConfig.Layers = static_cast<int32>(DNADataLayer);
		return LoadDNAFromBuffer(&MemoryBuffer, DNAConfig);
	}

	static TSharedPtr<IDNAReader> CreateEmptyDNA(uint32 PredictedSize)
	{
		// To avoid lots of reallocations in `FRigLogicMemoryStream`, reserve an approximate size
		// that we know would cause at most one reallocation in the worst case (but none for the average DNA)
		TArray<uint8> MemoryBuffer;
		MemoryBuffer.Reserve(PredictedSize);

		FRigLogicMemoryStream MemoryStream(&MemoryBuffer);
		SaveDNAToStream(nullptr, EDNADataLayer::All, &MemoryStream);

		MemoryStream.seek(0ul);

		return LoadDNAFromBuffer(&MemoryBuffer);
	}
}


UDNAAsset::UDNAAsset() : RigRuntimeContext{nullptr}
{
}

UDNAAsset::~UDNAAsset() = default;

const TSharedRef<IDNAReader> UDNAAsset::GetDnaReaderFromAsset() 
{
	return DNAReader.ToSharedRef();
}

TSharedPtr<IDNAReader> UDNAAsset::GetBehaviorReader()
{
	UE::TReadScopeLock DNAScopeLock{DNAUpdateLock};
	return DNAReader;
}

#if WITH_EDITORONLY_DATA
TSharedPtr<IDNAReader> UDNAAsset::GetGeometryReader()
{
	UE::TReadScopeLock DNAScopeLock{DNAUpdateLock};
	return DNAReader;
}
#endif

TSharedPtr<IDNAReader> UDNAAsset::GetDNAReader()
{
	UE::TReadScopeLock DNAScopeLock{ DNAUpdateLock };
	return DNAReader;
}

void UDNAAsset::SetDNAReader(TSharedPtr<IDNAReader> SourceDNAReader)
{
	UE::TWriteScopeLock DNAScopeLock{DNAUpdateLock};
	size_t PredictedSize = DNAAsset_Helpers::AVG_EMPTY_SIZE;
	if(SourceDNAReader.IsValid())
	{
		PredictedSize = (SourceDNAReader->GetNeuralNetworkCount() != 0) ? DNAAsset_Helpers::AVG_DNA_SIZE + DNAAsset_Helpers::AVG_MACHINE_LEARNED_BEHAVIOR_SIZE : DNAAsset_Helpers::AVG_DNA_SIZE;
	}	

	EDNADataLayer DNALayers = (
		EDNADataLayer::Behavior |
		EDNADataLayer::MachineLearnedBehavior |
		EDNADataLayer::RBFBehavior
		);

#if WITH_EDITORONLY_DATA
		DNALayers |= EDNADataLayer::Geometry;
#endif

	DNAReader = DNAAsset_Helpers::CopyDNALayer(SourceDNAReader.Get(), DNALayers, PredictedSize);
	InvalidateRigRuntimeContext();
	InitializeRigRuntimeContext();
}

void UDNAAsset::SetBehaviorReader(TSharedPtr<IDNAReader> SourceDNAReader)
{
	SetDNAReader(SourceDNAReader);
}

void UDNAAsset::SetGeometryReader(TSharedPtr<IDNAReader> SourceDNAReader)
{
	SetDNAReader(SourceDNAReader);
}

void UDNAAsset::InitializeForRuntimeFrom(UDNAAsset* Other)
{
	UE::TWriteScopeLock DNAScopeLock{DNAUpdateLock};
	UE::TWriteScopeLock ContextScopeLock{RigRuntimeContextUpdateLock};
	UE::TWriteScopeLock MappingScopeLock{DNAIndexMappingUpdateLock};

	// Store a reference to the other asset's runtime context, using the accessor function to 
	// ensure that the necessary lock is taken.
	//
	// The runtime context is immutable, i.e. not modified after initialization, so it's safe to
	// share across UDNAAssets.
	RigRuntimeContext = Other->GetRigRuntimeContext();

	// DNAReader is used at runtime by GetDNAIndexMapping, so it needs to be populated here.
	//
	// The reference is taken from RigRuntimeContext to ensure it's consistent with the runtime
	// context, as the UDNAAsset's DNAReader can be changed to point to a new one before the
	// runtime context is updated.
	//
	// As with the runtime context itself, the DNAReader is immutable and safe to share.
	DNAReader = RigRuntimeContext->DNAReader;

	// Ensure bKeepDNAAfterInitialization reflects the current state of the DNAReader, i.e.
	// if bKeepDNAAfterInitialization is true, DNAReader will contain DNA and vice versa.
	bKeepDNAAfterInitialization = Other->bKeepDNAAfterInitialization;

	// This map is populated on demand, so doesn't need to be copied.
	DNAIndexMappingContainer.Empty(1);

	// Clear any fields not needed at runtime to avoid any old data causing confusion
#if WITH_EDITORONLY_DATA
	AssetImportData = nullptr;
#endif
}

void UDNAAsset::InvalidateRigRuntimeContext()
{
	UE::TWriteScopeLock ContextScopeLock{RigRuntimeContextUpdateLock};
	UE::TWriteScopeLock MappingScopeLock(DNAIndexMappingUpdateLock);
	RigRuntimeContext = nullptr;
	DNAIndexMappingContainer.Empty(1);
}

void UDNAAsset::InitializeRigRuntimeContext()
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));

	// Assumes DNAUpdateLock is locked by caller
	if (DNAReader.IsValid() && (DNAReader->GetJointCount() != 0))
	{
		TSharedPtr<FRigLogic> RigLogic = MakeShared<FRigLogic>(DNAReader.Get(), RigLogicConfiguration);
		TSharedPtr<FSharedRigRuntimeContext> NewContext = MakeShared<FSharedRigRuntimeContext>(DNAReader, RigLogic);
		{
			UE::TWriteScopeLock ContextScopeLock{RigRuntimeContextUpdateLock};
			RigRuntimeContext = NewContext;
		}
#if !WITH_EDITOR
		if (!bKeepDNAAfterInitialization)
		{
			DNAReader->Unload(EDNADataLayer::Behavior);
			DNAReader->Unload(EDNADataLayer::Geometry);
			DNAReader->Unload(EDNADataLayer::MachineLearnedBehavior);
			DNAReader->Unload(EDNADataLayer::RBFBehavior);
		}
#endif  // !WITH_EDITOR
	}
}

TSharedPtr<FSharedRigRuntimeContext> UDNAAsset::GetRigRuntimeContext()
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));

	UE::TReadScopeLock ContextScopeLock{RigRuntimeContextUpdateLock};
	return RigRuntimeContext;
}

TSharedPtr<FDNAIndexMapping> UDNAAsset::GetDNAIndexMapping(const USkeleton* Skeleton, const USkeletalMesh* SkeletalMesh)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));

	UE::TReadScopeLock DNAScopeLock{DNAUpdateLock};
	UE::TWriteScopeLock MappingScopeLock(DNAIndexMappingUpdateLock);

	// Find currently needed mapping and also clean stale objects along the way (requires only one iteration over the map)
	TSharedPtr<FDNAIndexMapping> DNAIndexMapping;
	for (auto Iterator = DNAIndexMappingContainer.CreateIterator(); Iterator; ++Iterator)
	{
		if ((Iterator->Key.SkeletalMesh.IsValid()) && (Iterator->Key.Skeleton.IsValid()))
		{
			if ((Iterator->Key.SkeletalMesh == SkeletalMesh) && (Iterator->Key.Skeleton == Skeleton))
			{
				DNAIndexMapping = Iterator->Value;
			}
		}
		else
		{
			Iterator.RemoveCurrent();
		}
	}

	// Check if currently needed mapping exists, and if not, create it now
	const FGuid SkeletonGuid = Skeleton->GetGuid();
	if (!DNAIndexMapping.IsValid() || (SkeletonGuid != DNAIndexMapping->SkeletonGuid))
	{
		DNAIndexMapping = MakeShared<FDNAIndexMapping>();
		DNAIndexMapping->Init(DNAReader.Get(), Skeleton, SkeletalMesh);
		DNAIndexMappingContainer.Add({SkeletalMesh, Skeleton}, DNAIndexMapping);
	}

	return DNAIndexMapping;
}

void UDNAAsset::ConvertDNAReaderToInitialSource()
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
	FDNAConfig DNAConfig;
	DNAConfig.CoordinateSystem = {EDirection::Left, EDirection::Up, EDirection::Front};
	DNAConfig.RotationSequence = ERotationSequence::XYZ;
	DNAConfig.RotationSign = {ERotationDirection::Positive, ERotationDirection::Positive, ERotationDirection::Positive};
	DNAConfig.FaceWindingOrder = EFaceWindingOrder::CCW;
	DNAConfig.CoordinateSystemTransformPolicy = ECoordinateSystemTransformPolicy::Transform;

	pma::ScopedPtr<dna::MemoryStream> MemoryStream = pma::makeScoped<dna::MemoryStream>();
	pma::ScopedPtr<dna::BinaryStreamWriter> DNAWriter = pma::makeScoped<dna::BinaryStreamWriter>(MemoryStream.get());
	DNAWriter->setFrom(DNAReader->Unwrap());
	DNAWriter->write();
	MemoryStream->seek(0);
	auto ConvertedDNAReader = ReadDNAFromStream(MemoryStream.get(), DNAConfig);

	FDNAConfig LegacyDNAConfig = FDNAConfig::Legacy();
	LegacyDNAConfig.CoordinateSystemTransformPolicy = ECoordinateSystemTransformPolicy::Transform;
	MemoryStream->seek(0);
	DNAReader = ReadDNAFromStream(MemoryStream.get(), LegacyDNAConfig);
	InvalidateRigRuntimeContext();
	InitializeRigRuntimeContext();

	DNAReader = ConvertedDNAReader;
}

bool UDNAAsset::Init(const FString& DNAFilename)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));

	if (!rl4::Status::isOk())
	{
		UE_LOGF(LogDNAAsset, Warning, "%ls", ANSI_TO_TCHAR(rl4::Status::get().message));
	}

#if WITH_EDITORONLY_DATA
	AssetImportData = NewObject<UAssetImportData>(this, TEXT("AssetImportData"));
	TArray<FAssetImportInfo::FSourceFile> SourceFiles = { FAssetImportInfo::FSourceFile(DNAFilename) };
	AssetImportData->SetSourceFiles(MoveTemp(SourceFiles));
#endif
	
	if (!FPaths::FileExists(DNAFilename))
	{
		UE_LOGF(LogDNAAsset, Error, "DNA file %ls doesn't exist!", *DNAFilename);
		return false;
	}
	
	// Temporary buffer for the DNA file
	TArray<uint8> TempFileBuffer;
	
	if (!FFileHelper::LoadFileToArray(TempFileBuffer, *DNAFilename)) //load entire DNA file into the array
	{
		UE_LOGF(LogDNAAsset, Error, "Couldn't read DNA file %ls!", *DNAFilename);
		return false;
	}
	
	UE::TWriteScopeLock DNAScopeLock{DNAUpdateLock};

	DNAReader = LoadDNAFromBuffer(&TempFileBuffer);
	if (!DNAReader.IsValid())
	{
		return false;
	}

	InvalidateRigRuntimeContext();
	InitializeRigRuntimeContext();

	return true;
}

void UDNAAsset::Serialize(FArchive& Ar)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));

	Super::Serialize(Ar);

	Ar.UsingCustomVersion(FDNAAssetCustomVersion::GUID);

	UE::TWriteScopeLock DNAScopeLock{DNAUpdateLock};

	if (Ar.CustomVer(FDNAAssetCustomVersion::GUID) >= FDNAAssetCustomVersion::BeforeCustomVersionWasAdded)
	{
		if (Ar.IsLoading())
		{
			if(Ar.CustomVer(FDNAAssetCustomVersion::GUID) == FDNAAssetCustomVersion::BeforeCustomVersionWasAdded)
			{
				// This code is referring to version where DNA Asset had different readers for Behavior and Geometry data of the DNA file
				FArchiveMemoryStream BehaviorStream{&Ar};
				const EDNADataLayer BehaviorLayers = (
					EDNADataLayer::Behavior |
					EDNADataLayer::MachineLearnedBehavior |
					EDNADataLayer::RBFBehavior
					);
				FDNAConfig DNAConfig = FDNAConfig::Legacy();
				DNAConfig.Layers = static_cast<int32>(BehaviorLayers);
				TSharedPtr<IDNAReader> BehaviorReader = LoadDNAFromStream(&BehaviorStream, DNAConfig);
				// Geometry data is always present (even if only as an empty placeholder), just so the uasset
				// format remains consistent between editor and non-editor builds
				FArchiveMemoryStream GeometryStream{&Ar};
				DNAConfig.Layers = static_cast<int32>(EDNADataLayer::Geometry);
				TSharedPtr<IDNAReader> GeometryReader = LoadDNAFromStream(&GeometryStream, DNAConfig);

				pma::ScopedPtr<dna::MemoryStream> MemoryStream = pma::makeScoped<dna::MemoryStream>();
				pma::ScopedPtr<dna::BinaryStreamWriter> DnaWriter = pma::makeScoped<dna::BinaryStreamWriter>(MemoryStream.get());
#if WITH_EDITORONLY_DATA
				DnaWriter->setFrom(GeometryReader->Unwrap(), dna::DataLayer::Geometry);
#endif
				DnaWriter->setFrom(BehaviorReader->Unwrap(), CalculateDNADataLayerBitmask(BehaviorLayers));
				DnaWriter->write();
				MemoryStream->seek(0);
				// Now with combined DNA streams we can read the provided memory stream into unified DNAReader
				DNAConfig.Layers = static_cast<int32>(EDNADataLayer::All);
				DNAConfig.CoordinateSystemTransformPolicy = ECoordinateSystemTransformPolicy::Transform;
				// Use old coordinate system parameters to match old behavior of already serialized assets
				DNAReader = LoadDNAFromStream(MemoryStream.get(), DNAConfig);
			}
			else
			{
				FArchiveMemoryStream DNAStream{&Ar};
				EDNADataLayer DNALayers = (
					EDNADataLayer::Behavior |
					EDNADataLayer::MachineLearnedBehavior |
					EDNADataLayer::RBFBehavior
					);
				
				if(!Ar.IsCooking())
				{
					DNALayers |= EDNADataLayer::Geometry;
				}

				FDNAConfig DNAConfig = FDNAConfig::Legacy();
				DNAConfig.Layers = static_cast<int32>(DNALayers);
				DNAConfig.CoordinateSystemTransformPolicy = ECoordinateSystemTransformPolicy::Transform;
				DNAReader = LoadDNAFromStream(&DNAStream, DNAConfig);
			}
			InvalidateRigRuntimeContext();
			InitializeRigRuntimeContext();
		}
		else if (Ar.IsSaving())
		{
			TSharedPtr<IDNAReader> EmptyDNA = DNAAsset_Helpers::CreateEmptyDNA(DNAAsset_Helpers::AVG_EMPTY_SIZE);
			IDNAReader* ReaderPtr = (DNAReader.IsValid() ? static_cast<IDNAReader*>(DNAReader.Get()) : EmptyDNA.Get());
			FArchiveMemoryStream DNAStream{&Ar};

			EDNADataLayer DNALayers = (
				EDNADataLayer::Behavior |
				EDNADataLayer::MachineLearnedBehavior |
				EDNADataLayer::RBFBehavior
				);
#if WITH_EDITORONLY_DATA
			// Geometry data is discarded unless in Editor
			DNALayers |= EDNADataLayer::Geometry;
#endif // #if WITH_EDITORONLY_DATA
			SaveDNAToStream(ReaderPtr, DNALayers, &DNAStream);
		}
	}
}

#if WITH_EDITOR
void UDNAAsset::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.MemberProperty == nullptr)
	{
		return;
	}

	const FName& MemberPropertyName = PropertyChangedEvent.MemberProperty->GetFName();
	if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(UDNAAsset, RigLogicConfiguration))
	{
		UE::TWriteScopeLock DNAScopeLock{DNAUpdateLock};
		InvalidateRigRuntimeContext();
		InitializeRigRuntimeContext();
	}
}
#endif
