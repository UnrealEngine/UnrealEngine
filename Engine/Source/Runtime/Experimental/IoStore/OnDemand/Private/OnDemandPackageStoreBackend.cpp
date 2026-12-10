// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "HAL/PlatformProcess.h"
#include "HAL/Thread.h"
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
		return GetPackageStoreEntryInternal(PackageId, OutPackageStoreEntry, nullptr);
	}

	virtual EPackageStoreEntryStatus GetPackageStoreEntryInternal(
		FPackageId PackageId,
		FPackageStoreEntry& OutPackageStoreEntry,
		FOnDemandPackageEntryLocation* OutLocation) override
	{
		if (OutLocation != nullptr)
		{
			*OutLocation = FOnDemandPackageEntryLocation();
		}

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

	virtual TConstArrayView<uint32> GetSoftReferencesAt(
		FPackageId PackageId,
		const FOnDemandPackageEntryLocation& Location,
		TConstArrayView<FPackageId>& OutPackageIds) override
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
		/** Header the tables were built from, to detect a header that changed in place */
		const FPackageId*			BuiltFromPackageIds = nullptr;
#if WITH_EDITORONLY_DATA
		/** For an optional segment (.o) container, the index in Containers of its base container in the same mount. */
		int32						BaseContainerIndex = INDEX_NONE;
		bool						bIsOptionalSegment = false;
#endif // WITH_EDITORONLY_DATA
	};

	/** Tracks whether the lookup tables are up to date with the last NeedsUpdate. IsBuilt and MarkBuilt must be called under UpdateMutex. */
	struct FLookupRevision
	{
		void	MarkDirty()						{ Requested.fetch_add(1, std::memory_order_release); }
		bool	IsDirty() const					{ return Built.load(std::memory_order_acquire) != Requested.load(std::memory_order_acquire); }
		/** Revision to build the lookup tables for */
		uint32	GetRequested() const			{ return Requested.load(std::memory_order_acquire); }
		bool	IsBuilt(uint32 Revision) const	{ return Built.load(std::memory_order_relaxed) == Revision; }
		void	MarkBuilt(uint32 Revision)		{ Built.store(Revision, std::memory_order_release); }

	private:
		std::atomic<uint32>	Requested{ 0 };
		std::atomic<uint32>	Built{ 0 };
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
							FPackageStoreEntry& OutPackageStoreEntry,
							FOnDemandPackageEntryLocation* OutLocation) override;
#if WITH_EDITORONLY_DATA
	virtual bool GetBasePackageStoreEntry(FPackageId PackageId, FPackageStoreEntry& OutBaseEntry) const override;
#endif // WITH_EDITORONLY_DATA
	virtual TConstArrayView<uint32> GetSoftReferences(FPackageId PackageId, TConstArrayView<FPackageId>& OutPackageIds) override;
	virtual TConstArrayView<uint32> GetSoftReferencesAt(
							FPackageId PackageId,
							const FOnDemandPackageEntryLocation& Location,
							TConstArrayView<FPackageId>& OutPackageIds) override;
	virtual TOptional<bool> IsPackageInContainer(const FOnDemandContainer& Container, FPackageId PackageId) const override;
#if !UE_BUILD_SHIPPING
	virtual FString GetContainerNameForPackage(FPackageId PackageId) const override;
#endif

private:
	bool				FindPackageEntry(
							const FPackageId& PackageId,
							FPackageStoreEntry& OutPackageStoreEntry,
							bool* bIsReferenced = nullptr,
							FOnDemandPackageEntryLocation* OutLocation = nullptr) const;
	/** Searches the containers from the one at Location, or from the first one when Location is null. */
	TConstArrayView<uint32> FindSoftReferences(
							const FPackageId& PackageId,
							const FOnDemandPackageEntryLocation* Location,
							TConstArrayView<FPackageId>& OutPackageIds) const;
	static bool			ContainsPackage(const FContainer& Container, const FPackageId& PackageId);
	void				UpdateLookupTables(const TArray<FSharedOnDemandContainer>& MountedContainers);
	static void			BuildContainer(FContainer& Container, const FSharedOnDemandContainer& MountedContainer);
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
	FLookupRevision									LookupRevision;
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
	LookupRevision.MarkDirty();
}

void FOnDemandPackageStoreBackend::OnMounted(TSharedRef<const FPackageStoreBackendContext> Context)
{
}

void FOnDemandPackageStoreBackend::BeginRead()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandPackageStoreBackend::BeginRead);

	// The lookup tables are rebuilt outside EntriesMutex, so a reader that finds them out of date waits on UpdateMutex for
	// the update in progress (or runs it), rather than reading the old tables after NeedsUpdate was called
	if (LookupRevision.IsDirty())
	{
		TUniqueLock UpdateLock(UpdateMutex);
		// Read before the mounted containers, so a NeedsUpdate that comes after them leaves the tables out of date
		const uint32 Revision = LookupRevision.GetRequested();
		if (!LookupRevision.IsBuilt(Revision))
		{
			TArray<FSharedOnDemandContainer> MountedContainers;
			if (TSharedPtr<FOnDemandIoStore> Pinned = OnDemandIoStore.Pin(); Pinned.IsValid())
			{
				const EOnDemandContainerFlags Flags = IsPackageStreamingEnabled()
					? EOnDemandContainerFlags::StreamOnDemand | EOnDemandContainerFlags::InstallOnDemand
					: EOnDemandContainerFlags::InstallOnDemand;
				MountedContainers = Pinned->GetMountedContainers(Flags);
			}

			UpdateLookupTables(MountedContainers);
			LookupRevision.MarkBuilt(Revision);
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
	FPackageStoreEntry& OutPackageStoreEntry,
	FOnDemandPackageEntryLocation* OutLocation)
{
	if (FindPackageEntry(PackageId, OutPackageStoreEntry, nullptr, OutLocation))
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

/** Returns the soft references in the header of the package at PackageIndex, if it is not INDEX_NONE. */
static TConstArrayView<uint32> GetHeaderSoftReferences(
	const FIoContainerHeaderView& ContainerHeader,
	int32 PackageIndex,
	TConstArrayView<FPackageId>& OutPackageIds)
{
	if (PackageIndex != INDEX_NONE && ContainerHeader.SoftReferences.IsEmpty() == false)
	{
		const FFilePackageStoreEntrySoftReferences& SoftRefs = ContainerHeader.SoftReferences[PackageIndex];
		if (SoftRefs.Indices.Num() > 0)
		{
			OutPackageIds = ContainerHeader.SoftPackageIds;
			return TConstArrayView<uint32>(SoftRefs.Indices.Data(), SoftRefs.Indices.Num());
		}
	}
	return TConstArrayView<uint32>();
}

TConstArrayView<uint32> FOnDemandPackageStoreBackend::GetSoftReferences(FPackageId PackageId, TConstArrayView<FPackageId>& OutPackageIds) 
{
	return FindSoftReferences(PackageId, nullptr, OutPackageIds);
}

TConstArrayView<uint32> FOnDemandPackageStoreBackend::GetSoftReferencesAt(
	FPackageId PackageId,
	const FOnDemandPackageEntryLocation& Location,
	TConstArrayView<FPackageId>& OutPackageIds)
{
	// A reference-only package is not a real package of any container, so only the reference-only packages can answer
	if (Location.PackageEntryIndex == INDEX_NONE)
	{
		return FindReferenceOnlySoftReferences(PackageId, OutPackageIds);
	}

	// A location from before the lookup tables were rebuilt may no longer name the package
	bool bIsLocationValid = Containers.IsValidIndex(Location.ContainerIndex);
	if (bIsLocationValid)
	{
		const TConstArrayView<FPackageId> HeaderPackageIds = Containers[Location.ContainerIndex].Container->ContainerHeader.PackageIds;
		bIsLocationValid = HeaderPackageIds.IsValidIndex(Location.PackageEntryIndex) && HeaderPackageIds[Location.PackageEntryIndex] == PackageId;
	}

	if (ensure(bIsLocationValid) == false)
	{
		return FindSoftReferences(PackageId, nullptr, OutPackageIds);
	}

	return FindSoftReferences(PackageId, &Location, OutPackageIds);
}

TConstArrayView<uint32> FOnDemandPackageStoreBackend::FindSoftReferences(
	const FPackageId& PackageId,
	const FOnDemandPackageEntryLocation* Location,
	TConstArrayView<FPackageId>& OutPackageIds) const
{
	const int32 FirstContainerIndex = Location != nullptr ? Location->ContainerIndex : 0;
	for (int32 ContainerIndex = FirstContainerIndex; ContainerIndex < Containers.Num(); ++ContainerIndex)
	{
		const FContainer& Container = Containers[ContainerIndex];
		const FOnDemandContainer& OnDemandContainer = *Container.Container;
		const FIoContainerHeaderView& ContainerHeader = OnDemandContainer.ContainerHeader;
		const bool bAtLocation = Location != nullptr && ContainerIndex == FirstContainerIndex;
		if (bAtLocation)
		{
			// The header holds the same soft references as SoftRefs for a package that is not read in place
			if (TConstArrayView<uint32> SoftRefs = GetHeaderSoftReferences(ContainerHeader, Location->PackageEntryIndex, OutPackageIds);
				SoftRefs.IsEmpty() == false)
			{
				return SoftRefs;
			}
		}
		else if (Container.bReadInPlace)
		{
			if (TConstArrayView<uint32> SoftRefs = GetHeaderSoftReferences(ContainerHeader,
					OnDemandContainer.PackageLookup.FindPackageIndex(ContainerHeader, PackageId), OutPackageIds);
				SoftRefs.IsEmpty() == false)
			{
				return SoftRefs;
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
	bool* bIsReferenced,
	FOnDemandPackageEntryLocation* OutLocation) const
{
	for (int32 ContainerIndex = 0; ContainerIndex < Containers.Num(); ++ContainerIndex)
	{
		const FContainer& Container = Containers[ContainerIndex];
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

		if (OutLocation != nullptr)
		{
			*OutLocation = FOnDemandPackageEntryLocation{ .ContainerIndex = ContainerIndex, .PackageEntryIndex = PackageEntryIndex };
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

	if (OutLocation != nullptr)
	{
		*OutLocation = FOnDemandPackageEntryLocation();
	}

	return FindReferenceOnlyEntry(PackageId, OutPackageStoreEntry);
}

void FOnDemandPackageStoreBackend::UpdateLookupTables(const TArray<FSharedOnDemandContainer>& MountedContainers)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandPackageStoreBackend::UpdateLookupTables);
	LLM_SCOPE_BYNAME(TEXT("FileSystem/OnDemandIoStore/PackageStore"));

	check(UpdateMutex.IsLocked());

	// Index containers whose tables are already built and still match their header.
	// Only the updater writes Containers, and it holds UpdateMutex, so reading it without EntriesMutex is safe.
	TMap<const FOnDemandContainer*, int32> Existing;
	Existing.Reserve(Containers.Num());

	for (int32 Idx = 0; Idx < Containers.Num(); ++Idx)
	{
		const FContainer& Container = Containers[Idx];
		if (Container.BuiltFromPackageIds == Container.Container->ContainerHeader.PackageIds.GetData())
		{
			Existing.Add(Container.Container.Get(), Idx);
		}
	}

	// For each mounted container, reuse its existing tables or build new ones.
	// New tables are built into a local array, so readers keep using the old Containers meanwhile and are not blocked.
	TArray<FContainer> Built;
	TArray<int32> Source;
	Source.Reserve(MountedContainers.Num());

	// Source holds an index into Containers for reused tables, or a negative index into Built for new ones
	// (offset by 1 so that index 0 stays unambiguous)
	auto MakeBuiltSource = [](int32 BuiltIndex)
	{
		return -(BuiltIndex + 1);
	};
	auto GetSourceContainer = [this, &Built, &Source](int32 Index) -> FContainer&
	{
		const int32 Src = Source[Index];
		return Src >= 0 ? Containers[Src] : Built[-Src - 1];
	};

	for (const FSharedOnDemandContainer& MountedContainer : MountedContainers)
	{
		if (const int32* Idx = Existing.Find(MountedContainer.Get()))
		{
			// Container exists and has not changed
			Source.Add(*Idx);
		}
		else
		{
			Source.Add(MakeBuiltSource(Built.Num()));
			BuildContainer(Built.AddDefaulted_GetRef(), MountedContainer);
		}
	}

	// The tables below depend on the mount order, so they are rebuilt on every update, also before taking the lock
	TMap<const FOnDemandContainer*, int32> NewContainerIndices;
	NewContainerIndices.Reserve(MountedContainers.Num());
	for (int32 Index = 0; Index < MountedContainers.Num(); ++Index)
	{
		NewContainerIndices.Add(MountedContainers[Index].Get(), Index);
	}

#if WITH_EDITORONLY_DATA
	// Pair each optional segment container with its base once here, since package lookups need the base on every call
	TArray<int32> BaseContainerIndices;
	BaseContainerIndices.Init(INDEX_NONE, MountedContainers.Num());
	{
		const FStringView OptionalSegmentModifier = FPackagePath::GetOptionalSegmentExtensionModifier();
		TMap<TPair<FString, FString>, int32> BaseContainerIndexByMountAndName;
		for (int32 Index = 0; Index < MountedContainers.Num(); ++Index)
		{
			if (!GetSourceContainer(Index).bIsOptionalSegment)
			{
				BaseContainerIndexByMountAndName.Add({ MountedContainers[Index]->MountId, MountedContainers[Index]->Name() }, Index);
			}
		}

		for (int32 Index = 0; Index < MountedContainers.Num(); ++Index)
		{
			if (GetSourceContainer(Index).bIsOptionalSegment)
			{
				const FString BaseName = MountedContainers[Index]->Name().LeftChop(OptionalSegmentModifier.Len());
				if (const int32* BaseContainerIndex = BaseContainerIndexByMountAndName.Find({ MountedContainers[Index]->MountId, BaseName }))
				{
					BaseContainerIndices[Index] = *BaseContainerIndex;
				}
			}
		}
	}
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
	TMap<FPackageId, const FFilePackageStoreEntry*> NewOptionalSegmentEntries;
	for (const FSharedOnDemandContainer& MountedContainer : MountedContainers)
	{
		const FIoContainerHeaderView& ContainerHeader = MountedContainer->ContainerHeader;
		for (int32 EntryIndex = 0; EntryIndex < ContainerHeader.OptionalSegmentPackageIds.Num(); ++EntryIndex)
		{
			NewOptionalSegmentEntries.FindOrAdd(ContainerHeader.OptionalSegmentPackageIds[EntryIndex], &ContainerHeader.OptionalSegmentStoreEntries[EntryIndex]);
		}
	}
	NewOptionalSegmentEntries.Shrink();
#endif // WITH_EDITOR

	// Assemble the new array in mount order (lookups return the first match) and swap it and the order-dependent tables in.
	// Moving an FContainer only moves its maps' pointers, so readers are blocked for one move per container.
	TArray<FContainer> NewContainers;
	NewContainers.Reserve(MountedContainers.Num());

	{
		TUniqueLock Lock(EntriesMutex);

		SetReferenceOnlyPackages(MountedContainers);

		for (int32 Index = 0; Index < Source.Num(); ++Index)
		{
			FContainer& Container = NewContainers.Add_GetRef(MoveTemp(GetSourceContainer(Index)));
#if WITH_EDITORONLY_DATA
			Container.BaseContainerIndex = BaseContainerIndices[Index];
#endif // WITH_EDITORONLY_DATA
		}

		Swap(Containers, NewContainers);
		Swap(ContainerIndices, NewContainerIndices);
#if WITH_EDITOR
		Swap(OptionalSegmentEntries, NewOptionalSegmentEntries);
#endif // WITH_EDITOR
	}

	// NewContainers now holds the old array: moved-from entries plus the tables of unmounted containers. They and the old
	// order-dependent tables are freed here, after the lock is released.
}

void FOnDemandPackageStoreBackend::BuildContainer(FContainer& Container, const FSharedOnDemandContainer& MountedContainer)
{
#if CPUPROFILERTRACE_ENABLED
	TStringBuilder<256> ScopeName;
	ScopeName << TEXT("UpdateLookupTables: ") << (MountedContainer->HeaderView.IsValid() ? MountedContainer->Name() : FString(TEXT("<unnamed>")))
		<< TEXT(" (") << MountedContainer->ContainerHeader.PackageIds.Num() << TEXT(" packages")
		<< (MountedContainer->ContainerHeaderStorage.GetStorageType() == EIoContainerHeaderStorageType::InPlace ? TEXT(", in place)") : TEXT(")"));
	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(ScopeName.ToString());
#endif

	Container.Container				= MountedContainer;
	Container.BuiltFromPackageIds	= MountedContainer->ContainerHeader.PackageIds.GetData();
#if WITH_EDITORONLY_DATA
	Container.bIsOptionalSegment	= IsOptionalSegmentContainer(*MountedContainer);
#endif // WITH_EDITORONLY_DATA

	FEntryMap& EntryMap					= Container.EntryMap;
	const FIoContainerHeaderView& Hdr	= MountedContainer->ContainerHeader;
	Container.bReadInPlace				= MountedContainer->ContainerHeaderStorage.GetStorageType() == EIoContainerHeaderStorageType::InPlace;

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
}

#if WITH_IOSTORE_ONDEMAND_TESTS

struct FOnDemandPackageStoreBackendTestAccess
{
	static void UpdateLookupTables(FOnDemandPackageStoreBackend& Backend, const TArray<FSharedOnDemandContainer>& MountedContainers)
	{
		TUniqueLock Lock(Backend.UpdateMutex);
		Backend.UpdateLookupTables(MountedContainers);
	}

	static TArray<const FOnDemandContainer*> GetOrder(const FOnDemandPackageStoreBackend& Backend)
	{
		TArray<const FOnDemandContainer*> Order;
		for (const FOnDemandPackageStoreBackend::FContainer& Container : Backend.Containers)
		{
			Order.Add(Container.Container.Get());
		}
		return Order;
	}

	/** Address of the package's lookup entry, which stays the same while the container's tables are reused */
	static const void* FindEntry(const FOnDemandPackageStoreBackend& Backend, const FOnDemandContainer& OnDemandContainer, FPackageId PackageId)
	{
		for (const FOnDemandPackageStoreBackend::FContainer& Container : Backend.Containers)
		{
			if (Container.Container.Get() == &OnDemandContainer)
			{
				return Container.EntryMap.Find(PackageId);
			}
		}
		return nullptr;
	}

	static UE::FMutex& GetUpdateMutex(FOnDemandPackageStoreBackend& Backend)
	{
		return Backend.UpdateMutex;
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

		CHECK(Backend.GetPackageStoreEntryInternal(RefOnlyId, Entry, nullptr) == EPackageStoreEntryStatus::Ok);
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

		CHECK(Backend.GetPackageStoreEntryInternal(UnknownId, Entry, nullptr) == EPackageStoreEntryStatus::Missing);
	}

	SECTION("Soft references from the entry location are the same as from a full search")
	{
		const FPackageId OtherPackageId = FPackageId::FromValue(5);
		auto MakeOtherHeader = [&OtherPackageId]()
		{
			FIoContainerHeader Header;
			Header.PackageIds = { OtherPackageId };
			Header.StoreEntries.SetNumZeroed(sizeof(FFilePackageStoreEntry));
			return Header;
		};

		FSharedOnDemandContainer OtherContainer = MakeShared<FOnDemandContainer>();
		const TArray<FIoChunkId> OtherChunkIds = { CreatePackageDataChunkId(OtherPackageId) };
		OtherContainer->ChunkIds = OtherChunkIds;
		OtherContainer->ChunkEntries = ChunkEntries;
		OtherContainer->Flags = EOnDemandContainerFlags::Mounted | EOnDemandContainerFlags::InstallOnDemand;
		OtherContainer->ChunkReferences.Init(OtherChunkIds.Num());
		FIoContainerHeader OtherHeader = MakeOtherHeader();
		OtherContainer->ContainerHeader = OtherHeader.AsView();
		OtherContainer->ContainerHeaderStorage = FIoContainerHeaderStorage(MoveTemp(OtherHeader));

		// The package without soft references in the first container, and with them in the last one. The reference-only
		// package is declared without soft references by the first container that has it.
		FOnDemandPackageStoreBackendTestAccess::UpdateLookupTables(Backend,
			{ OtherContainer, MakeContainer(MakeHeader(false)), MakeContainer(MakeHeader(true)) });

		for (const FPackageId Id : { PackageId, RefOnlyId, OtherPackageId })
		{
			FOnDemandPackageEntryLocation Location;
			REQUIRE(Backend.GetPackageStoreEntryInternal(Id, Entry, &Location) == EPackageStoreEntryStatus::Ok);
			const int32 ExpectedContainerIndex = Id == RefOnlyId ? INDEX_NONE : (Id == OtherPackageId ? 0 : 1);
			CHECK(Location.ContainerIndex == ExpectedContainerIndex);
			CHECK((Location.PackageEntryIndex == INDEX_NONE) == (Id == RefOnlyId));

			TConstArrayView<FPackageId> ExpectedPackageIds;
			const TConstArrayView<uint32> Expected = Backend.GetSoftReferences(Id, ExpectedPackageIds);
			const TConstArrayView<uint32> Actual = Backend.GetSoftReferencesAt(Id, Location, SoftPackageIds);
			if (Actual.Num() > 0)
			{
				CHECK(Actual.GetData() == Expected.GetData());
			}
			CHECK(Actual.Num() == Expected.Num());
			CHECK(Actual.Num() == (Id == PackageId ? 1 : 0));
			if (Actual.Num() > 0)
			{
				CHECK(SoftPackageIds.GetData() == ExpectedPackageIds.GetData());
			}
		}
	}

	SECTION("Reference-only packages are registered without soft references")
	{
		FOnDemandPackageStoreBackendTestAccess::UpdateLookupTables(Backend, { MakeContainer(MakeHeader(false)) });

		CHECK(Backend.GetPackageStoreEntryInternal(RefOnlyId, Entry, nullptr) == EPackageStoreEntryStatus::Ok);
		CHECK(EnumHasAnyFlags(Entry.Flags, EPackageStoreEntryRuntimeFlags::ReferenceOnly));
		CHECK(Backend.GetSoftReferences(RefOnlyId, SoftPackageIds).IsEmpty());
	}

	SECTION("Deleted packages of a patched container are skipped")
	{
		FSharedOnDemandContainer Container = MakeContainer(MakeHeader(true));
		Container->PackagePatchFlags = { EIoContainerHeaderPatchFlags::Deleted };
		FOnDemandPackageStoreBackendTestAccess::UpdateLookupTables(Backend, { Container });

		CHECK(Backend.GetPackageStoreEntryInternal(PackageId, Entry, nullptr) == EPackageStoreEntryStatus::Missing);
		CHECK(Backend.GetPackageStoreEntryInternal(RefOnlyId, Entry, nullptr) == EPackageStoreEntryStatus::Ok);
	}

	SECTION("A reference-only store answers for the reference-only packages alone")
	{
		TArray<FSharedOnDemandContainer> StoreContainers = { MakeContainer(MakeHeader(true)) };
		FOnDemandReferenceOnlyPackageStore Store(MoveTemp(StoreContainers));

		CHECK(Store.GetPackageStoreEntryInternal(RefOnlyId, Entry, nullptr) == EPackageStoreEntryStatus::Ok);
		CHECK(EnumHasAnyFlags(Entry.Flags, EPackageStoreEntryRuntimeFlags::ReferenceOnly));

		const TConstArrayView<uint32> RefOnlySoftReferences = Store.GetSoftReferences(RefOnlyId, SoftPackageIds);
		REQUIRE(RefOnlySoftReferences.Num() == 1);
		REQUIRE(RefOnlySoftReferences[0] < uint32(SoftPackageIds.Num()));
		CHECK(SoftPackageIds[RefOnlySoftReferences[0]] == SoftRefId);

		FOnDemandPackageEntryLocation Location;
		REQUIRE(Store.GetPackageStoreEntryInternal(RefOnlyId, Entry, &Location) == EPackageStoreEntryStatus::Ok);
		CHECK(Store.GetSoftReferencesAt(RefOnlyId, Location, SoftPackageIds).Num() == 1);

		CHECK(Store.GetPackageStoreEntryInternal(PackageId, Entry, nullptr) == EPackageStoreEntryStatus::Missing);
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

TEST_CASE("IoStore::OnDemand::PackageStoreBackend::UpdateLookupTables", "[IoStoreOnDemand]")
{
	using FAccess = FOnDemandPackageStoreBackendTestAccess;

	auto MakePackageId = [](uint64 Value) { return FPackageId::FromValue(Value); };

	// Chunk ids and entries outlive the containers, which only view them
	TArray<TUniquePtr<TArray<FIoChunkId>>> ChunkIdStorage;
	TArray<TUniquePtr<TArray<FOnDemandChunkEntry>>> ChunkEntryStorage;

	// A mounted, install-on-demand container with a deserialized header holding the given packages.
	// ReferencedPackages have their package chunk referenced, so GetPackageStoreEntry reports them Ok instead of NotInstalled.
	auto SetPackages = [&ChunkIdStorage, &ChunkEntryStorage](FOnDemandContainer& Container, TConstArrayView<FPackageId> PackageIds, TConstArrayView<FPackageId> ReferencedPackages = {})
	{
		FIoContainerHeader Header;
		Header.PackageIds = PackageIds;
		Header.StoreEntries.SetNumZeroed(PackageIds.Num() * int32(sizeof(FFilePackageStoreEntry)));

		TArray<FIoChunkId>& ChunkIds = *ChunkIdStorage.Add_GetRef(MakeUnique<TArray<FIoChunkId>>());
		for (const FPackageId& PackageId : PackageIds)
		{
			ChunkIds.Add(CreatePackageDataChunkId(PackageId));
		}
		ChunkIds.Sort();

		TArray<FOnDemandChunkEntry>& ChunkEntries = *ChunkEntryStorage.Add_GetRef(MakeUnique<TArray<FOnDemandChunkEntry>>());
		ChunkEntries.SetNum(ChunkIds.Num());

		// The view survives moving the header into its storage
		Container.ContainerHeader			= Header.AsView();
		Container.ContainerHeaderStorage	= FIoContainerHeaderStorage(MoveTemp(Header));
		Container.ChunkIds					= ChunkIds;
		Container.ChunkEntries				= ChunkEntries;
		Container.ChunkReferences.Init(ChunkIds.Num());
		for (const FPackageId& PackageId : ReferencedPackages)
		{
			const int32 Index = Container.FindChunkEntryIndex(CreatePackageDataChunkId(PackageId));
			REQUIRE(Index != INDEX_NONE);
			Container.ChunkReferences.AddRef(Index);
		}
	};

	auto MakeContainer = [&SetPackages](TConstArrayView<FPackageId> PackageIds, TConstArrayView<FPackageId> ReferencedPackages = {})
	{
		FSharedOnDemandContainer Container = MakeShared<FOnDemandContainer>();
		Container->Flags = EOnDemandContainerFlags::Mounted | EOnDemandContainerFlags::InstallOnDemand;
		SetPackages(*Container, PackageIds, ReferencedPackages);
		return Container;
	};

	FOnDemandPackageStoreBackend Backend{ TWeakPtr<FOnDemandIoStore>() };

	auto Find = [&Backend](FPackageId PackageId)
	{
		FPackageStoreEntry Entry;
		Backend.BeginRead();
		const EPackageStoreEntryStatus Status = Backend.GetPackageStoreEntryInternal(PackageId, Entry, nullptr);
		Backend.EndRead();
		return Status;
	};

	auto FindReferenced = [&Backend](FPackageId PackageId)
	{
		FPackageStoreEntry Entry;
		Backend.BeginRead();
		const EPackageStoreEntryStatus Status = Backend.GetPackageStoreEntry(PackageId, NAME_None, Entry);
		Backend.EndRead();
		return Status;
	};

	auto IsInContainer = [&Backend](const FOnDemandContainer& Container, FPackageId PackageId)
	{
		Backend.BeginRead();
		const TOptional<bool> bIsInContainer = Backend.IsPackageInContainer(Container, PackageId);
		Backend.EndRead();
		return bIsInContainer;
	};

	const FPackageId A1 = MakePackageId(0xA1), A2 = MakePackageId(0xA2);
	const FPackageId B1 = MakePackageId(0xB1), B2 = MakePackageId(0xB2);
	const FPackageId Shared = MakePackageId(0x55);

	SECTION("MountReusesExistingTables")
	{
		const FSharedOnDemandContainer A = MakeContainer({ A1, A2 });
		const FSharedOnDemandContainer B = MakeContainer({ B1, B2 });

		FAccess::UpdateLookupTables(Backend, { A });
		const void* EntryA1 = FAccess::FindEntry(Backend, *A, A1);
		REQUIRE(EntryA1 != nullptr);
		CHECK(Find(B1) == EPackageStoreEntryStatus::Missing);

		FAccess::UpdateLookupTables(Backend, { A, B });
		CHECK(FAccess::GetOrder(Backend) == TArray<const FOnDemandContainer*>{ A.Get(), B.Get() });
		CHECK(FAccess::FindEntry(Backend, *A, A1) == EntryA1);
		CHECK(Find(A1) == EPackageStoreEntryStatus::Ok);
		CHECK(Find(A2) == EPackageStoreEntryStatus::Ok);
		CHECK(Find(B1) == EPackageStoreEntryStatus::Ok);
		CHECK(Find(B2) == EPackageStoreEntryStatus::Ok);
	}

	SECTION("UnmountDropsTables")
	{
		const FSharedOnDemandContainer A = MakeContainer({ A1, A2 });
		const FSharedOnDemandContainer B = MakeContainer({ B1, B2 });

		FAccess::UpdateLookupTables(Backend, { A, B });
		const void* EntryB1 = FAccess::FindEntry(Backend, *B, B1);
		REQUIRE(EntryB1 != nullptr);

		FAccess::UpdateLookupTables(Backend, { B });
		CHECK(FAccess::GetOrder(Backend) == TArray<const FOnDemandContainer*>{ B.Get() });
		CHECK(FAccess::FindEntry(Backend, *B, B1) == EntryB1);
		CHECK(Find(A1) == EPackageStoreEntryStatus::Missing);
		CHECK(Find(A2) == EPackageStoreEntryStatus::Missing);
		CHECK(Find(B1) == EPackageStoreEntryStatus::Ok);
		CHECK(IsInContainer(*A, A1).IsSet() == false);

		FAccess::UpdateLookupTables(Backend, {});
		CHECK(FAccess::GetOrder(Backend).IsEmpty());
		CHECK(Find(B1) == EPackageStoreEntryStatus::Missing);
		CHECK(IsInContainer(*B, B1).IsSet() == false);
	}

	SECTION("NewContainerMountedBeforeExistingWins")
	{
		// Both have the shared package, only the patch references it. The first container in mount order answers,
		// so the lookup is Ok when the patch comes first and NotInstalled when the base does.
		const FSharedOnDemandContainer Base		= MakeContainer({ B1, Shared });
		const FSharedOnDemandContainer Patch	= MakeContainer({ Shared }, { Shared });

		FAccess::UpdateLookupTables(Backend, { Base });
		const void* EntryB1 = FAccess::FindEntry(Backend, *Base, B1);
		CHECK(FindReferenced(Shared) == EPackageStoreEntryStatus::NotInstalled);

		FAccess::UpdateLookupTables(Backend, { Patch, Base });
		CHECK(FAccess::GetOrder(Backend) == TArray<const FOnDemandContainer*>{ Patch.Get(), Base.Get() });
		CHECK(FAccess::FindEntry(Backend, *Base, B1) == EntryB1);
		CHECK(FindReferenced(Shared) == EPackageStoreEntryStatus::Ok);

		// The container indices follow the new order, so each container still answers for its own packages
		CHECK(IsInContainer(*Base, B1) == TOptional<bool>(true));
		CHECK(IsInContainer(*Patch, B1) == TOptional<bool>(false));
		CHECK(IsInContainer(*Patch, Shared) == TOptional<bool>(true));

		// Reordering reused tables alone also changes the answer
		FAccess::UpdateLookupTables(Backend, { Base, Patch });
		CHECK(FAccess::GetOrder(Backend) == TArray<const FOnDemandContainer*>{ Base.Get(), Patch.Get() });
		CHECK(FindReferenced(Shared) == EPackageStoreEntryStatus::NotInstalled);
		CHECK(IsInContainer(*Base, B1) == TOptional<bool>(true));
		CHECK(IsInContainer(*Patch, B1) == TOptional<bool>(false));
	}

	SECTION("ReadAfterNeedsUpdateWaitsForUpdateInProgress")
	{
		const FSharedOnDemandContainer A = MakeContainer({ A1 });
		FAccess::UpdateLookupTables(Backend, { A });
		REQUIRE(Find(A1) == EPackageStoreEntryStatus::Ok);

		// The backend has no I/O store, so the update the reader runs mounts nothing
		Backend.NeedsUpdate();

		std::atomic<bool> bReadStarted{ false };
		FThread Reader;
		{
			// Holding the update mutex stands in for an update in progress, which no longer holds EntriesMutex.
			// The reader runs on its own thread: a task can run inline on this thread when the scheduler has no
			// workers, and would then wait on the UpdateMutex this thread holds.
			TUniqueLock UpdateLock(FAccess::GetUpdateMutex(Backend));
			Reader = FThread(TEXT("ReadAfterNeedsUpdateReader"), [&Backend, &bReadStarted]
			{
				Backend.BeginRead();
				bReadStarted = true;
				Backend.EndRead();
			});

			// A reader that read the old tables would set the flag during this wait. One not scheduled yet leaves it unset too,
			// so the check can miss a regression but cannot fail on correct code.
			FPlatformProcess::Sleep(0.05f);
			CHECK(bReadStarted == false);
		}

		Reader.Join();
		CHECK(bReadStarted);
		CHECK(Find(A1) == EPackageStoreEntryStatus::Missing);
	}

	SECTION("ChangedHeaderIsRebuilt")
	{
		const FSharedOnDemandContainer A = MakeContainer({ A1 });

		FAccess::UpdateLookupTables(Backend, { A });
		CHECK(Find(A1) == EPackageStoreEntryStatus::Ok);
		CHECK(Find(A2) == EPackageStoreEntryStatus::Missing);

		// Same container, new header
		SetPackages(*A, { A2 });
		FAccess::UpdateLookupTables(Backend, { A });
		CHECK(Find(A1) == EPackageStoreEntryStatus::Missing);
		CHECK(Find(A2) == EPackageStoreEntryStatus::Ok);
		CHECK(IsInContainer(*A, A2) == TOptional<bool>(true));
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
