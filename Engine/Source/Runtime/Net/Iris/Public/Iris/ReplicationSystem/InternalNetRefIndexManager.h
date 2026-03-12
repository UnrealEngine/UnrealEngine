// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

namespace UE::Net::Private
{
	class FNetRefHandleManager;
}

namespace UE::Net
{
	/** Internal type to visualize indexes mapping a NetRefHandle to their position in internal NetBitArrays. */
	typedef uint32 FInternalNetRefIndex;

	/** The invalid index is always the first index since it will never be assigned. */
	constexpr uint32 InvalidInternalNetRefIndex = 0U;
}

namespace UE::Net
{

/** Returns true if the NetIndex is not the default invalid value */
static bool IsValidInternalNetRefIndex(const FInternalNetRefIndex NetIndex)
{
	return NetIndex != InvalidInternalNetRefIndex;
}

/**
 * This class is a facade over the NetRefHandleManager to allow public access to some internal Iris netbitarrays.
 */
class FInternalNetRefIndexManager
{
public:

	FInternalNetRefIndexManager() = delete;
	FInternalNetRefIndexManager(const UE::Net::Private::FNetRefHandleManager& InNetRefHandleManager);
	
private:

	const UE::Net::Private::FNetRefHandleManager& NetRefHandleManager;
};

} // end namespace UE::Net