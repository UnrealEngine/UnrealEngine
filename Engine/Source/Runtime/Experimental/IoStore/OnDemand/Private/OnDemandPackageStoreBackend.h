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

	virtual void NeedsUpdate(EOnDemandPackageStoreUpdateFlags Flags = EOnDemandPackageStoreUpdateFlags::Full) = 0;
};

TSharedPtr<IOnDemandPackageStoreBackend> MakeOnDemandPackageStoreBackend(TWeakPtr<FOnDemandIoStore> OnDemandIoStore);

} // namespace UE
