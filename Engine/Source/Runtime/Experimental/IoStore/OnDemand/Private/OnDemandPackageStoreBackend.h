// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoStatus.h"
#include "IO/PackageStore.h"
#include "Templates/SharedPointer.h"

struct FIoContainerHeader;
class FOnDemandIoStore;
using FSharedContainerHeader = TSharedPtr<FIoContainerHeader>;

namespace UE::IoStore
{

enum class EOnDemandPackageStoreUpdateFlags : uint8
{
	None				= 0,
	Full				= (1 << 0),
	ReferencedPackages	= (1 << 1),
};
ENUM_CLASS_FLAGS(EOnDemandPackageStoreUpdateFlags);

class IOnDemandPackageStoreBackend
	: public IPackageStoreBackend
{
public:
	virtual ~IOnDemandPackageStoreBackend() = default;

	virtual void BeginNeedsUpdate() = 0;

	virtual void EndNeedsUpdate(EOnDemandPackageStoreUpdateFlags Flags) = 0;
};

// Update wrapper to help enforce mutex locking order between this and FOnDemandIoStore
struct FOnDemandPackageStoreUpdateScope
{
	FOnDemandPackageStoreUpdateScope(
		IOnDemandPackageStoreBackend& InPackageStore, 
		TUniqueFunction<EOnDemandPackageStoreUpdateFlags()> InGetFlags = nullptr);
	~FOnDemandPackageStoreUpdateScope();
	
private:
	IOnDemandPackageStoreBackend& PackageStore;
	TUniqueFunction<EOnDemandPackageStoreUpdateFlags()> GetFlags;
};

TSharedPtr<IOnDemandPackageStoreBackend> MakeOnDemandPackageStoreBackend(TWeakPtr<FOnDemandIoStore> OnDemandIoStore);

} // namespace UE
