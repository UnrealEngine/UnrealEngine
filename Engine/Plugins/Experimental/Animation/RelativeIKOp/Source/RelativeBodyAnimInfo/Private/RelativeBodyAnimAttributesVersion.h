// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Misc/Guid.h"

struct FRelativeBodyAnimAttributesCustomVersion
{
	enum Type : int32
	{
		BeforeCustomVersionWasAdded = 0,
		// Fixed layout serialization to replace tagged properties
		CompactBinarySerialization,

		// -----<new versions can be added above this line>-----
		VersionPlusOne,
		LatestVersion = VersionPlusOne - 1,
		MinSupportedVersion = CompactBinarySerialization,
	};
	
	// The GUID for relative ik attributes custom version number
	static const FGuid GUID;
	
	FRelativeBodyAnimAttributesCustomVersion() = delete;
};
