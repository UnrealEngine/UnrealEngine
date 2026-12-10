// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/MappedFileHandle.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

namespace UE::IoStore::Private
{

/**
 * A mapped file region that keeps alive the mapped file handle it was mapped from.
 *
 * A container partition shares a single IMappedFileHandle between every region mapped out of that
 * partition's .ucas. Regions are handed to callers (bulk data) and can outlive both the proxy handle
 * they were requested through and the partition itself, which is destroyed when the container is
 * unmounted. Without a reference from the region, unmounting closes the shared handle while regions
 * are still mapped, and IMappedFileHandle implementations fatal on that (see the
 * "Cleaning mapped file with alive mapped regions" check in the platform handle destructors).
 *
 * Holding a shared reference here defers closing the handle until the last region is released.
 * This mirrors FMappedRegionPakProxy in IPlatformFilePak.cpp, which solves the same problem for
 * regions mapped out of a .pak.
 */
class FSharedMappedFileRegion final : public IMappedFileRegion
{
public:
	FSharedMappedFileRegion(TSharedPtr<IMappedFileHandle> InSharedHandle, TUniquePtr<IMappedFileRegion> InRegion)
		: IMappedFileRegion(InRegion->GetMappedPtr(), InRegion->GetMappedSize())
		, SharedHandle(MoveTemp(InSharedHandle))
		, Region(MoveTemp(InRegion))
	{
	}

	virtual void PreloadHint(int64 PreloadOffset = 0, int64 BytesToPreload = MAX_int64) override
	{
		Region->PreloadHint(PreloadOffset, BytesToPreload);
	}

	virtual void Flush(int64 FlushOffset = 0, int64 BytesToFlush = MAX_int64) override
	{
		Region->Flush(FlushOffset, BytesToFlush);
	}

private:
	// Declaration order matters: Region is destroyed before the handle reference is dropped, so the
	// underlying handle never observes this region as outstanding while it is being closed.
	TSharedPtr<IMappedFileHandle> SharedHandle;
	TUniquePtr<IMappedFileRegion> Region;
};

} // namespace UE::IoStore::Private
