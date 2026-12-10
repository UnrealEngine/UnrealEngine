// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

class FArchive;

namespace UE::Core::Private
{
	// Returns true when Ar is loading an archive saved before the Large World Coordinates change - i.e.
	// one whose object version predates EUnrealEngineObjectUE5Version::LARGE_WORLD_COORDINATES.
	//
	// Declared here (and defined in Serialization/Archive.cpp) so that low-layer headers - the containers
	// and the core math types - can gate their pre-LWC serialization paths on the archive version WITHOUT
	// pulling UObject/ObjectVersion.h (and the rest of the version/serialization layer) into these
	// ubiquitous headers. Only a forward declaration of FArchive is needed at the call site.
	[[nodiscard]] CORE_API bool IsLoadingPreLWC(const FArchive& Ar);
}
