// Copyright Epic Games, Inc. All Rights Reserved.
#include "Materials/Translation/MaterialTranslatorDDC.h"

#if WITH_EDITOR

#include "Async/ManualResetEvent.h"
#include "Containers/BitArray.h"
#include "Containers/Queue.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataRequestOwner.h"
#include "HAL/CriticalSection.h"
#include "MaterialShader.h"
#include "MaterialShaderType.h"
#include "Materials/MaterialSharedPrivate.h"
#include "Materials/Translation/MaterialTranslator.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Optional.h"
#include "Misc/ScopeLock.h"
#include "Serialization/BufferArchive.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/ShaderKeyGenerator.h"
#include "Templates/Function.h"

// MIR translator DDC versioning.
//
// The base shader-map key string already encodes:
//   - The template hash (FMaterialSourceTemplate::GetTemplateHashString)
//   - The legacy FDevSystemGuids::MaterialTranslationDDCVersion
// both via FHLSLMaterialTranslator::AppendVersion()
//
// This local FGuid is an MIR-specific cache invalidation lever, independent of the legacy bump path.
// Bump this GUID when changing anything that affects what we serialize into MIR DDC entries
//
// When MIR is no longer experimental, promote this to FDevSystemGuids::MaterialIRTranslationDDCVersion for branch-overridable versioning.
static FGuid const GMaterialIRTranslationDDCVersion(0x59DF101F, 0xBA1C46FA, 0x930BD2EE, 0x6436AE8C);

static UE::DerivedData::FCacheBucket const GMaterialIRTranslationDDCBucket = UE::DerivedData::FCacheBucket(TEXT("MaterialIRTranslation"));
static UE::DerivedData::FValueId const GMaterialIRCompilationOutputId      = UE::DerivedData::FValueId::FromName("FMaterialIR_CompilationOutput");
static UE::DerivedData::FValueId const GMaterialIRShaderParamsId           = UE::DerivedData::FValueId::FromName("FMaterialIR_ShaderParams");
static UE::DerivedData::FValueId const GMaterialIREnvironmentId            = UE::DerivedData::FValueId::FromName("FMaterialIR_Environment");

static TAutoConsoleVariable<bool> CVarPrefetchTranslationDDC(
	TEXT("r.Material.Translator.PrefetchTranslationDDC"),
	true,
	TEXT("When enabled, bulk recompiles (preview platform switch, quality change) issue every MIR translation DDC lookup up front\n")
	TEXT("as one batched request, instead of blocking on one round trip per material."),
	ECVF_Default);

void MaterialTranslation::AppendMaterialIRTranslationVersion(FShaderKeyGenerator& KeyGen)
{
	KeyGen.AppendDebugText(TEXT("_MIRVer_"));
	KeyGen.Append(GMaterialIRTranslationDDCVersion);
	KeyGen.AppendSeparator();
}

// Same policy as the legacy translator (HLSLMaterialTranslator.cpp:1200-1208).
bool MaterialTranslation::IsMIRTranslationDDCAllowed(const FMaterial& Material)
{
	static bool const bNoMaterialTranslationDDC = FParse::Param(FCommandLine::Get(), TEXT("nomaterialtranslationddc"));
	return !bNoMaterialTranslationDDC && !Material.IsPreview() && Material.IsPersistent();
}

static FString GetMIRTranslationRequestName(const FMaterial& Material)
{
	const UMaterialInterface* MaterialInterface = Material.GetMaterialInterface();
	return MaterialInterface ? MaterialInterface->GetName() : Material.GetFriendlyName();
}

// The shader map key string plus a MIR-specific suffix. Bumping the local GMaterialIRTranslationDDCVersion invalidates only
// MIR entries, bumping the legacy MaterialTranslationDDCVersion invalidates both.
static FIoHash ComputeMIRTranslationDDCKeyHash(const FMaterialShaderMapId& ShaderMapId, const FConservativeShaderParameters& ShaderParameters, EShaderPlatform ShaderPlatform)
{
	TUtf8StringBuilder<2048> MirKeyBuilder;
	MirKeyBuilder << GetMaterialShaderMapKeyString(ShaderMapId, ShaderParameters, ShaderPlatform, false);
	MirKeyBuilder << UTF8TEXTVIEW("_MIR_");
	GMaterialIRTranslationDDCVersion.AppendString(MirKeyBuilder, EGuidFormats::Digits);
	return FIoHash::HashBuffer(MakeMemoryView(MirKeyBuilder));
}

static bool AreShaderParametersIdentical(const FMaterialShaderParameters& A, const FMaterialShaderParameters& B)
{
	// The base is zero-filled and hashed as raw bytes by the layout cache, so a byte compare matches its notion of identity.
	return FMemory::Memcmp(static_cast<const FMaterialShaderParametersBase*>(&A), static_cast<const FMaterialShaderParametersBase*>(&B), sizeof(FMaterialShaderParametersBase)) == 0
		&& A.MaterialShaderTags == B.MaterialShaderTags;
}

// Returns false when the record is missing any of the values BuildMIRTranslationRecord writes.
static bool DecodeMIRTranslationRecord(
	const UE::DerivedData::FCacheRecord& Record,
	const ITargetPlatform* TargetPlatform,
	FMaterialCompilationOutput& OutCompilationOutput,
	TMap<FString, FString>& OutShaderStringParameters,
	FShaderCompilerEnvironment& OutEnvironment)
{
	FSharedBuffer const CompOutputBuf   = Record.GetValue(GMaterialIRCompilationOutputId).GetData().Decompress();
	FSharedBuffer const ShaderParamsBuf = Record.GetValue(GMaterialIRShaderParamsId).GetData().Decompress();
	FSharedBuffer const EnvBuf          = Record.GetValue(GMaterialIREnvironmentId).GetData().Decompress();

	if (CompOutputBuf.IsNull() || ShaderParamsBuf.IsNull() || EnvBuf.IsNull())
	{
		return false;
	}

	// FMaterialCompilationOutput uses memory-image serialization (matches legacy HLSLMaterialTranslator.cpp:15032-15040).
	FShaderMapPointerTable PointerTable;
	FPlatformTypeLayoutParameters LayoutParams;
	LayoutParams.InitializeForPlatform(TargetPlatform);
	FMemoryReaderView CompOutputReader{ TArrayView<uint8 const>{ (uint8 const*)CompOutputBuf.GetData(), (int32)CompOutputBuf.GetSize() } };
	FMemoryImageObject LoadedContent = FMemoryImageResult::LoadFromArchive(CompOutputReader, StaticGetTypeLayoutDesc<FMaterialCompilationOutput>(), &PointerTable, LayoutParams);
	OutCompilationOutput = *(FMaterialCompilationOutput*)LoadedContent.Object;

	FMemoryReaderView ShaderParamsReader{ TArrayView<uint8 const>{ (uint8 const*)ShaderParamsBuf.GetData(), (int32)ShaderParamsBuf.GetSize() } };
	ShaderParamsReader << OutShaderStringParameters;

	FMemoryReaderView EnvReader{ TArrayView<uint8 const>{ (uint8 const*)EnvBuf.GetData(), (int32)EnvBuf.GetSize() } };
	EnvReader << OutEnvironment;

	return true;
}

static UE::DerivedData::FCacheRecord BuildMIRTranslationRecord(
	const UE::DerivedData::FCacheKey& Key,
	FMaterialCompilationOutput& CompilationOutput,
	TMap<FString, FString>& ShaderStringParameters,
	FShaderCompilerEnvironment& Environment)
{
	using namespace UE::DerivedData;

	FCacheRecordBuilder RecordBuilder{ Key };

	// CompilationOutput: memory-image (matches legacy PushResultsToDDC, HLSLMaterialTranslator.cpp:15059-15074).
	FBufferArchive CompOutputArchive;
	{
		FShaderMapPointerTable PointerTable;
		FMemoryImage MemoryImage;
		MemoryImage.PrevPointerTable = &PointerTable;
		MemoryImage.PointerTable = &PointerTable;
		MemoryImage.TargetLayoutParameters.InitializeForArchive(CompOutputArchive);

		FMemoryImageWriter Writer(MemoryImage);
		Writer.WriteRootObject(&CompilationOutput, StaticGetTypeLayoutDesc<FMaterialCompilationOutput>());

		FMemoryImageResult MemoryImageResult;
		MemoryImage.Flatten(MemoryImageResult, true);
		MemoryImageResult.SaveToArchive(CompOutputArchive);
	}
	// AddValue compresses into its own buffer, so the record outlives the archives.
	RecordBuilder.AddValue(GMaterialIRCompilationOutputId, FSharedBuffer::MakeView(CompOutputArchive.GetData(), CompOutputArchive.Num()));

	FBufferArchive ShaderParamsArchive;
	ShaderParamsArchive << ShaderStringParameters;
	RecordBuilder.AddValue(GMaterialIRShaderParamsId, FSharedBuffer::MakeView(ShaderParamsArchive.GetData(), ShaderParamsArchive.Num()));

	FBufferArchive EnvArchive;
	EnvArchive << Environment;
	RecordBuilder.AddValue(GMaterialIREnvironmentId, FSharedBuffer::MakeView(EnvArchive.GetData(), EnvArchive.Num()));

	return RecordBuilder.Build();
}

namespace
{
	// Overlaps the MIR translation DDC lookups of a bulk recompile instead of blocking on one round trip per material.
	// Alive on the game thread for the duration of CacheWithMaterialTranslationPrefetch.
	struct FMaterialTranslationPrefetchBatch
	{
		struct FLookup
		{
			UE::DerivedData::FCacheGetRequest Request;
			TArray<int32, TInlineAllocator<1>> Owners;
			UE::FManualResetEvent Completed;

			// Guarded by Lock. Record is only set by a hit.
			TOptional<UE::DerivedData::FCacheRecord> Record;
			bool bTaken = false;
		};

		// The key a prefetched resource was looked up with, reused by translation when its id and parameters are unchanged.
		struct FPrefetchedKey
		{
			FMaterialShaderMapId ShaderMapId;
			FConservativeShaderParameters ShaderParameters;
			FIoHash KeyHash;
		};

		explicit FMaterialTranslationPrefetchBatch(int32 NumOwners);
		~FMaterialTranslationPrefetchBatch();

		void OnLookupComplete(UE::DerivedData::FCacheGetResponse&& Response);
		void Dispatch();
		void ForEachOwner(TFunctionRef<void(int32 OwnerIndex)> Visitor);

		// Lookups, LookupIndexByKey and the owner count are fixed once dispatched, so DDC callbacks read them without the lock.
		TArray<TUniquePtr<FLookup>> Lookups;
		TMap<FIoHash, int32> LookupIndexByKey;
		TMap<const FMaterial*, FPrefetchedKey> KeyByMaterial;
		TArray<int32> PendingLookupsPerOwner;
		TQueue<int32, EQueueMode::Mpsc> ReadyOwners;
		FCriticalSection Lock;
		UE::DerivedData::FRequestOwner RequestOwner{ UE::DerivedData::EPriority::Highest };
		FMaterialTranslationPrefetchBatch* PreviousActive = nullptr;
		int32 CurrentOwner = INDEX_NONE;
		bool bDispatched = false;
	};
}

// Set on the game thread for the lifetime of a FMaterialTranslationPrefetchBatch.
static FMaterialTranslationPrefetchBatch* GActiveTranslationPrefetch = nullptr;

FMaterialTranslationPrefetchBatch::FMaterialTranslationPrefetchBatch(int32 NumOwners)
{
	PendingLookupsPerOwner.SetNumZeroed(NumOwners);
	PreviousActive = GActiveTranslationPrefetch;
	GActiveTranslationPrefetch = this;
}

FMaterialTranslationPrefetchBatch::~FMaterialTranslationPrefetchBatch()
{
	GActiveTranslationPrefetch = PreviousActive;

	// Waits for in-flight callbacks, which reference this batch.
	RequestOwner.Cancel();
}

void FMaterialTranslationPrefetchBatch::OnLookupComplete(UE::DerivedData::FCacheGetResponse&& Response)
{
	FLookup& Lookup = *Lookups[(int32)Response.UserData];
	{
		FScopeLock ScopeLock(&Lock);
		if (Response.Status == UE::DerivedData::EStatus::Ok)
		{
			Lookup.Record.Emplace(MoveTemp(Response.Record));
		}

		for (const int32 OwnerIndex : Lookup.Owners)
		{
			if (--PendingLookupsPerOwner[OwnerIndex] == 0)
			{
				ReadyOwners.Enqueue(OwnerIndex);
			}
		}
	}
	Lookup.Completed.Notify();
}

void FMaterialTranslationPrefetchBatch::Dispatch()
{
	bDispatched = true;
	CurrentOwner = INDEX_NONE;

	for (int32 OwnerIndex = 0; OwnerIndex < PendingLookupsPerOwner.Num(); ++OwnerIndex)
	{
		if (PendingLookupsPerOwner[OwnerIndex] == 0)
		{
			ReadyOwners.Enqueue(OwnerIndex);
		}
	}

	if (Lookups.IsEmpty())
	{
		return;
	}

	TArray<UE::DerivedData::FCacheGetRequest> Requests;
	Requests.Reserve(Lookups.Num());
	for (const TUniquePtr<FLookup>& Lookup : Lookups)
	{
		Requests.Add(Lookup->Request);
	}

	UE::DerivedData::GetCache().Get(Requests, RequestOwner, [this](UE::DerivedData::FCacheGetResponse&& Response)
	{
		OnLookupComplete(MoveTemp(Response));
	});
}

void FMaterialTranslationPrefetchBatch::ForEachOwner(TFunctionRef<void(int32 OwnerIndex)> Visitor)
{
	const int32 NumOwners = PendingLookupsPerOwner.Num();
	TBitArray<> Visited(false, NumOwners);
	auto VisitOnce = [&Visited, &Visitor](int32 OwnerIndex)
	{
		if (!Visited[OwnerIndex])
		{
			Visited[OwnerIndex] = true;
			Visitor(OwnerIndex);
		}
	};

	int32 NextInOrder = 0;

	// When nothing has completed, progress in index order rather than idling, the visited owner then blocks on its own lookups.
	for (;;)
	{
		int32 ReadyOwner = INDEX_NONE;
		if (ReadyOwners.Dequeue(ReadyOwner))
		{
			VisitOnce(ReadyOwner);
			continue;
		}

		while (NextInOrder < NumOwners && Visited[NextInOrder])
		{
			++NextInOrder;
		}

		if (NextInOrder == NumOwners)
		{
			break;
		}
		VisitOnce(NextInOrder);
	}
}

static bool IsMaterialTranslationPrefetchEnabled()
{
	// Prefetched lookups are waited on with an event, which cannot run the DDC work inline the way FRequestOwner::Wait can.
	return IsInGameThread() && FPlatformProcess::SupportsMultithreading() && CVarPrefetchTranslationDDC.GetValueOnGameThread();
}

void MaterialTranslation::CacheWithMaterialTranslationPrefetch(int32 NumOwners, int32 NumLeadingOwners, TFunctionRef<void(int32 OwnerIndex)> BeginOwner, TFunctionRef<void(int32 OwnerIndex)> FinishOwner)
{
	// Leading owners, or every owner when the prefetch is off, are cached completely one at a time before the rest begin.
	const int32 NumSerialOwners = IsMaterialTranslationPrefetchEnabled() ? FMath::Clamp(NumLeadingOwners, 0, NumOwners) : NumOwners;
	for (int32 OwnerIndex = 0; OwnerIndex < NumSerialOwners; ++OwnerIndex)
	{
		BeginOwner(OwnerIndex);
		FinishOwner(OwnerIndex);
	}

	if (NumSerialOwners == NumOwners)
	{
		return;
	}

	FMaterialTranslationPrefetchBatch Batch(NumOwners - NumSerialOwners);
	for (int32 BatchIndex = 0; BatchIndex < NumOwners - NumSerialOwners; ++BatchIndex)
	{
		Batch.CurrentOwner = BatchIndex;
		BeginOwner(NumSerialOwners + BatchIndex);
	}

	Batch.Dispatch();
	Batch.ForEachOwner([NumSerialOwners, &FinishOwner](int32 BatchIndex)
	{
		FinishOwner(NumSerialOwners + BatchIndex);
	});
}

void MaterialTranslation::QueueMaterialTranslationPrefetch(const FMaterial& Material, const FMaterialShaderMapId& ShaderMapId)
{
	FMaterialTranslationPrefetchBatch* const Batch = IsInGameThread() ? GActiveTranslationPrefetch : nullptr;
	if (!Batch || Batch->bDispatched || Batch->CurrentOwner == INDEX_NONE || !ShaderMapId.bUsingNewHLSLGenerator || !MaterialTranslation::IsMIRTranslationDDCAllowed(Material))
	{
		return;
	}

	FConservativeShaderParameters ShaderParameters(&Material);
	const FIoHash KeyHash = ComputeMIRTranslationDDCKeyHash(ShaderMapId, ShaderParameters, Material.GetShaderPlatform());
	Batch->KeyByMaterial.Add(&Material, FMaterialTranslationPrefetchBatch::FPrefetchedKey{ ShaderMapId, MoveTemp(ShaderParameters), KeyHash });

	int32& LookupIndex = Batch->LookupIndexByKey.FindOrAdd(KeyHash, INDEX_NONE);
	if (LookupIndex == INDEX_NONE)
	{
		LookupIndex = Batch->Lookups.Num();
		FMaterialTranslationPrefetchBatch::FLookup& NewLookup = *Batch->Lookups.Add_GetRef(MakeUnique<FMaterialTranslationPrefetchBatch::FLookup>());

		NewLookup.Request.Name = GetMIRTranslationRequestName(Material);
		NewLookup.Request.Key = { GMaterialIRTranslationDDCBucket, KeyHash };
		NewLookup.Request.Policy = UE::DerivedData::ECachePolicy::Default;
		NewLookup.Request.UserData = (uint64)LookupIndex;
	}

	FMaterialTranslationPrefetchBatch::FLookup& Lookup = *Batch->Lookups[LookupIndex];
	if (!Lookup.Owners.Contains(Batch->CurrentOwner))
	{
		Lookup.Owners.Add(Batch->CurrentOwner);
		++Batch->PendingLookupsPerOwner[Batch->CurrentOwner];
	}
}

enum class EPrefetchedTranslationLookup : uint8
{
	NotPrefetched,
	Hit,
	Miss,
};

// Takes the active batch's lookup for KeyHash, waiting for it to complete.
static EPrefetchedTranslationLookup TakePrefetchedTranslationLookup(const FIoHash& KeyHash, TOptional<UE::DerivedData::FCacheRecord>& OutRecord)
{
	FMaterialTranslationPrefetchBatch* const Batch = IsInGameThread() ? GActiveTranslationPrefetch : nullptr;
	const int32* LookupIndex = (Batch && Batch->bDispatched) ? Batch->LookupIndexByKey.Find(KeyHash) : nullptr;
	if (!LookupIndex)
	{
		return EPrefetchedTranslationLookup::NotPrefetched;
	}

	FMaterialTranslationPrefetchBatch::FLookup& Lookup = *Batch->Lookups[*LookupIndex];
	Lookup.Completed.Wait();

	FScopeLock ScopeLock(&Batch->Lock);

	// Shader maps are registered by id, so a second resource with the same key is normally served by FindId before translating.
	if (Lookup.bTaken)
	{
		return EPrefetchedTranslationLookup::NotPrefetched;
	}
	Lookup.bTaken = true;

	if (!Lookup.Record.IsSet())
	{
		return EPrefetchedTranslationLookup::Miss;
	}

	OutRecord = MoveTemp(Lookup.Record);
	Lookup.Record.Reset();
	return EPrefetchedTranslationLookup::Hit;
}

FIoHash MaterialTranslation::FindOrComputeMIRTranslationDDCKeyHash(const FMaterial& Material, const FMaterialShaderMapId& ShaderMapId)
{
	FConservativeShaderParameters ShaderParameters(&Material);

	const FMaterialTranslationPrefetchBatch* const Batch = IsInGameThread() ? GActiveTranslationPrefetch : nullptr;
	const FMaterialTranslationPrefetchBatch::FPrefetchedKey* Prefetched = Batch ? Batch->KeyByMaterial.Find(&Material) : nullptr;
	if (Prefetched && Prefetched->ShaderMapId == ShaderMapId && AreShaderParametersIdentical(Prefetched->ShaderParameters, ShaderParameters))
	{
		return Prefetched->KeyHash;
	}

	return ComputeMIRTranslationDDCKeyHash(ShaderMapId, ShaderParameters, Material.GetShaderPlatform());
}

bool MaterialTranslation::GetMIRTranslationFromDDC(
	const FIoHash& KeyHash,
	const FMaterial& Material,
	const ITargetPlatform* TargetPlatform,
	FMaterialCompilationOutput& OutCompilationOutput,
	TMap<FString, FString>& OutShaderStringParameters,
	FShaderCompilerEnvironment& OutEnvironment,
	bool& bOutPrefetched,
	double& OutDeserializeSeconds)
{
	using namespace UE::DerivedData;

	OutDeserializeSeconds = 0.0;

	TOptional<FCacheRecord> Record;
	bOutPrefetched = TakePrefetchedTranslationLookup(KeyHash, Record) != EPrefetchedTranslationLookup::NotPrefetched;
	if (!bOutPrefetched)
	{
		FRequestOwner RequestOwner{ EPriority::Highest };
		FCacheGetRequest Request;
		Request.Name = GetMIRTranslationRequestName(Material);
		Request.Key = { GMaterialIRTranslationDDCBucket, KeyHash };
		Request.Policy = ECachePolicy::Default;

		GetCache().Get(
			{ Request },
			RequestOwner,
			[&Record](FCacheGetResponse&& Response)
			{
				if (Response.Status == EStatus::Ok)
				{
					Record.Emplace(MoveTemp(Response.Record));
				}
			});

		RequestOwner.Wait();
	}

	if (!Record.IsSet())
	{
		return false;
	}

	const double DeserializeStart = FPlatformTime::Seconds();
	const bool bDecoded = DecodeMIRTranslationRecord(Record.GetValue(), TargetPlatform, OutCompilationOutput, OutShaderStringParameters, OutEnvironment);
	OutDeserializeSeconds = FPlatformTime::Seconds() - DeserializeStart;
	return bDecoded;
}

void MaterialTranslation::PutMIRTranslationToDDC(
	const FIoHash& KeyHash,
	const FMaterial& Material,
	FMaterialCompilationOutput& CompilationOutput,
	TMap<FString, FString>& ShaderStringParameters,
	FShaderCompilerEnvironment& Environment)
{
	using namespace UE::DerivedData;

	FRequestOwner PushOwner{ EPriority::Normal };
	FCachePutRequest PutRequest{
		UE::FSharedString(GetMIRTranslationRequestName(Material)),
		BuildMIRTranslationRecord(FCacheKey{ GMaterialIRTranslationDDCBucket, KeyHash }, CompilationOutput, ShaderStringParameters, Environment),
		ECachePolicy::Default };
	GetCache().Put({ PutRequest }, PushOwner);
	PushOwner.KeepAlive();
}

#endif // WITH_EDITOR
