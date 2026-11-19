// Copyright Epic Games, Inc. All Rights Reserved.

#include "OnDemandPackageStoreBackend.h"

#include "Algo/Accumulate.h"
#include "Algo/Find.h"
#include "Async/Mutex.h"
#include "Async/SharedMutex.h"
#include "Async/UniqueLock.h"
#include "CoreGlobals.h"
#include "HAL/LowLevelMemTracker.h"
#include "IO/IoChunkId.h"
#include "IO/IoContainerHeader.h"
#include "IO/IoStoreOnDemand.h"
#include "IO/PackageId.h"
#include "Internationalization/PackageLocalizationManager.h"
#include "Logging/StructuredLog.h"
#include "Misc/PackagePath.h"
#include "OnDemandIoStore.h"
#include "OnDemandMisc.h"

#if !UE_BUILD_SHIPPING
#include "IO/OnDemandDevelopmentExtension.h"
#endif

#if WITH_IOSTORE_ONDEMAND_TESTS
#include "TestHarness.h"
#endif

namespace UE::IoStore
{

///////////////////////////////////////////////////////////////////////////////
class FOnDemandPackageStoreBackend final
	: public IOnDemandPackageStoreBackend
{
#if WITH_IOSTORE_ONDEMAND_TESTS
	friend struct FOnDemandPackageStoreBackendTestAccess;
#endif

	using FSoftPackageReferenceMap = TMap<FPackageId, const FFilePackageStoreEntrySoftReferences*>;

	struct FOnDemandPackageStoreEntry
	{
		int32 PackageEntryIndex	= INDEX_NONE;
		int32 ChunkEntryIndex	= INDEX_NONE;
	};

	using FSharedBackendContext = TSharedPtr<const FPackageStoreBackendContext>;
	using FEntryMap				= TMap<FPackageId, FOnDemandPackageStoreEntry>;
	using FRedirect				= TTuple<FName, FPackageId>;
	using FLocalizedMap			= TMap<FPackageId, FName>;
	using FRedirectMap			= TMap<FPackageId, FRedirect>;

	struct FContainer
	{
		FSharedOnDemandContainer	Container;
		FEntryMap					EntryMap;
		FLocalizedMap				LocalizedMap;
		FRedirectMap				RedirectMap;
		FSoftPackageReferenceMap	SoftRefs;
		FSoftPackageReferenceMap	RefOnlySoftRefs;
		/** Cached for lookups. Headers are mounted before GetMountedContainers returns their container. */
		bool						bReadInPlace = false;
#if WITH_EDITORONLY_DATA
		/** For an optional segment (.o) container, the index in Containers of its base container in the same mount. */
		int32						BaseContainerIndex = INDEX_NONE;
		bool						bIsOptionalSegment = false;
#endif // WITH_EDITORONLY_DATA
	};

public:
						FOnDemandPackageStoreBackend(TWeakPtr<FOnDemandIoStore> OnDemandIoStore);
						virtual ~FOnDemandPackageStoreBackend ();

	virtual void		NeedsUpdate() override;
	virtual void		OnMounted(TSharedRef<const FPackageStoreBackendContext> Context) override;
	virtual void		BeginRead() override;
	virtual void		EndRead() override;

	virtual bool		GetPackageRedirectInfo(
							FPackageId PackageId,
							FName& OutSourcePackageName,
							FPackageId& OutRedirectedToPackageId) override;

	virtual EPackageStoreEntryStatus GetPackageStoreEntry(
							FPackageId PackageId,
							FName PackageName,
							FPackageStoreEntry& OutPackageStoreEntry) override;
	virtual EPackageStoreEntryStatus GetPackageStoreEntryInternal(
							FPackageId PackageId,
							FPackageStoreEntry& OutPackageStoreEntry) override;
#if WITH_EDITORONLY_DATA
	virtual bool GetBasePackageStoreEntry(FPackageId PackageId, FPackageStoreEntry& OutBaseEntry) const override;
#endif // WITH_EDITORONLY_DATA
	virtual TConstArrayView<uint32> GetSoftReferences(FPackageId PackageId, TConstArrayView<FPackageId>& OutPackageIds) override;
#if !UE_BUILD_SHIPPING
	virtual FString GetContainerNameForPackage(FPackageId PackageId) const override;
#endif

private:
	bool				FindPackageEntry(
							const FPackageId& PackageId,
							FPackageStoreEntry& OutPackageStoreEntry,
							bool* bIsReferenced = nullptr) const;
	static bool			ContainsPackage(const FContainer& Container, const FPackageId& PackageId);
	void				UpdateLookupTables(const TArray<FSharedOnDemandContainer>& MountedContainers);
#if WITH_EDITORONLY_DATA
	/** Returns PackageId's entry in the base container that OptionalContainer is the optional segment of, if it has one. */
	const FFilePackageStoreEntry* FindBaseStoreEntry(const FContainer& OptionalContainer, const FPackageId& PackageId) const;
#endif // WITH_EDITORONLY_DATA

	TWeakPtr<FOnDemandIoStore>	OnDemandIoStore;
	TArray<FContainer>			Containers;
	UE::FSharedMutex			EntriesMutex;
	UE::FMutex					UpdateMutex;
	std::atomic<bool>			bNeedsUpdate{false};
};

///////////////////////////////////////////////////////////////////////////////
FOnDemandPackageStoreBackend::FOnDemandPackageStoreBackend(TWeakPtr<FOnDemandIoStore> OnDemandIoStore)
	: OnDemandIoStore(MoveTemp(OnDemandIoStore))
{
}

FOnDemandPackageStoreBackend::~FOnDemandPackageStoreBackend()
{
}

void FOnDemandPackageStoreBackend::NeedsUpdate()
{
	bNeedsUpdate.store(true, std::memory_order_relaxed);
}

void FOnDemandPackageStoreBackend::OnMounted(TSharedRef<const FPackageStoreBackendContext> Context)
{
}

void FOnDemandPackageStoreBackend::BeginRead()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandPackageStoreBackend::BeginRead);

	if (bNeedsUpdate.load(std::memory_order_relaxed))
	{
		TUniqueLock UpdateLock(UpdateMutex);
		if (bNeedsUpdate.load(std::memory_order_relaxed))
		{
			bNeedsUpdate.store(false, std::memory_order_relaxed);
			TArray<FSharedOnDemandContainer> MountedContainers;
			if (TSharedPtr<FOnDemandIoStore> Pinned = OnDemandIoStore.Pin(); Pinned.IsValid())
			{
				const EOnDemandContainerFlags Flags = IsPackageStreamingEnabled()
					? EOnDemandContainerFlags::StreamOnDemand | EOnDemandContainerFlags::InstallOnDemand
					: EOnDemandContainerFlags::InstallOnDemand;
				MountedContainers = Pinned->GetMountedContainers(Flags);
			}

			TUniqueLock Lock(EntriesMutex);
			UpdateLookupTables(MountedContainers);
		}
	}

	EntriesMutex.LockShared();
}

void FOnDemandPackageStoreBackend::EndRead()
{
	EntriesMutex.UnlockShared();
}

EPackageStoreEntryStatus FOnDemandPackageStoreBackend::GetPackageStoreEntry(
	FPackageId PackageId,
	FName PackageName,
	FPackageStoreEntry& OutPackageStoreEntry)
{
	using namespace UE::Serialization;

	bool bIsReferenced = false;
	if (FindPackageEntry(PackageId, OutPackageStoreEntry, &bIsReferenced) == false)
	{
		return EPackageStoreEntryStatus::Missing;
	}

	if (bIsReferenced || EnumHasAnyFlags(OutPackageStoreEntry.Flags, EPackageStoreEntryRuntimeFlags::ReferenceOnly)
		|| IsPackageStreamingEnabled())
	{
		return EPackageStoreEntryStatus::Ok;
	}

	// An on-demand package is found but not referenced -> NotInstalled (surfaces as
	// StreamableManager::AsyncLoadNotInstalled). This gates on the pin, not on whether
	// the bytes are resident in the install cache. For why a resident/just-installed
	// package can still land here, and how this relates to a request's download context,
	// see OnDemandReferenceModel.md in this directory.
	EPackageStoreEntryStatus EntryStatus = EPackageStoreEntryStatus::NotInstalled;
#if !UE_BUILD_SHIPPING
	if (TSharedPtr<FOnDemandIoStore> Pinned = OnDemandIoStore.Pin(); Pinned.IsValid())
	{
		if (IOnDemandDevelopmentExtension* Ext = Pinned->TryGetDevelopmentExtension())
		{
			if (PackageName.IsNone())
			{
				TUtf8StringBuilder<128> Filename;
				TStringBuilder<128> Sb;

				if (FStringView PackageNameView =
					TryConvertChunkIdToPackageName(CreatePackageDataChunkId(PackageId), Filename, Sb);
					PackageNameView.IsEmpty() == false)
				{
					PackageName = FName(PackageNameView);
				}
			}

			if (EPackageStoreEntryStatus Override = Ext->GetUnreferencedPackageStoreEntryStatus(
				PackageName,
				PackageId,
				OutPackageStoreEntry,
				IsDevModeEnabled()); Override == EPackageStoreEntryStatus::Missing)
			{
				EntryStatus = Override;
			}
		}
	}
#endif
	return EntryStatus;
}

EPackageStoreEntryStatus FOnDemandPackageStoreBackend::GetPackageStoreEntryInternal(
	FPackageId PackageId,
	FPackageStoreEntry& OutPackageStoreEntry)
{
	if (FindPackageEntry(PackageId, OutPackageStoreEntry))
	{
		return EPackageStoreEntryStatus::Ok;
	}

	return EPackageStoreEntryStatus::Missing;
}

bool FOnDemandPackageStoreBackend::GetPackageRedirectInfo(
	FPackageId PackageId,
	FName& OutSourcePackageName,
	FPackageId& OutRedirectedToPackageId)
{
	for (const FContainer& Container : Containers)
	{
		if (const FRedirect* Redirect = Container.RedirectMap.Find(PackageId))
		{
			OutSourcePackageName		= Redirect->Key;
			OutRedirectedToPackageId	= Redirect->Value;
			return true;
		}

		if (const FName* SourcePkgName = Container.LocalizedMap.Find(PackageId))
		{
			const FName LocalizedPkgName = FPackageLocalizationManager::Get().FindLocalizedPackageName(*SourcePkgName);
			if (LocalizedPkgName.IsNone() == false)
			{
				const FPackageId LocalizedPkgId = FPackageId::FromName(LocalizedPkgName);
				if (ContainsPackage(Container, LocalizedPkgId))
				{
					OutSourcePackageName		= *SourcePkgName;
					OutRedirectedToPackageId	= LocalizedPkgId;
					return true;
				}
			}
		}
	}

	return false;
}

static void GetImportsAndShaderMapHashes(const FOnDemandContainer& Container, int32 PackageIndex, FPackageStoreEntry& OutPackageStoreEntry)
{
	const FFilePackageStoreEntry& PackageStoreEntry = Container.ContainerHeader.StoreEntries[PackageIndex];

	OutPackageStoreEntry.ImportedPackageIds =
		MakeArrayView(PackageStoreEntry.ImportedPackages.Data(), PackageStoreEntry.ImportedPackages.Num());
	OutPackageStoreEntry.ShaderMapHashes =
		MakeArrayView(PackageStoreEntry.ShaderMapHashes.Data(), PackageStoreEntry.ShaderMapHashes.Num());
}

#if WITH_EDITORONLY_DATA
bool FOnDemandPackageStoreBackend::GetBasePackageStoreEntry(FPackageId PackageId, FPackageStoreEntry& OutBaseEntry) const
{
	// Same container FindPackageEntry would answer from
	const FContainer* AnsweringContainer = Algo::FindByPredicate(Containers, [&PackageId](const FContainer& Container)
		{
			return ContainsPackage(Container, PackageId) || Container.RefOnlySoftRefs.Contains(PackageId);
		});
	if (AnsweringContainer == nullptr || !AnsweringContainer->bIsOptionalSegment)
	{
		return false;
	}

	const FFilePackageStoreEntry* BaseStoreEntry = FindBaseStoreEntry(*AnsweringContainer, PackageId);
	if (BaseStoreEntry == nullptr)
	{
		return false;
	}

	OutBaseEntry.ImportedPackageIds = MakeArrayView(BaseStoreEntry->ImportedPackages.Data(), BaseStoreEntry->ImportedPackages.Num());
	OutBaseEntry.ShaderMapHashes = MakeArrayView(BaseStoreEntry->ShaderMapHashes.Data(), BaseStoreEntry->ShaderMapHashes.Num());
	return true;
}

const FFilePackageStoreEntry* FOnDemandPackageStoreBackend::FindBaseStoreEntry(const FContainer& OptionalContainer, const FPackageId& PackageId) const
{
	if (OptionalContainer.BaseContainerIndex == INDEX_NONE)
	{
		return nullptr;
	}

	const FContainer& BaseContainer = Containers[OptionalContainer.BaseContainerIndex];
	const FOnDemandContainer& BaseOnDemandContainer = *BaseContainer.Container;
	int32 PackageEntryIndex = INDEX_NONE;
	if (BaseContainer.bReadInPlace)
	{
		PackageEntryIndex = BaseOnDemandContainer.PackageLookup.FindPackageIndex(BaseOnDemandContainer.ContainerHeader, PackageId);
	}
	else if (const FOnDemandPackageStoreEntry* PackageEntry = BaseContainer.EntryMap.Find(PackageId))
	{
		PackageEntryIndex = PackageEntry->PackageEntryIndex;
	}

	if (PackageEntryIndex == INDEX_NONE)
	{
		return nullptr;
	}

	return &BaseOnDemandContainer.ContainerHeader.StoreEntries[PackageEntryIndex];
}
#endif // WITH_EDITORONLY_DATA

TConstArrayView<uint32> FOnDemandPackageStoreBackend::GetSoftReferences(FPackageId PackageId, TConstArrayView<FPackageId>& OutPackageIds) 
{
	for (const FContainer& Container : Containers)
	{
		const FOnDemandContainer& OnDemandContainer = *Container.Container;
		const FIoContainerHeaderView& ContainerHeader = OnDemandContainer.ContainerHeader;
		if (Container.bReadInPlace)
		{
			if (const int32 PackageIndex = OnDemandContainer.PackageLookup.FindPackageIndex(ContainerHeader, PackageId);
				PackageIndex != INDEX_NONE && ContainerHeader.SoftReferences.IsEmpty() == false)
			{
				const FFilePackageStoreEntrySoftReferences& SoftRefs = ContainerHeader.SoftReferences[PackageIndex];
				if (SoftRefs.Indices.Num() > 0)
				{
					OutPackageIds = ContainerHeader.SoftPackageIds;
					return TConstArrayView<uint32>(SoftRefs.Indices.Data(), SoftRefs.Indices.Num());
				}
			}
		}
		else if (const FFilePackageStoreEntrySoftReferences* SoftRefs = Container.SoftRefs.FindRef(PackageId))
		{
			OutPackageIds = ContainerHeader.SoftPackageIds;
			return TConstArrayView<uint32>(SoftRefs->Indices.Data(), SoftRefs->Indices.Num());
		}

		if (const FFilePackageStoreEntrySoftReferences* SoftRefs = Container.RefOnlySoftRefs.FindRef(PackageId))
		{
			OutPackageIds = ContainerHeader.RefOnlyPackages.SoftPackageIds;
			return TConstArrayView<uint32>(SoftRefs->Indices.Data(), SoftRefs->Indices.Num());
		}
	}
	return TConstArrayView<uint32>();
}

#if !UE_BUILD_SHIPPING
FString FOnDemandPackageStoreBackend::GetContainerNameForPackage(FPackageId PackageId) const
{
	for (const FContainer& Container : Containers)
	{
		if (ContainsPackage(Container, PackageId) || Container.RefOnlySoftRefs.Contains(PackageId))
		{
			return Container.Container->Name();
		}
	}

	return FString();
}
#endif

bool FOnDemandPackageStoreBackend::ContainsPackage(const FContainer& Container, const FPackageId& PackageId)
{
	const FOnDemandContainer& OnDemandContainer = *Container.Container;
	return Container.bReadInPlace
		? OnDemandContainer.PackageLookup.FindPackageIndex(OnDemandContainer.ContainerHeader, PackageId) != INDEX_NONE
		: Container.EntryMap.Contains(PackageId);
}

bool FOnDemandPackageStoreBackend::FindPackageEntry(
	const FPackageId& PackageId,
	FPackageStoreEntry& OutPackageStoreEntry,
	bool* bIsReferenced) const
{
	for (const FContainer& Container : Containers)
	{
		const FOnDemandContainer& OnDemandContainer = *Container.Container;
		int32 PackageEntryIndex = INDEX_NONE;
		int32 ChunkEntryIndex = INDEX_NONE;
		if (Container.bReadInPlace)
		{
			PackageEntryIndex = OnDemandContainer.PackageLookup.FindPackageIndex(OnDemandContainer.ContainerHeader, PackageId);
		}
		else if (const FOnDemandPackageStoreEntry* PackageEntry = Container.EntryMap.Find(PackageId))
		{
			PackageEntryIndex = PackageEntry->PackageEntryIndex;
			ChunkEntryIndex = PackageEntry->ChunkEntryIndex;
		}

		if (PackageEntryIndex == INDEX_NONE)
		{
			if (Container.RefOnlySoftRefs.Contains(PackageId))
			{
				OutPackageStoreEntry.Flags = UE::Serialization::EPackageStoreEntryRuntimeFlags::ReferenceOnly;
				return true;
			}
			continue;
		}

		GetImportsAndShaderMapHashes(OnDemandContainer, PackageEntryIndex, OutPackageStoreEntry);

#if WITH_EDITORONLY_DATA
		// An optional segment entry carries no shader maps; the same package's entry in its base container does
		if (Container.bIsOptionalSegment && OutPackageStoreEntry.ShaderMapHashes.IsEmpty())
		{
			if (const FFilePackageStoreEntry* BaseStoreEntry = FindBaseStoreEntry(Container, PackageId))
			{
				OutPackageStoreEntry.ShaderMapHashes =
					MakeArrayView(BaseStoreEntry->ShaderMapHashes.Data(), BaseStoreEntry->ShaderMapHashes.Num());
			}
		}
#endif // WITH_EDITORONLY_DATA

		if (bIsReferenced != nullptr)
		{
			if (ChunkEntryIndex == INDEX_NONE)
			{
				ChunkEntryIndex = Container.bReadInPlace
					? OnDemandContainer.PackageLookup.FindPackageChunkIndex(PackageEntryIndex, PackageId, OnDemandContainer.ChunkIds)
					: OnDemandContainer.FindChunkEntryIndex(CreatePackageDataChunkId(PackageId));
				ensure(ChunkEntryIndex != INDEX_NONE);
			}
			*bIsReferenced = ChunkEntryIndex != INDEX_NONE && OnDemandContainer.IsReferenced(ChunkEntryIndex);
		}

		return true;
	}
	
	return false;
}

void FOnDemandPackageStoreBackend::UpdateLookupTables(const TArray<FSharedOnDemandContainer>& MountedContainers)
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/OnDemandIoStore/PackageStore"));
	check(EntriesMutex.IsLocked());
	Containers.Empty(MountedContainers.Num());

	for (int32 ContainerIdx = 0; const FSharedOnDemandContainer& MountedContainer : MountedContainers)
	{
		FContainer& Container			= Containers.AddDefaulted_GetRef();
		Container.Container				= MountedContainer;
#if WITH_EDITORONLY_DATA
		Container.bIsOptionalSegment	= IsOptionalSegmentContainer(*MountedContainer);
#endif // WITH_EDITORONLY_DATA
		FEntryMap& EntryMap				= Container.EntryMap;
		const FIoContainerHeaderView& Hdr	= MountedContainer->ContainerHeader;
		Container.bReadInPlace			= MountedContainer->ContainerHeaderStorage.GetStorageType() == EIoContainerHeaderStorageType::InPlace;
	
		if (Container.bReadInPlace == false)
		{
			EntryMap.Reserve(Hdr.PackageIds.Num());

			const TConstArrayView<FFilePackageStoreEntry> Entries = Hdr.StoreEntries;
			const TConstArrayView<FFilePackageStoreEntrySoftReferences> AllSoftReferences = Hdr.SoftReferences;
			if (AllSoftReferences.IsEmpty() == false)
			{
				Container.SoftRefs.Reserve(Hdr.PackageIds.Num());
			}

			const TConstArrayView<EIoContainerHeaderPatchFlags> PatchFlags = MountedContainer->PackagePatchFlags;
			const bool bHasPatchFlags = PatchFlags.Num() == Hdr.PackageIds.Num();
			for (int32 EntryIdx = 0; const FFilePackageStoreEntry& Entry : Entries)
			{
				if (bHasPatchFlags && EnumHasAnyFlags(PatchFlags[EntryIdx], EIoContainerHeaderPatchFlags::Deleted))
				{
					UE_LOGF(LogIoStoreOnDemand, VeryVerbose, "Skipping deleted package 0x%llX in patched container '%ls'",
						Hdr.PackageIds[EntryIdx].Value(), *MountedContainer->Name());
					++EntryIdx;
					continue;
				}

				const FPackageId PkgId = Hdr.PackageIds[EntryIdx];
				const FIoChunkId PkgChunkId = CreatePackageDataChunkId(PkgId);
				const int32 PkgChunkIdx = MountedContainer->FindChunkEntryIndex(PkgChunkId);
				check(PkgChunkIdx != INDEX_NONE);

				EntryMap.Add(PkgId, FOnDemandPackageStoreEntry
				{
					.PackageEntryIndex	= EntryIdx,
					.ChunkEntryIndex	= PkgChunkIdx
				});

				if (AllSoftReferences.IsEmpty() == false)
				{
					const FFilePackageStoreEntrySoftReferences& SoftRefs = AllSoftReferences[EntryIdx];
					if (SoftRefs.Indices.Num() > 0)
					{
						Container.SoftRefs.Add(PkgId, &SoftRefs);
					}
				}
				++EntryIdx;
			}
			EntryMap.Shrink();
			Container.SoftRefs.Shrink();
		}

		// Reference-only packages are registered even if their soft references weren't loaded
		const FIoContainerHeaderRefOnlyView& RefOnlyPackages = Hdr.RefOnlyPackages;
		Container.RefOnlySoftRefs.Reserve(RefOnlyPackages.PackageIds.Num());
		for (int32 EntryIdx = 0; EntryIdx < RefOnlyPackages.PackageIds.Num(); ++EntryIdx)
		{
			const FFilePackageStoreEntrySoftReferences* SoftRefs = RefOnlyPackages.SoftReferences.IsEmpty()
				? nullptr
				: &RefOnlyPackages.SoftReferences[EntryIdx];
			Container.RefOnlySoftRefs.Add(RefOnlyPackages.PackageIds[EntryIdx], SoftRefs);
		}

		FLocalizedMap& LocalizedMap = Container.LocalizedMap;
		for (const FIoContainerHeaderLocalizedPackage& Localized : Hdr.LocalizedPackages)
		{
			FName& SourcePackageName = LocalizedMap.FindOrAdd(Localized.SourcePackageId);
			if (SourcePackageName.IsNone())
			{
				FDisplayNameEntryId NameEntry = Hdr.RedirectsNameMap[Localized.SourcePackageName.GetIndex()];
				SourcePackageName = NameEntry.ToName(Localized.SourcePackageName.GetNumber());
			}
		}
		LocalizedMap.Shrink();

		FRedirectMap& RedirectMap = Container.RedirectMap;
		for (const FIoContainerHeaderPackageRedirect& Redirect : Hdr.PackageRedirects)
		{
			FRedirect& RedirectEntry = RedirectMap.FindOrAdd(Redirect.SourcePackageId);
			FName& SourcePackageName = RedirectEntry.Key;
			if (SourcePackageName.IsNone())
			{
				FDisplayNameEntryId NameEntry = Hdr.RedirectsNameMap[Redirect.SourcePackageName.GetIndex()];
				SourcePackageName = NameEntry.ToName(Redirect.SourcePackageName.GetNumber());
				RedirectEntry.Value = Redirect.TargetPackageId;
			}
		}
		RedirectMap.Shrink();

		++ContainerIdx;
	}

#if WITH_EDITORONLY_DATA
	// Pair each optional segment container with its base once here, since package lookups need the base on every call
	const FStringView OptionalSegmentModifier = FPackagePath::GetOptionalSegmentExtensionModifier();
	TMap<TPair<FString, FString>, int32> BaseContainerIndexByMountAndName;
	for (int32 ContainerIndex = 0; ContainerIndex < Containers.Num(); ++ContainerIndex)
	{
		const FContainer& Container = Containers[ContainerIndex];
		if (!Container.bIsOptionalSegment)
		{
			BaseContainerIndexByMountAndName.Add({ Container.Container->MountId, Container.Container->Name() }, ContainerIndex);
		}
	}

	for (FContainer& Container : Containers)
	{
		if (Container.bIsOptionalSegment)
		{
			const FString BaseName = Container.Container->Name().LeftChop(OptionalSegmentModifier.Len());
			if (const int32* BaseContainerIndex = BaseContainerIndexByMountAndName.Find({ Container.Container->MountId, BaseName }))
			{
				Container.BaseContainerIndex = *BaseContainerIndex;
			}
		}
	}
#endif // WITH_EDITORONLY_DATA
}

#if WITH_IOSTORE_ONDEMAND_TESTS

struct FOnDemandPackageStoreBackendTestAccess
{
	static void UpdateLookupTables(FOnDemandPackageStoreBackend& Backend, const TArray<FSharedOnDemandContainer>& MountedContainers)
	{
		TUniqueLock Lock(Backend.EntriesMutex);
		Backend.UpdateLookupTables(MountedContainers);
	}
};

TEST_CASE("IoStore::OnDemand::PackageStoreBackend::RefOnlyPackages", "[IoStoreOnDemand]")
{
	using namespace UE::Serialization;

	const FPackageId PackageId	= FPackageId::FromValue(10);
	const FPackageId RefOnlyId	= FPackageId::FromValue(20);
	const FPackageId SoftRefId	= FPackageId::FromValue(30);
	const FPackageId UnknownId	= FPackageId::FromValue(40);

	// Self-relative {uint32 Num, uint32 Offset} view followed by its single index
	const uint32 SoftReferenceList[] = { 1, uint32(2 * sizeof(uint32)), 0 };
	const TArray<uint8> SoftPackageIndices(reinterpret_cast<const uint8*>(SoftReferenceList), sizeof(SoftReferenceList));

	auto MakeHeader = [&PackageId, &RefOnlyId, &SoftRefId, &SoftPackageIndices](bool bWithSoftReferences)
	{
		FIoContainerHeader Header;
		Header.PackageIds = { PackageId };
		Header.StoreEntries.SetNumZeroed(sizeof(FFilePackageStoreEntry));
		Header.RefOnlyPackages.PackageIds = { RefOnlyId };
		if (bWithSoftReferences)
		{
			Header.SoftPackageReferences.bContainsSoftPackageReferences = true;
			Header.SoftPackageReferences.PackageIds = { SoftRefId };
			Header.SoftPackageReferences.PackageIndices = SoftPackageIndices;
			Header.RefOnlyPackages.SoftPackageReferences.PackageIds = { SoftRefId };
			Header.RefOnlyPackages.SoftPackageReferences.PackageIndices = SoftPackageIndices;
		}
		return Header;
	};

	const TArray<FIoChunkId>			ChunkIds		= { CreatePackageDataChunkId(PackageId) };
	const TArray<FOnDemandChunkEntry>	ChunkEntries	= { FOnDemandChunkEntry() };

	auto MakeContainer = [&ChunkIds, &ChunkEntries](FIoContainerHeader&& Header)
	{
		FSharedOnDemandContainer Container = MakeShared<FOnDemandContainer>();
		Container->ChunkIds		= ChunkIds;
		Container->ChunkEntries	= ChunkEntries;
		Container->Flags		= EOnDemandContainerFlags::Mounted | EOnDemandContainerFlags::InstallOnDemand;
		Container->ChunkReferences.Init(ChunkIds.Num());
		Container->ContainerHeader = Header.AsView();
		Container->ContainerHeaderStorage = FIoContainerHeaderStorage(MoveTemp(Header));
		return Container;
	};

	FOnDemandPackageStoreBackend Backend{TWeakPtr<FOnDemandIoStore>()};
	FPackageStoreEntry Entry;
	TConstArrayView<FPackageId> SoftPackageIds;

	SECTION("Reference-only packages are found with their soft references")
	{
		FOnDemandPackageStoreBackendTestAccess::UpdateLookupTables(Backend, { MakeContainer(MakeHeader(true)) });

		CHECK(Backend.GetPackageStoreEntryInternal(RefOnlyId, Entry) == EPackageStoreEntryStatus::Ok);
		CHECK(EnumHasAnyFlags(Entry.Flags, EPackageStoreEntryRuntimeFlags::ReferenceOnly));
		CHECK(Backend.GetPackageStoreEntry(RefOnlyId, NAME_None, Entry) == EPackageStoreEntryStatus::Ok);

		const TConstArrayView<uint32> RefOnlySoftReferences = Backend.GetSoftReferences(RefOnlyId, SoftPackageIds);
		REQUIRE(RefOnlySoftReferences.Num() == 1);
		REQUIRE(RefOnlySoftReferences[0] < uint32(SoftPackageIds.Num()));
		CHECK(SoftPackageIds[RefOnlySoftReferences[0]] == SoftRefId);

		const TConstArrayView<uint32> PackageSoftReferences = Backend.GetSoftReferences(PackageId, SoftPackageIds);
		REQUIRE(PackageSoftReferences.Num() == 1);
		REQUIRE(PackageSoftReferences[0] < uint32(SoftPackageIds.Num()));
		CHECK(SoftPackageIds[PackageSoftReferences[0]] == SoftRefId);

		CHECK(Backend.GetPackageStoreEntryInternal(UnknownId, Entry) == EPackageStoreEntryStatus::Missing);
	}

	SECTION("Reference-only packages are registered without soft references")
	{
		FOnDemandPackageStoreBackendTestAccess::UpdateLookupTables(Backend, { MakeContainer(MakeHeader(false)) });

		CHECK(Backend.GetPackageStoreEntryInternal(RefOnlyId, Entry) == EPackageStoreEntryStatus::Ok);
		CHECK(EnumHasAnyFlags(Entry.Flags, EPackageStoreEntryRuntimeFlags::ReferenceOnly));
		CHECK(Backend.GetSoftReferences(RefOnlyId, SoftPackageIds).IsEmpty());
	}

	SECTION("Deleted packages of a patched container are skipped")
	{
		FSharedOnDemandContainer Container = MakeContainer(MakeHeader(true));
		Container->PackagePatchFlags = { EIoContainerHeaderPatchFlags::Deleted };
		FOnDemandPackageStoreBackendTestAccess::UpdateLookupTables(Backend, { Container });

		CHECK(Backend.GetPackageStoreEntryInternal(PackageId, Entry) == EPackageStoreEntryStatus::Missing);
		CHECK(Backend.GetPackageStoreEntryInternal(RefOnlyId, Entry) == EPackageStoreEntryStatus::Ok);
	}
}

#endif // WITH_IOSTORE_ONDEMAND_TESTS

///////////////////////////////////////////////////////////////////////////////
TSharedPtr<IOnDemandPackageStoreBackend> MakeOnDemandPackageStoreBackend(TWeakPtr<FOnDemandIoStore> OnDemandIoStore)
{
	return MakeShared<FOnDemandPackageStoreBackend>(MoveTemp(OnDemandIoStore));
}

} // UE::IoStore
