// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "Serialization/PackageStore.h"
#include "Templates/SharedPointer.h"

namespace UE::IoStore
{

class FOnDemandIoStore;
struct FOnDemandContainer;
using FSharedOnDemandContainer = TSharedPtr<FOnDemandContainer, ESPMode::ThreadSafe>;

/** Where the on-demand package store found a package entry. Only valid in the package store read scope it was returned in. */
struct FOnDemandPackageEntryLocation
{
	/** Both are INDEX_NONE for a reference-only package */
	int32 ContainerIndex = INDEX_NONE;
	int32 PackageEntryIndex = INDEX_NONE;
};

class IOnDemandPackageStoreBackend
	: public IPackageStoreBackend
{
public:
	virtual ~IOnDemandPackageStoreBackend() = default;

	/** Sets OutLocation, if it is not null, to where the entry was found, for GetSoftReferencesAt. */
	virtual EPackageStoreEntryStatus GetPackageStoreEntryInternal(
		FPackageId PackageId,
		FPackageStoreEntry& Out,
		FOnDemandPackageEntryLocation* OutLocation) = 0;

	/**
	 * Returns the same soft references as GetSoftReferences, for a package whose entry GetPackageStoreEntryInternal returned
	 * at Location in the same read scope. The search starts at that entry, since no container before it holds the package.
	 */
	virtual TConstArrayView<uint32> GetSoftReferencesAt(
		FPackageId PackageId,
		const FOnDemandPackageEntryLocation& Location,
		TConstArrayView<FPackageId>& OutPackageIds) = 0;

#if WITH_EDITORONLY_DATA
	/**
	 * Returns true if the entry this store returns for PackageId comes from an optional segment (.o) container and a
	 * base container of the same mount also holds the package, filling OutBaseEntry with that base entry's imports and
	 * shader map hashes. Imports of the returned entry that are not in the base imports come from editor-only data, and
	 * the base entry carries the shader maps that an optional segment entry does not.
	 */
	virtual bool GetBasePackageStoreEntry(FPackageId PackageId, FPackageStoreEntry& OutBaseEntry) const = 0;
#endif // WITH_EDITORONLY_DATA

	/**
	 * Returns whether Container has the package chunk of PackageId, from the entries of this store. Returns an unset value
	 * if this store has no entries for Container, so the caller has to search the container's chunk IDs. Must be called in
	 * a package store read scope.
	 */
	virtual TOptional<bool> IsPackageInContainer(const FOnDemandContainer& Container, FPackageId PackageId) const = 0;

	virtual void NeedsUpdate() = 0;

#if !UE_BUILD_SHIPPING
	virtual FString GetContainerNameForPackage(FPackageId PackageId) const = 0;
#endif
};

TSharedPtr<IOnDemandPackageStoreBackend> MakeOnDemandPackageStoreBackend(TWeakPtr<FOnDemandIoStore> OnDemandIoStore);

/**
 * Makes a store that answers only for the reference-only packages of Containers.
 */
TSharedPtr<IOnDemandPackageStoreBackend> MakeOnDemandReferenceOnlyPackageStore(TArray<FSharedOnDemandContainer> Containers);

} // namespace UE::IoStore
