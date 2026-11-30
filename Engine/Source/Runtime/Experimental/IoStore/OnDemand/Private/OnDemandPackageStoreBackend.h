// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "IO/IoStatus.h"
#include "Serialization/PackageStore.h"
#include "Templates/SharedPointer.h"

class FOnDemandIoStore;

namespace UE::IoStore
{

struct FOnDemandContainer;
using FSharedOnDemandContainer = TSharedPtr<FOnDemandContainer, ESPMode::ThreadSafe>;

class IOnDemandPackageStoreBackend
	: public IPackageStoreBackend
{
public:
	virtual ~IOnDemandPackageStoreBackend() = default;

	virtual EPackageStoreEntryStatus GetPackageStoreEntryInternal(FPackageId PackageId, FPackageStoreEntry& Out) = 0;

#if WITH_EDITORONLY_DATA
	/**
	 * Returns true if the entry this store returns for PackageId comes from an optional segment (.o) container and a
	 * base container of the same mount also holds the package, filling OutBaseEntry with that base entry's imports and
	 * shader map hashes. Imports of the returned entry that are not in the base imports come from editor-only data, and
	 * the base entry carries the shader maps that an optional segment entry does not.
	 */
	virtual bool GetBasePackageStoreEntry(FPackageId PackageId, FPackageStoreEntry& OutBaseEntry) const = 0;
#endif // WITH_EDITORONLY_DATA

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
