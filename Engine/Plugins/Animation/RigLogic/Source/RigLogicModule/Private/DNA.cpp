// Copyright Epic Games, Inc. All Rights Reserved.

#include "DNA.h"
#include "DNAUtils.h"

#include "ArchiveMemoryStream.h"
#include "DNAAssetCustomVersion.h"
#include "DNAReaderAdapter.h"
#include "DNAIndexMapping.h"
#include "DNAUtils.h"
#include "FMemoryResource.h"
#include "LegacyDNAAssetUtils.h"
#include "RigLogicMemoryStream.h"
#include "SharedRigRuntimeContext.h"

#if WITH_EDITORONLY_DATA
#include "EditorFramework/AssetImportData.h"
#endif
#if WITH_EDITOR
#include "Interfaces/ITargetPlatform.h"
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
		return LoadDNAFromStream(Stream.get());
	}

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

	static TSharedPtr<IDNAReader> ReloadDNAReaderAs(TSharedPtr<IDNAReader> InDNAReader, const FDNAConfig& DNAConfig)
	{
		LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
		pma::ScopedPtr<dna::MemoryStream> MemoryStream = pma::makeScoped<dna::MemoryStream>();
		pma::ScopedPtr<dna::BinaryStreamWriter> DNAWriter = pma::makeScoped<dna::BinaryStreamWriter>(MemoryStream.get());
		DNAWriter->setFrom(InDNAReader->Unwrap());
		DNAWriter->write();
		MemoryStream->seek(0);
		return ReadDNAFromStream(MemoryStream.get(), DNAConfig);
	}

	static int32 AutoSelectImplicitlyLoadedLayers(int32 Layers)
	{
		// GeometryWithoutBlendShapes takes precedence over Geometry
		constexpr int32 GeometryBit = 1 << static_cast<uint8>(EDNADataLayerUIProxy::Geometry);
		constexpr int32 GeometryNoBSBit = 1 << static_cast<uint8>(EDNADataLayerUIProxy::GeometryNoBlendShapes);
		if (Layers & GeometryNoBSBit)
		{
			Layers &= ~GeometryBit;
		}

		static constexpr EDNADataLayer Mapping[] = {
			EDNADataLayer::Descriptor,                 // UIProxy::Descriptor = 0
			EDNADataLayer::Definition,                 // UIProxy::Definition = 1
			EDNADataLayer::Behavior,                   // UIProxy::Behavior = 2
			EDNADataLayer::Geometry,                   // UIProxy::Geometry = 3
			EDNADataLayer::GeometryWithoutBlendShapes, // UIProxy::GeometryNoBlendShapes = 4
			EDNADataLayer::MachineLearnedBehavior,     // UIProxy::MLBehavior = 5
			EDNADataLayer::RBFBehavior,                // UIProxy::RBFBehavior = 6
		};
		int32 Result = 0;
		for (int32 i = 0; i < UE_ARRAY_COUNT(Mapping); ++i)
		{
			if (Layers & (1 << i))
			{
				Result |= static_cast<int32>(Mapping[i]);
			}
		}
		return Result;
	}
}

#if WITH_EDITOR
static ERigLogicFloatingPointType ResolveFloatingPointTypeForPlatform(ERigLogicFloatingPointType InType, const ITargetPlatform* TargetPlatform)
{
	if (InType != ERigLogicFloatingPointType::Auto)
	{
		return InType;
	}

	// Desktop platforms default to Float, everything else to HalfFloat
	const FString PlatformGroup = TargetPlatform->GetPlatformInfo().PlatformGroupName.ToString();
	if (PlatformGroup == TEXT("Desktop"))
	{
		return ERigLogicFloatingPointType::Float;
	}
	return ERigLogicFloatingPointType::HalfFloat;
}
#endif // WITH_EDITOR

UDNA::UDNA() : MemoryResource(FMemoryResource::SharedInstance()), RigRuntimeContext(nullptr)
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

	DNAConfig.CoordinateSystem = SourceDNAReader->GetCoordinateSystem();
	DNAConfig.RotationSequence = SourceDNAReader->GetRotationSequence();
	DNAConfig.RotationSign = SourceDNAReader->GetRotationSign();
	DNAConfig.FaceWindingOrder = SourceDNAReader->GetFaceWindingOrder();
	DNAConfig.CoordinateSystemTransformPolicy = ECoordinateSystemTransformPolicy::Transform;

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

	DNAConfig = Other->DNAConfig;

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
	if (DNAReader.IsValid())
	{
		TSharedPtr<FRigLogic> RigLogic = MakeShared<FRigLogic>(DNAReader.Get(), RigLogicConfiguration);
		TSharedPtr<FSharedRigRuntimeContext> NewContext = MakeShared<FSharedRigRuntimeContext>(DNAReader, RigLogic);
		{
			UE::TWriteScopeLock ContextScopeLock{ RigRuntimeContextUpdateLock };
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

void UDNA::ConvertDNAReaderToInitialSource()
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));
	FDNAConfig SourceDNAConfig;
	SourceDNAConfig.CoordinateSystem = {EDirection::Left, EDirection::Up, EDirection::Front};
	SourceDNAConfig.RotationSequence = ERotationSequence::XYZ;
	SourceDNAConfig.RotationSign = {ERotationDirection::Positive, ERotationDirection::Positive, ERotationDirection::Positive};
	SourceDNAConfig.FaceWindingOrder = EFaceWindingOrder::CCW;
	SourceDNAConfig.CoordinateSystemTransformPolicy = ECoordinateSystemTransformPolicy::Transform;

	pma::ScopedPtr<dna::MemoryStream> MemoryStream = pma::makeScoped<dna::MemoryStream>();
	pma::ScopedPtr<dna::BinaryStreamWriter> DNAWriter = pma::makeScoped<dna::BinaryStreamWriter>(MemoryStream.get());
	DNAWriter->setFrom(DNAReader->Unwrap());
	DNAWriter->write();
	MemoryStream->seek(0);
	TSharedPtr<IDNAReader> ConvertedDNAReader = ReadDNAFromStream(MemoryStream.get(), SourceDNAConfig);

	FDNAConfig LegacyDNAConfig = FDNAConfig::Legacy();
	LegacyDNAConfig.CoordinateSystemTransformPolicy = ECoordinateSystemTransformPolicy::Transform;
	MemoryStream->seek(0);
	DNAReader = ReadDNAFromStream(MemoryStream.get(), LegacyDNAConfig);
	InvalidateRigRuntimeContext();
	InitializeRigRuntimeContext();

	DNAConfig = LegacyDNAConfig;
	DNAReader = ConvertedDNAReader;
}

bool UDNA::Init(const FString& DNAFilename)
{
	return Init(DNAFilename, {});
}

bool UDNA::Init(const FString& DNAFilename, const FDNAConfig& InDNAConfig)
{
	LLM_SCOPE_BYNAME(TEXT("Animation/RigLogic"));

	if (!rl4::Status::isOk())
	{
		UE_LOGF(LogDNA, Warning, "%ls", ANSI_TO_TCHAR(rl4::Status::get().message));
	}

#if WITH_EDITORONLY_DATA
	AssetImportData = NewObject<UAssetImportData>(this, TEXT("AssetImportData"));
	TArray<FAssetImportInfo::FSourceFile> SourceFiles = { FAssetImportInfo::FSourceFile(DNAFilename) };
	AssetImportData->SetSourceFiles(MoveTemp(SourceFiles));
#endif

	if (!FPaths::FileExists(DNAFilename))
	{
		UE_LOGF(LogDNA, Error, "DNA file %ls doesn't exist!", *DNAFilename);
		return false;
	}

	// Temporary buffer for the DNA file
	TArray<uint8> TempFileBuffer;

	if (!FFileHelper::LoadFileToArray(TempFileBuffer, *DNAFilename)) //load entire DNA file into the array
	{
		UE_LOGF(LogDNA, Error, "Couldn't read DNA file %ls!", *DNAFilename);
		return false;
	}

	UE::TWriteScopeLock DNAScopeLock{ DNAUpdateLock };

	DNAConfig = InDNAConfig;
	DNAReader = LoadDNAFromBuffer(&TempFileBuffer, DNAConfig);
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

	// CDO has no DNA payload to (de)serialize.
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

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
				DNAConfig = FDNAConfig::Legacy();
				DNAConfig.Layers = static_cast<int32>(BehaviorLayers);
				TSharedPtr<IDNAReader> BehaviorReader = LoadDNAFromStream(&BehaviorStream, DNAConfig);
				// Geometry data is always present (even if only as an empty placeholder), just so the uasset
				// format remains consistent between editor and non-editor builds
				FArchiveMemoryStream GeometryStream{ &Ar };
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
				DNAConfig.CoordinateSystemTransformPolicy = ECoordinateSystemTransformPolicy::Transform;
				DNAConfig.Layers = static_cast<int32>(EDNADataLayer::All);
				DNAReader = LoadDNAFromStream(MemoryStream.get(), DNAConfig);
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
					FArchiveMemoryStream DNAStream(&Ar);
					// IMPORTANT: do NOT pass UDNA::DNAConfig here. The bytes in the stream are
					// MinRuntimeDNA, written from CookedDNA -- which was already LOD-filtered by
					// the cook-target's MaxLOD/MinLOD. UDNA::DNAConfig still carries those same
					// values (PreSave flattened them into Default), so applying them again would
					// re-clamp against an already-clamped stream and produce a zero-LOD reader,
					// breaking FDNAIndexMapping which relies on DNAReader->GetLODCount() to size
					// MorphTargetCurvesPerLOD / MaskMultiplierCurvesPerLOD.
					// A default FDNAConfig has MaxLOD=0 / MinLOD=-1 (load all LODs in the stream)
					// and Preserve coordinate-transform policy, which is what we want here since
					// the stream bytes are already in the cook-target's coordinate space.
					const FDNAConfig PassThroughConfig;
					DNAReader = LoadDNAFromStream(&DNAStream, PassThroughConfig);
					TSharedPtr<FRigLogic> RigLogic = MakeShared<FRigLogic>(&Ar, RigLogicConfiguration);
					TSharedPtr<FSharedRigRuntimeContext> NewContext = MakeShared<FSharedRigRuntimeContext>(DNAReader, RigLogic);
					{
						UE::TWriteScopeLock ContextScopeLock(RigRuntimeContextUpdateLock);
						RigRuntimeContext = NewContext;
					}
				}
			}
			else if (Ar.CustomVer(FDNAAssetCustomVersion::GUID) <= FDNAAssetCustomVersion::GeneralizedCoordinateSystemConversion)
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

				if (Ar.CustomVer(FDNAAssetCustomVersion::GUID) < FDNAAssetCustomVersion::GeneralizedCoordinateSystemConversion)
				{
					DNAConfig = FDNAConfig::Legacy();
					DNAConfig.CoordinateSystemTransformPolicy = ECoordinateSystemTransformPolicy::Transform;
				}
				DNAConfig.Layers = static_cast<int32>(DNALayers);
				DNAReader = LoadDNAFromStream(&DNAStream, DNAConfig);
				// For future asset reimports, this must migrate to Transform
				DNAConfig.CoordinateSystemTransformPolicy = ECoordinateSystemTransformPolicy::Transform;

				// Handle broken asset data
				const bool IsSameCoordinateSystem = (DNAReader->GetCoordinateSystem() == DNAConfig.CoordinateSystem &&
													DNAReader->GetRotationSequence() == DNAConfig.RotationSequence &&
													DNAReader->GetRotationSign() == DNAConfig.RotationSign &&
													DNAReader->GetFaceWindingOrder() == DNAConfig.FaceWindingOrder);
				if ((Ar.CustomVer(FDNAAssetCustomVersion::GUID) >= FDNAAssetCustomVersion::GeneralizedCoordinateSystemConversion) && !IsSameCoordinateSystem)
				{
					if (DNAReader->GetCoordinateSystem() == DNAConfig.CoordinateSystem)
					{
						// Coordinate system matches but rotation signs not, these are new assets created in the intermediate stage where the implementation incorrectly
						// assigned positive rotation signs for the destination UE system
						DNAConfig.CoordinateSystemTransformPolicy = ECoordinateSystemTransformPolicy::Transform;
						DNAReader = DNA_Helpers::ReloadDNAReaderAs(DNAReader, DNAConfig);
					}
					else
					{
						// New asset but old coordinate system (UEMHC makes these types), legacy data
						DNAConfig = FDNAConfig::Legacy();
						DNAConfig.CoordinateSystemTransformPolicy = ECoordinateSystemTransformPolicy::Transform;
						DNAConfig.Layers = static_cast<int32>(DNALayers);
						DNAReader = DNA_Helpers::ReloadDNAReaderAs(DNAReader, DNAConfig);
					}
				}

				InvalidateRigRuntimeContext();
				InitializeRigRuntimeContext();
			}
			else
			{
				FArchiveMemoryStream DNAStream(&Ar);
				DNAReader = LoadDNAFromStream(&DNAStream, DNAConfig);
				InvalidateRigRuntimeContext();
				InitializeRigRuntimeContext();
			}
		}
		else if (Ar.IsSaving())
		{
			if (bUseOptimizedCooking && Ar.IsCooking() && (Ar.CustomVer(FDNAAssetCustomVersion::GUID) >= FDNAAssetCustomVersion::IntroduceOptimizedSerializationDuringCooking))
			{
				// Write already initialized RigLogic state into archive with minimum necessary DNA data
				bool IsValid = DNAReader.IsValid() && RigRuntimeContext->RigLogic.IsValid();
				Ar << IsValid;
				if (IsValid)
				{
					// Determine the source reader and RigLogic to write. By default we use the
					// host-built reader and the live RigLogic. If the cook target's resolved
					// LOD / RigLogic config differs from the host's, we rebuild both with the
					// cook-target values so the cooked archive contains data matching the target
					// -- including the Definition-layer entries written via MinRuntimeDNA, since
					// CopyMinimumRuntimeDNA's output is filtered by MaxLOD/MinLOD (joint, mesh,
					// blend-shape names, etc.).
					IDNAReader* SourceReader = DNAReader.Get();
					TSharedPtr<FRigLogic> RigLogic = RigRuntimeContext->RigLogic;
					TSharedPtr<IDNAReader> CookedDNA;  // kept alive across the writes below when bNeedsRebuild

#if WITH_EDITOR
					// PreSave has already flattened DNAConfig.* and RigLogicConfiguration.*
					// per-platform fields into Default for the cook target, so GetDefault()
					// returns the resolved cook-target value here.
					const int32 CookMaxLOD = DNAConfig.MaxLODPerPlatform.GetDefault();
					const int32 CookMinLOD = DNAConfig.MinLODPerPlatform.GetDefault();
					const ERigLogicCalculationType CookCalcType = static_cast<ERigLogicCalculationType>(RigLogicConfiguration.CalculationTypePerPlatform.GetDefault());
					const ERigLogicFloatingPointType CookFPType = static_cast<ERigLogicFloatingPointType>(RigLogicConfiguration.FloatingPointTypePerPlatform.GetDefault());

					// Host snapshots: the FDNAConfig the reader was built with on this host
					// (cached at reader construction by ResolveDNAConfigForHost) and the
					// FRigLogicConfiguration the live FRigLogic instance was built with
					// (FRigLogic stores its own copy, untouched by PreSave). Both are
					// already resolved to scalar values, so GetDefault() is safe and
					// race-free (no GetValue() -> OnGetPreviewPlatform read).
					const FDNAConfig& HostDNAConfig = DNAReader->GetConfig();
					const FRigLogicConfiguration& HostRigLogicConfig = RigLogic->GetConfiguration();

					const bool bNeedsRebuild =
						CookMaxLOD != HostDNAConfig.MaxLODPerPlatform.GetDefault()
						|| CookMinLOD != HostDNAConfig.MinLODPerPlatform.GetDefault()
						|| CookCalcType != static_cast<ERigLogicCalculationType>(HostRigLogicConfig.CalculationTypePerPlatform.GetDefault())
						|| CookFPType != static_cast<ERigLogicFloatingPointType>(HostRigLogicConfig.FloatingPointTypePerPlatform.GetDefault());

					if (bNeedsRebuild)
					{
						FDNAConfig CookTargetDNAConfig = DNAConfig;
						CookTargetDNAConfig.MaxLODPerPlatform = FPerPlatformInt(CookMaxLOD);
						CookTargetDNAConfig.MinLODPerPlatform = FPerPlatformInt(CookMinLOD);

						FRigLogicConfiguration CookTargetRigLogicConfig = RigLogicConfiguration;
						CookTargetRigLogicConfig.CalculationTypePerPlatform = FPerPlatformERigLogicCalculationType(CookCalcType);
						CookTargetRigLogicConfig.FloatingPointTypePerPlatform = FPerPlatformERigLogicFloatingPointType(CookFPType);

						CookedDNA = DNA_Helpers::ReloadDNAReaderAs(DNAReader, CookTargetDNAConfig);
						SourceReader = CookedDNA.Get();
						RigLogic = MakeShared<FRigLogic>(SourceReader, CookTargetRigLogicConfig);
					}
#endif  // WITH_EDITOR

					FArchiveMemoryStream DNAStream(&Ar);
					TSharedPtr<IDNAReader> MinRuntimeDNA = DNA_Helpers::CopyMinimumRuntimeDNA(SourceReader);
					SaveDNAToStream(MinRuntimeDNA.Get(), EDNADataLayer::All, &DNAStream);
					RigLogic->Dump(&Ar);
				}
			}
			else
			{
				TSharedPtr<IDNAReader> EmptyDNA = DNA_Helpers::CreateEmptyDNA(DNA_Helpers::AVG_EMPTY_SIZE);
				IDNAReader* ReaderPtr = (DNAReader.IsValid() ? static_cast<IDNAReader*>(DNAReader.Get()) : EmptyDNA.Get());
				FArchiveMemoryStream DNAStream(&Ar);
				SaveDNAToStream(ReaderPtr, static_cast<EDNADataLayer>(DNAConfig.Layers), &DNAStream);
			}
		}
	}
}

void UDNA::PreSave(FObjectPreSaveContext SaveContext)
{
	Super::PreSave(SaveContext);

#if WITH_EDITOR
	if (SaveContext.IsCooking())
	{
		const ITargetPlatform* Platform = SaveContext.GetTargetPlatform();
		if (Platform)
		{
			const FName PlatformName = *Platform->IniPlatformName();

			// Flatten per-platform values into Default for the cooked build.
			// The PerPlatform map is WITH_EDITORONLY_DATA and will be stripped,
			// so Default must hold the resolved value for this platform.

			// DNAConfig
			DNAConfig.MaxLODPerPlatform.Default = DNAConfig.MaxLODPerPlatform.GetValueForPlatform(PlatformName);
			DNAConfig.MinLODPerPlatform.Default = DNAConfig.MinLODPerPlatform.GetValueForPlatform(PlatformName);

			// RigLogicConfiguration
			RigLogicConfiguration.CalculationTypePerPlatform.Default = RigLogicConfiguration.CalculationTypePerPlatform.GetValueForPlatform(PlatformName);
			RigLogicConfiguration.FloatingPointTypePerPlatform.Default = static_cast<int32>(ResolveFloatingPointTypeForPlatform(RigLogicConfiguration.FloatingPointTypePerPlatform.GetEnumValueForPlatform(PlatformName), Platform));
			RigLogicConfiguration.EnableMultiThreadMLComputePerPlatform.Default = RigLogicConfiguration.EnableMultiThreadMLComputePerPlatform.GetValueForPlatform(PlatformName);
		}
	}
#endif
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
	else if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(UDNA, DNAConfig))
	{
		DNAConfig.Layers = DNA_Helpers::AutoSelectImplicitlyLoadedLayers(DNAConfig.Layers);

		UE::TWriteScopeLock DNAScopeLock(DNAUpdateLock);
		pma::ScopedPtr<dna::MemoryStream> MemoryStream = pma::makeScoped<dna::MemoryStream>();
		pma::ScopedPtr<dna::BinaryStreamWriter> DNAWriter = pma::makeScoped<dna::BinaryStreamWriter>(MemoryStream.get());
		DNAWriter->setFrom(DNAReader->Unwrap());
		DNAWriter->write();
		MemoryStream->seek(0);
		DNAReader = LoadDNAFromStream(MemoryStream.get(), DNAConfig);
		InvalidateRigRuntimeContext();
		InitializeRigRuntimeContext();

		// Editing DNAConfig changes which LODs (and which Definition-layer entries)
		// the reader exposes. Cached FDNAIndexMapping entries were built against the
		// previous reader and would silently return stale data on lookup, since the
		// container is keyed by (SkeletalMesh, Skeleton) and only invalidates on
		// Skeleton GUID change. Drop the cache so consumers rebuild against the new
		// reader on next GetDNAIndexMapping call.
		{
			UE::TWriteScopeLock MappingScopeLock(DNAIndexMappingUpdateLock);
			DNAIndexMappingContainer.Empty();
		}
	}
}
#endif
