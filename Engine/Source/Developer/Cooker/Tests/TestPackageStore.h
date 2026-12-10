// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/CriticalSection.h"
#include "Memory/SharedBuffer.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/PackageWriter.h"
#include "UObject/NameTypes.h"

namespace UE::Cook::Tests
{

// Cooked output of one platform kept in memory. Outlives the cook servers writing to it, the way a Zen project does,
// so a later cook is incremental against what an earlier one committed.
class FTestPackageStore
{
public:
	struct FPackage
	{
		TMap<FName, FCbObject> Attachments;
		// The cooked package file (header and exports) of the last successful commit; what a patch would diff.
		FSharedBuffer Data;
		// Size of the package header at the start of Data.
		uint64 HeaderSize = 0;
		IPackageWriter::ECommitStatus Status = IPackageWriter::ECommitStatus::NotCommitted;
	};

	// A writer committing to this store; owned by the cook server asking for it.
	ICookedPackageWriter* CreateWriter();

	// Packages committed since the last call, sorted.
	TArray<FName> TakeCommitted();

	FCriticalSection Lock;
	TMap<FName, FPackage> Packages;
	// The values stored by AppendOp, keyed by KeyName.
	TMap<FName, FCbObject> Ops;
	TArray<FName> Committed;
};

}
