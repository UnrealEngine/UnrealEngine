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
/**
 * Implements the reference-only part of on-demand containers.  On its own, it serves a dependency walk that has no
 * install cache (see MakeOnDemandReferenceOnlyPackageStore).  Subclass FOnDemandPackageStoreBackend adds support for
 * "real" packages.
 */
class FOnDemandReferenceOnlyPackageStore
	: public IOnDemandPackageStoreBackend
{
public:
	FOnDemandReferenceOnlyPackageStore() = default;
	explicit FOnDemandReferenceOnlyPackageStore(TArray<FSharedOnDemandContainer> Containers)
	{
		SetReferenceOnlyPackages(MoveTemp(Containers));
	}

	virtual void NeedsUpdate() override {}
	virtual void OnMounted(TSharedRef<const FPackageStoreBackendContext> Context) override {}
	virtual void BeginRead() override {}
	virtual void EndRead() override {}

	virtual bool GetPackageRedirectInfo(
		FPackageId PackageId,
		FName& OutSourcePackageName,
		FPackageId& OutRedirectedToPackageId) override
	{
		return false;
	}

	virtual EPackageStoreEntryStatus GetPackageStoreEntry(
		FPackageId PackageId,
		FName PackageName,
		FPackageStoreEntry& OutPackageStoreEntry) override
	{
		return GetPackageStoreEntryInternal(PackageId, OutPackageStoreEntry);
	}

	virtual EPackageStoreEntryStatus GetPackageStoreEntryInternal(
		FPackageId PackageId,
		FPackageStoreEntry& OutPackageStoreEntry) override
	{
		return FindReferenceOnlyEntry(PackageId, OutPackageStoreEntry)
			? EPackageStoreEntryStatus::Ok
			: EPackageStoreEntryStatus::Missing;
	}

#if WITH_EDITORONLY_DATA
	virtual bool GetBasePackageStoreEntry(FPackageId PackageId, FPackageStoreEntry& OutBaseEntry) const override
	{
		return false;
	}
#endif // WITH_EDITORONLY_DATA

	virtual TConstArrayView<uint32> GetSoftReferences(FPackageId PackageId, TConstArrayView<FPackageId>& OutPackageIds) override
	{
		return FindReferenceOnlySoftReferences(PackageId, OutPackageIds);
	}

	/** A reference-only package has no package chunk, so this store has no entries for any container */
	virtual TOptional<bool> IsPackageInContainer(const FOnDemandContainer& Container, FPackageId PackageId) const override
	{
		return {};
	}

#if !UE_BUILD_SHIPPING
	virtual FString GetContainerNameForPackage(FPackageId PackageId) const override
	{
		const FReferenceOnlyPackage* Package = ReferenceOnlyPackages.Find(PackageId);
		return Package != nullptr ? Package->Container->Name() : FString();
	}
#endif

protected:
	/**
	 * Replaces the reference-only packages with those Containers declare. They are registered even if their soft
	 * references were not loaded, and the first container to declare an ID answers for it.
	 */
	void SetReferenceOnlyPackages(TArray<FSharedOnDemandContainer> Containers);
	bool FindReferenceOnlyEntry(FPackageId PackageId, FPackageStoreEntry& OutPackageStoreEntry) const;
	TConstArrayView<uint32> FindReferenceOnlySoftReferences(FPackageId PackageId, TConstArrayView<FPackageId>& OutPackageIds) const;

private:
	struct FReferenceOnlyPackage
	{
		const FOnDemandContainer* Container = nullptr;
		/** Null if the container's soft references were not loaded */
		const FFilePackageStoreEntrySoftReferences* SoftReferences = nullptr;
	};

	/** ReferenceOnlyPackages has pointers into these containers, pin them. */
	TArray<FSharedOnDemandContainer> ReferenceOnlyContainers;
	TMap<FPackageId, FReferenceOnlyPackage> ReferenceOnlyPackages;
};

void FOnDemandReferenceOnlyPackageStore::SetReferenceOnlyPackages(TArray<FSharedOnDemandContainer> Containers)
{
	ReferenceOnlyContainers = MoveTemp(Containers);
	ReferenceOnlyPackages.Reset();

	for (const FSharedOnDemandContainer& Container : ReferenceOnlyContainers)
	{
		const FIoContainerHeaderRefOnlyView& RefOnlyPackages = Container->ContainerHeader.RefOnlyPackages;
		for (int32 Index = 0; Index < RefOnlyPackages.PackageIds.Num(); ++Index)
		{
			ReferenceOnlyPackages.FindOrAdd(RefOnlyPackages.PackageIds[Index], FReferenceOnlyPackage
			{
				.Container = Container.Get(),
				.SoftReferences = RefOnlyPackages.SoftReferences.IsEmpty()
					? nullptr
					: &RefOnlyPackages.SoftReferences[Index]
			});
		}
	}
	ReferenceOnlyPackages.Shrink();
}

bool FOnDemandReferenceOnlyPackageStore::FindReferenceOnlyEntry(FPackageId PackageId, FPackageStoreEntry& OutPackageStoreEntry) const
{
	if (ReferenceOnlyPackages.Contains(PackageId))
	{
		OutPackageStoreEntry.Flags = UE::Serialization::EPackageStoreEntryRuntimeFlags::ReferenceOnly;
		return true;
	}
	return false;
}

TConstArrayView<uint32> FOnDemandReferenceOnlyPackageStore::FindReferenceOnlySoftReferences(FPackageId PackageId, TConstArrayView<FPackageId>& OutPackageIds) const
{
	const FReferenceOnlyPackage* Package = ReferenceOnlyPackages.Find(PackageId);
	if (Package == nullptr || Package->SoftReferences == nullptr)
	{
		return TConstArrayView<uint32>();
	}

	OutPackageIds = Package->Container->ContainerHeader.RefOnlyPackages.SoftPackageIds;
	return TConstArrayView<uint32>(Package->SoftReferences->Indices.Data(), Package->SoftReferences->Indices.Num());
}

///////////////////////////////////////////////////////////////////////////////
class FOnDemandPackageStoreBackend final
	: public FOnDemandReferenceOnlyPackageStore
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
	virtual TOptional<bool> IsPackageInContainer(const FOnDemandContainer& Container, FPackageId PackageId) const override;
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

	TWeakPtr<FOnDemandIoStore>						OnDemandIoStore;
	TArray<FContainer>								Containers;
#if WITH_EDITOR
	/** Manual optional segment entry of each package, from the first optional segment (.o) container that has one, like the file package store. */
	TMap<FPackageId, const FFilePackageStoreEntry*>	OptionalSegmentEntries;
#endif // WITH_EDITOR

	TMap<const FOnDemandContainer*, int32>			ContainerIndices;
	UE::FSharedMutex								EntriesMutex;
	UE::FMutex										UpdateMutex;
	std::atomic<bool>								bNeedsUpdate{ false };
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
#if WITH_EDITOR
				// The package store asks the next backend with the same entry, and a backend sets these only when it has a segment
				OutPackageStoreEntry.OptionalSegmentImportedPackageIds = TConstArrayView<FPackageId>();
				OutPackageStoreEntry.bHasOptionalSegment = false;
#endif // WITH_EDITOR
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
	// Same container FindPackageEntry would answer from; a reference-only package has no base entry
	const FContainer* AnsweringContainer = Algo::FindByPredicate(Containers, [&PackageId](const FContainer& Container)
		{
			return ContainsPackage(Container, PackageId);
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
	}
	return FindReferenceOnlySoftReferences(PackageId, OutPackageIds);
}

#if !UE_BUILD_SHIPPING
FString FOnDemandPackageStoreBackend::GetContainerNameForPackage(FPackageId PackageId) const
{
	for (const FContainer& Container : Containers)
	{
		if (ContainsPackage(Container, PackageId))
		{
			return Container.Container->Name();
		}
	}

	return FOnDemandReferenceOnlyPackageStore::GetContainerNameForPackage(PackageId);
}
#endif

bool FOnDemandPackageStoreBackend::ContainsPackage(const FContainer& Container, const FPackageId& PackageId)
{
	const FOnDemandContainer& OnDemandContainer = *Container.Container;
	return Container.bReadInPlace
		? OnDemandContainer.PackageLookup.FindPackageIndex(OnDemandContainer.ContainerHeader, PackageId) != INDEX_NONE
		: Container.EntryMap.Contains(PackageId);
}

TOptional<bool> FOnDemandPackageStoreBackend::IsPackageInContainer(const FOnDemandContainer& OnDemandContainer, FPackageId PackageId) const
{
	const int32* ContainerIndex = ContainerIndices.Find(&OnDemandContainer);
	if (ContainerIndex == nullptr)
	{
		return {};
	}

	// A container without a header has no entries here, but can still have package chunks
	const FContainer& Container = Containers[*ContainerIndex];
	const FIoContainerHeaderView& ContainerHeader = OnDemandContainer.ContainerHeader;
	if (ContainerHeader.PackageIds.IsEmpty())
	{
		return {};
	}

	if (Container.bReadInPlace)
	{
		// The header hash does not cover the chunk IDs, so the package chunk is looked up too
		const int32 PackageIndex = OnDemandContainer.PackageLookup.FindPackageIndex(ContainerHeader, PackageId);
		return PackageIndex != INDEX_NONE
			&& OnDemandContainer.PackageLookup.FindPackageChunkIndex(PackageIndex, PackageId, OnDemandContainer.ChunkIds) != INDEX_NONE;
	}
	else
	{
		// UpdateLookupTables requires a package chunk for every package in EntryMap. DeserializeContainerHeader marks the
		// packages of a patched container without a package chunk as deleted, and those are not in EntryMap.
		return Container.EntryMap.Contains(PackageId);
	}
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

#if WITH_EDITOR
		// The loader reads a manual optional segment as a second export bundle of the package, so it has to be told about it
		if (const FFilePackageStoreEntry* OptionalSegmentEntry = OptionalSegmentEntries.FindRef(PackageId))
		{
			OutPackageStoreEntry.OptionalSegmentImportedPackageIds =
				MakeArrayView(OptionalSegmentEntry->ImportedPackages.Data(), OptionalSegmentEntry->ImportedPackages.Num());
			OutPackageStoreEntry.bHasOptionalSegment = true;
		}
#endif // WITH_EDITOR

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

	return FindReferenceOnlyEntry(PackageId, OutPackageStoreEntry);
}

void FOnDemandPackageStoreBackend::UpdateLookupTables(const TArray<FSharedOnDemandContainer>& MountedContainers)
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/OnDemandIoStore/PackageStore"));
	check(EntriesMutex.IsLocked());
	SetReferenceOnlyPackages(MountedContainers);
	Containers.Empty(MountedContainers.Num());
	ContainerIndices.Empty(MountedContainers.Num());

	for (int32 ContainerIdx = 0; const FSharedOnDemandContainer& MountedContainer : MountedContainers)
	{
		ContainerIndices.Add(MountedContainer.Get(), Containers.Num());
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

#if WITH_EDITOR
	OptionalSegmentEntries.Reset();
	for (const FContainer& Container : Containers)
	{
		const FIoContainerHeaderView& ContainerHeader = Container.Container->ContainerHeader;
		for (int32 EntryIndex = 0; EntryIndex < ContainerHeader.OptionalSegmentPackageIds.Num(); ++EntryIndex)
		{
			OptionalSegmentEntries.FindOrAdd(ContainerHeader.OptionalSegmentPackageIds[EntryIndex], &ContainerHeader.OptionalSegmentStoreEntries[EntryIndex]);
		}
	}
	OptionalSegmentEntries.Shrink();
#endif // WITH_EDITOR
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

	SECTION("A reference-only store answers for the reference-only packages alone")
	{
		TArray<FSharedOnDemandContainer> StoreContainers = { MakeContainer(MakeHeader(true)) };
		FOnDemandReferenceOnlyPackageStore Store(MoveTemp(StoreContainers));

		CHECK(Store.GetPackageStoreEntryInternal(RefOnlyId, Entry) == EPackageStoreEntryStatus::Ok);
		CHECK(EnumHasAnyFlags(Entry.Flags, EPackageStoreEntryRuntimeFlags::ReferenceOnly));

		const TConstArrayView<uint32> RefOnlySoftReferences = Store.GetSoftReferences(RefOnlyId, SoftPackageIds);
		REQUIRE(RefOnlySoftReferences.Num() == 1);
		REQUIRE(RefOnlySoftReferences[0] < uint32(SoftPackageIds.Num()));
		CHECK(SoftPackageIds[RefOnlySoftReferences[0]] == SoftRefId);

		CHECK(Store.GetPackageStoreEntryInternal(PackageId, Entry) == EPackageStoreEntryStatus::Missing);
		CHECK(Store.GetSoftReferences(PackageId, SoftPackageIds).IsEmpty());
		CHECK(Store.IsPackageInContainer(*MakeContainer(MakeHeader(true)), PackageId).IsSet() == false);
	}

	SECTION("Packages are found in the containers that have their package chunk")
	{
		FSharedOnDemandContainer Container = MakeContainer(MakeHeader(true));
		FSharedOnDemandContainer UnknownContainer = MakeContainer(MakeHeader(true));
		FOnDemandPackageStoreBackendTestAccess::UpdateLookupTables(Backend, { Container });

		CHECK(Backend.IsPackageInContainer(*Container, PackageId) == TOptional<bool>(true));
		CHECK(Backend.IsPackageInContainer(*Container, RefOnlyId) == TOptional<bool>(false));
		CHECK(Backend.IsPackageInContainer(*Container, UnknownId) == TOptional<bool>(false));
		CHECK(Backend.IsPackageInContainer(*UnknownContainer, PackageId).IsSet() == false);
	}

	SECTION("A container without a header is not answered for")
	{
		FSharedOnDemandContainer Container = MakeContainer(FIoContainerHeader());
		FOnDemandPackageStoreBackendTestAccess::UpdateLookupTables(Backend, { Container });

		CHECK(Backend.IsPackageInContainer(*Container, PackageId).IsSet() == false);
	}
}

#endif // WITH_IOSTORE_ONDEMAND_TESTS

///////////////////////////////////////////////////////////////////////////////
TSharedPtr<IOnDemandPackageStoreBackend> MakeOnDemandPackageStoreBackend(TWeakPtr<FOnDemandIoStore> OnDemandIoStore)
{
	return MakeShared<FOnDemandPackageStoreBackend>(MoveTemp(OnDemandIoStore));
}

TSharedPtr<IOnDemandPackageStoreBackend> MakeOnDemandReferenceOnlyPackageStore(TArray<FSharedOnDemandContainer> Containers)
{
	return MakeShared<FOnDemandReferenceOnlyPackageStore>(MoveTemp(Containers));
}

} // UE::IoStore
