// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "IO/IoChunkId.h"
#include "IO/IoContainerHeader.h"
#include "IO/PackageId.h"

namespace UE::IoStore
{

/** Finds packages in a header read in place. The tables point into the container's FOnDemandTocStorage. */
struct FOnDemandPackageLookup
{
	TConstArrayView<uint32>	BucketStart;
	TConstArrayView<uint32>	PackageChunkIndex;
	int32					BucketShift = 64;

	/** Takes the TOC's tables unchecked, see FOnDemandContainerEntry::PackageLookupSize. Validate them before any lookup. */
	[[nodiscard]] static FOnDemandPackageLookup FromToc(TConstArrayView<uint32> InBucketStart, TConstArrayView<uint32> InPackageChunkIndex, uint32 BucketBits);

	/** Drops tables that do not match Header and returns false. PackageChunkIndex is checked on use instead, to not fault in the chunk ids. */
	bool Validate(FIoContainerHeaderView Header);

	bool HasTables() const
	{
		return BucketStart.IsEmpty() == false;
	}

	/** Header must be the one passed to Validate, and from FIoContainerHeaderView::Read, which checks PackageIds are sorted. */
	int32 FindPackageIndex(FIoContainerHeaderView Header, FPackageId PackageId) const;

	int32 FindPackageChunkIndex(int32 PackageIndex, FPackageId PackageId, TConstArrayView<FIoChunkId> SortedChunkIds) const;
};

} // namespace UE::IoStore
