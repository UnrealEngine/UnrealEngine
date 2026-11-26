// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/CriticalSection.h"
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
		IPackageWriter::ECommitStatus Status = IPackageWriter::ECommitStatus::NotCommitted;
	};

	// A writer committing to this store; owned by the cook server asking for it.
	ICookedPackageWriter* CreateWriter();

	// Packages committed since the last call, sorted.
	TArray<FName> TakeCommitted();

	FCriticalSection Lock;
	TMap<FName, FPackage> Packages;
	TArray<FName> Committed;
};

}
