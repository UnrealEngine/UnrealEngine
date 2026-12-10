// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

#define UE_API ENTITYMETADATA_API

namespace UE::EntityMetaData
{
	class FEntityMetaDataStore;

	/**
	 * Canonical text of a store, independent of how the store was built so that two dumps compare line by line: a header with
	 * the counts and the source of each package (gathered live or read from disk), then one block per entity sorted by path,
	 * with its parent, package, class, flags, and metadata sorted by struct path. Slot ids are left out.
	 */
	UE_API void DumpStore(const FEntityMetaDataStore& Store, FStringView Title, FStringBuilderBase& Out);

	/** Writes a dump to Saved/EntityMetaData/<Name>_<timestamp>.txt. Returns the full path of the file, or empty on failure. */
	UE_API FString WriteDumpFile(FStringView Name, FStringView Text);
}

#undef UE_API
