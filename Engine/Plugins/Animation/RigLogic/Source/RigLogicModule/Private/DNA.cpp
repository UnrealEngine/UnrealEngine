// Copyright Epic Games, Inc. All Rights Reserved.

#include "DNA.h"
#include "DNAUtils.h"

#include "ArchiveMemoryStream.h"
#include "DNAAssetCustomVersion.h"
#include "DNAReaderAdapter.h"
#include "DNAIndexMapping.h"
#include "FMemoryResource.h"
#include "RigLogicDNAReader.h"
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

#include UE_INLINE_GENERATED_CPP_BY_NAME(DNA)

DEFINE_LOG_CATEGORY(LogDNA);
namespace DNA_Helpers
{
	static constexpr uint32 AVG_EMPTY_SIZE = 4 * 1024;
	static constexpr uint32 AVG_DNA_SIZE = 55 * 1024 * 1024;
	static constexpr uint32 AVG_MACHINE_LEARNED_BEHAVIOR_SIZE = 5 * 1024 * 1024;

	static TSharedPtr<IDNAReader> ReadDNAFromStream(rl4::BoundedIOStream* Stream, EDNADataLayer Layer, uint16 MaxLOD)
	{
		auto DNAStreamReader = rl4::makeScoped<dna::BinaryStreamReader>(Stream, CalculateDNADataLayerBitmask(Layer), dna::UnknownLayerPolicy::Preserve, MaxLOD, FMemoryResource::Instance());
		DNAStreamReader->read();
		if (!rl4::Status::isOk())
		{
			UE_LOG(LogDNA, Error, TEXT("%s"), ANSI_TO_TCHAR(rl4::Status::get().message));
			return nullptr;
		}
		return MakeShared<FDNAReader<dna::BinaryStreamReader>>(DNAStreamReader.release());
	}

	static void WriteDNAToStream(const IDNAReader* Source, EDNADataLayer Layer, rl4::BoundedIOStream* Destination)
	{
		auto DNAWriter = rl4::makeScoped<dna::BinaryStreamWriter>(Destination, FMemoryResource::Instance());
		if (Source != nullptr)
		{
			DNAWriter->setFrom(Source->Unwrap(), CalculateDNADataLayerBitmask(Layer), dna::UnknownLayerPolicy::Preserve, FMemoryResource::Instance());
		}
		DNAWriter->write();
	}

	static TSharedPtr<IDNAReader> CopyMinimumRuntimeDNA(const IDNAReader* Source)
	{
		auto DNAReader = Source->Unwrap();
		auto Stream = rl4::makeScoped<rl4::MemoryStream>(FMemoryResource::Instance());
		auto DNAWriter = rl4::makeScoped<dna::BinaryStreamWriter>(Stream.get(), FMemoryResource::Instance());
	 
		DNAWriter->setFrom(DNAReader, dna::DataLayer::Definition);
	 
		for (uint16 MeshIndex = DNAReader->getMeshCount(); MeshIndex != static_cast<uint16>(-1); --MeshIndex)
		{
			for (uint16 RegionIndex = DNAReader->getMeshRegionCount(MeshIndex); RegionIndex != static_cast<uint16>(-1); --RegionIndex)
			{
				DNAWriter->setMeshRegionName(MeshIndex, RegionIndex, DNAReader->getMeshRegionName(MeshIndex, RegionIndex));
				const auto NetIndices = DNAReader->getNeuralNetworkIndicesForMeshRegion(MeshIndex, RegionIndex);
				DNAWriter->setNeuralNetworkIndicesForMeshRegion(MeshIndex, RegionIndex, NetIndices.data(), static_cast<uint16>(NetIndices.size()));
			}
		}
	 
		DNAWriter->write();
		Stream->seek(0);
		return ReadDNAFromStream(Stream.get(), EDNADataLayer::All, 0);
	}

	static TSharedPtr<IDNAReader> CopyDNALayer(const IDNAReader* Source, EDNADataLayer DNADataLayer, uint32 PredictedSize)
	{
		// To avoid lots of reallocations in `FRigLogicMemoryStream`, reserve an approximate size
		// that we know would cause at most one reallocation in the worst case (but none for the average DNA)
		TArray<uint8> MemoryBuffer;
		MemoryBuffer.Reserve(PredictedSize);

		FRigLogicMemoryStream MemoryStream(&MemoryBuffer);
		WriteDNAToStream(Source, DNADataLayer, &MemoryStream);

		MemoryStream.seek(0ul);

		return ReadDNAFromBuffer(&MemoryBuffer, DNADataLayer);
	}

	static TSharedPtr<IDNAReader> CreateEmptyDNA(uint32 PredictedSize)
	{
		// To avoid lots of reallocations in `FRigLogicMemoryStream`, reserve an approximate size
		// that we know would cause at most one reallocation in the worst case (but none for the average DNA)
		TArray<uint8> MemoryBuffer;
		MemoryBuffer.Reserve(PredictedSize);

		FRigLogicMemoryStream MemoryStream(&MemoryBuffer);
		WriteDNAToStream(nullptr, EDNADataLayer::All, &MemoryStream);

		MemoryStream.seek(0ul);

		return ReadDNAFromBuffer(&MemoryBuffer, EDNADataLayer::All);
	}
}


UDNA::UDNA() : RigRuntimeContext{ nullptr }
{
}

UDNA::~UDNA() = default;

TSharedPtr<IDNAReader> UDNA::GetDNAReader()
{
	UE::TReadScopeLock DNAScopeLock{ DNAUpdateLock };
	return DNAReader;
}

void UDNA::SetDNAReader(TSharedPtr<IDNAReader> SourceDNAReader)
{
	UE::TWriteScopeLock DNAScopeLock{ DNAUpdateLock };
	size_t PredictedSize = DNA_Helpers::AVG_EMPTY_SIZE;
	if (SourceDNAReader.IsValid())
	{
		PredictedSize = (SourceDNAReader->GetNeuralNetworkCount() != 0) ? DNA_Helpers::AVG_DNA_SIZE + DNA_Helpers::AVG_MACHINE_LEARNED_BEHAVIOR_SIZE : DNA_Helpers::AVG_DNA_SIZE;
	}

	EDNADataLayer DNALayers = (
		EDNADataLayer::Behavior |
		EDNADataLayer::MachineLearnedBehavior |
		EDNADataLayer::RBFBehavior
		);

#if WITH_EDITORONLY_DATA
	DNALayers |= EDNADataLayer::Geometry;
#endif

	DNAReader = DNA_Helpers::CopyDNALayer(SourceDNAReader.Get(), DNALayers, PredictedSize);
	InvalidateRigRuntimeContext();
	InitializeRigRuntimeContext();
}

void UDNA::InitializeForRuntimeFrom(UDNA* Other)
{
	UE::TWriteScopeLock DNAScopeLock{ DNAUpdateLock };
	UE::TWriteScopeLock ContextScopeLock{ RigRuntimeContextUpdateLock };
	UE::TWriteScopeLock MappingScopeLock{ DNAIndexMappingUpdateLock };

	// Store a reference to the other asset's runtime context, using the accessor function to 
	// ensure that the necessary lock is taken.
	//
	// The runtime context is immutable, i.e. not modified after initialization, so it's safe to
	// share across UDNAs.
	RigRuntimeContext = Other->GetRigRuntimeContext();

	// DNAReader is used at runtime by GetDNAIndexMapping, so it needs to be populated here.
	//
	// The reference is taken from RigRuntimeContext to ensure it's consistent with the runtime
	// context, as the UDNA's DNAReader can be changed to point to a new one before the
	// runtime context is updated.
	//
	// As with the runtime context itself, the DNAReader is immutable and safe to share.
	DNAReader = RigRuntimeContext->DNAReader;

	// Ensure bKeepDNAAfterInitialization reflects the current state of the DNAReader, i.e.
	// if bKeepDNAAfterInitialization is true, DNAReader will contain DNA and vice versa.
	bKeepDNAAfterInitialization = Other->bKeepDNAAfterInitialization;

	bUseOptimizedCooking = Other->bUseOptimizedCooking;

	// This map is populated on demand, so doesn't need to be copied.
	DNAIndexMappingContainer.Empty(1);

	// Clear any fields not needed at runtime to avoid any old data causing confusion
#if WITH_EDITORONLY_DATA
	AssetImportData = nullptr;
#endif
}


void UDNA::InvalidateRigRuntimeContext()
{
	UE::TWriteScopeLock ContextScopeLock{ RigRuntimeContextUpdateLock };
	UE::TWriteScopeLock MappingScopeLock(DNAIndexMappingUpdateLock);
	RigRuntimeContext = nullptr;
	DNAIndexMappingContainer.Empty(1);
}

void UDNA::InitializeRigRuntimeContext()
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));

	// Assumes DNAUpdateLock is locked by caller
	if (DNAReader.IsValid() && (DNAReader->GetJointCount() != 0))
	{
		// Convert behavior data from DNA to UE space on the fly as RigLogic accesses it
		RigLogicDNAReader BehaviorReaderInUESpace{DNAReader->Unwrap()};
		FDNAReader<RigLogicDNAReader> BehaviorReaderInUESpaceWrapper{&BehaviorReaderInUESpace};
		TSharedPtr<FRigLogic> RigLogic = MakeShared<FRigLogic>(&BehaviorReaderInUESpaceWrapper, RigLogicConfiguration);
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

TSharedPtr<FSharedRigRuntimeContext> UDNA::GetRigRuntimeContext()
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));

	UE::TReadScopeLock ContextScopeLock{ RigRuntimeContextUpdateLock };
	return RigRuntimeContext;
}

TSharedPtr<FDNAIndexMapping> UDNA::GetDNAIndexMapping(const USkeleton* Skeleton, const USkeletalMesh* SkeletalMesh)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));

	UE::TReadScopeLock DNAScopeLock{ DNAUpdateLock };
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
		DNAIndexMappingContainer.Add({ SkeletalMesh, Skeleton }, DNAIndexMapping);
	}

	return DNAIndexMapping;
}

bool UDNA::Init(const FString& DNAFilename)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));

	if (!rl4::Status::isOk())
	{
		UE_LOG(LogDNA, Warning, TEXT("%s"), ANSI_TO_TCHAR(rl4::Status::get().message));
	}

#if WITH_EDITORONLY_DATA
	AssetImportData = NewObject<UAssetImportData>(this, TEXT("AssetImportData"));
	TArray<FAssetImportInfo::FSourceFile> SourceFiles = { FAssetImportInfo::FSourceFile(DNAFilename) };
	AssetImportData->SetSourceFiles(MoveTemp(SourceFiles));
#endif

	if (!FPaths::FileExists(DNAFilename))
	{
		UE_LOG(LogDNA, Error, TEXT("DNA file %s doesn't exist!"), *DNAFilename);
		return false;
	}

	// Temporary buffer for the DNA file
	TArray<uint8> TempFileBuffer;

	if (!FFileHelper::LoadFileToArray(TempFileBuffer, *DNAFilename)) //load entire DNA file into the array
	{
		UE_LOG(LogDNA, Error, TEXT("Couldn't read DNA file %s!"), *DNAFilename);
		return false;
	}

	UE::TWriteScopeLock DNAScopeLock{ DNAUpdateLock };

	DNAReader = ReadDNAFromBuffer(&TempFileBuffer, EDNADataLayer::All, MaxLOD);
	if (!DNAReader.IsValid())
	{
		return false;
	}

	InvalidateRigRuntimeContext();
	InitializeRigRuntimeContext();

	return true;
}

void UDNA::Serialize(FArchive& Ar)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));

	Super::Serialize(Ar);

	Ar.UsingCustomVersion(FDNAAssetCustomVersion::GUID);

	UE::TWriteScopeLock DNAScopeLock{ DNAUpdateLock };

	if (Ar.CustomVer(FDNAAssetCustomVersion::GUID) >= FDNAAssetCustomVersion::BeforeCustomVersionWasAdded)
	{
		if (Ar.IsLoading())
		{
			if (Ar.CustomVer(FDNAAssetCustomVersion::GUID) == FDNAAssetCustomVersion::BeforeCustomVersionWasAdded)
			{
				// This code is referring to version where DNA Asset had different readers for Behavior and Geometry data of the DNA file
				FArchiveMemoryStream BehaviorStream{ &Ar };
				const EDNADataLayer BehaviorLayers = (
					EDNADataLayer::Behavior |
					EDNADataLayer::MachineLearnedBehavior |
					EDNADataLayer::RBFBehavior
					);
				TSharedPtr<IDNAReader> BehaviorReader = DNA_Helpers::ReadDNAFromStream(&BehaviorStream, BehaviorLayers, MaxLOD);
				// Geometry data is always present (even if only as an empty placeholder), just so the uasset
				// format remains consistent between editor and non-editor builds
				FArchiveMemoryStream GeometryStream{ &Ar };
				TSharedPtr<IDNAReader> GeometryReader = DNA_Helpers::ReadDNAFromStream(&GeometryStream, EDNADataLayer::Geometry, MaxLOD);

				pma::ScopedPtr<dna::MemoryStream> MemoryStream = pma::makeScoped<dna::MemoryStream>();
				pma::ScopedPtr<dna::BinaryStreamWriter> DnaWriter = pma::makeScoped<dna::BinaryStreamWriter>(MemoryStream.get());


#if WITH_EDITORONLY_DATA
				DnaWriter->setFrom(GeometryReader->Unwrap(), dna::DataLayer::Geometry);
#endif
				DnaWriter->setFrom(BehaviorReader->Unwrap(), CalculateDNADataLayerBitmask(BehaviorLayers));

				DnaWriter->write();

				MemoryStream->seek(0);

				// Now with combined DNA streams we can read the provided memory stream into unified DNAReader
				DNAReader = DNA_Helpers::ReadDNAFromStream(MemoryStream.get(), EDNADataLayer::All, MaxLOD);
				InvalidateRigRuntimeContext();
				InitializeRigRuntimeContext();
			}
			else if (bUseOptimizedCooking && Ar.IsLoadingFromCookedPackage() && (Ar.CustomVer(FDNAAssetCustomVersion::GUID) >= FDNAAssetCustomVersion::IntroduceOptimizedSerializationDuringCooking))
			{
				// Read already initialized RigLogic state from archive with minimum necessary DNA data
				bool IsValid = false;
				Ar << IsValid;
				if (IsValid)
				{
					FArchiveMemoryStream DNAStream{&Ar};
					DNAReader = DNA_Helpers::ReadDNAFromStream(&DNAStream, EDNADataLayer::All, MaxLOD);
					TSharedPtr<FRigLogic> RigLogic = MakeShared<FRigLogic>(&Ar);
					TSharedPtr<FSharedRigRuntimeContext> NewContext = MakeShared<FSharedRigRuntimeContext>(DNAReader, RigLogic);
					{
						UE::TWriteScopeLock ContextScopeLock{RigRuntimeContextUpdateLock};
						RigRuntimeContext = NewContext;
					}
				}
			}
			else
			{
				FArchiveMemoryStream DNAStream{ &Ar };
				EDNADataLayer DNALayers = (
					EDNADataLayer::Behavior |
					EDNADataLayer::MachineLearnedBehavior |
					EDNADataLayer::RBFBehavior
					);

				if (!Ar.IsCooking())
				{
					DNALayers |= EDNADataLayer::Geometry;
				}

				DNAReader = DNA_Helpers::ReadDNAFromStream(&DNAStream, DNALayers, MaxLOD);
				InvalidateRigRuntimeContext();
				InitializeRigRuntimeContext();
			}
		}
		else if (Ar.IsSaving())
		{
			if (bUseOptimizedCooking && Ar.IsCooking() && (Ar.CustomVer(FDNAAssetCustomVersion::GUID) >= FDNAAssetCustomVersion::IntroduceOptimizedSerializationDuringCooking))
			{
				// Write already initialized RigLogic state into archive with minimum necessary DNA data
				bool IsValid = DNAReader.IsValid();
				Ar << IsValid;
				if (IsValid)
				{
					FArchiveMemoryStream DNAStream{&Ar};
					TSharedPtr<IDNAReader> MinRuntimeDNA = DNA_Helpers::CopyMinimumRuntimeDNA(DNAReader.Get());
					DNA_Helpers::WriteDNAToStream(MinRuntimeDNA.Get(), EDNADataLayer::All, &DNAStream);
					RigRuntimeContext->RigLogic->Dump(&Ar);
				}
			}
			else
			{
				TSharedPtr<IDNAReader> EmptyDNA = DNA_Helpers::CreateEmptyDNA(DNA_Helpers::AVG_EMPTY_SIZE);
				IDNAReader* ReaderPtr = (DNAReader.IsValid() ? static_cast<IDNAReader*>(DNAReader.Get()) : EmptyDNA.Get());
				FArchiveMemoryStream DNAStream{ &Ar };
	
				EDNADataLayer DNALayers = (
					EDNADataLayer::Behavior |
					EDNADataLayer::MachineLearnedBehavior |
					EDNADataLayer::RBFBehavior
					);
	#if WITH_EDITORONLY_DATA
				// Geometry data is discarded unless in Editor
				DNALayers |= EDNADataLayer::Geometry;
	#endif // #if WITH_EDITORONLY_DATA
	
				DNA_Helpers::WriteDNAToStream(ReaderPtr, DNALayers, &DNAStream);
			}
		}
	}
}

#if WITH_EDITOR
void UDNA::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.MemberProperty == nullptr)
	{
		return;
	}

	const FName& MemberPropertyName = PropertyChangedEvent.MemberProperty->GetFName();
	if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(UDNA, RigLogicConfiguration))
	{
		UE::TWriteScopeLock DNAScopeLock{ DNAUpdateLock };
		InvalidateRigRuntimeContext();
		InitializeRigRuntimeContext();
	}
}
#endif
