// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Rigs/RigHierarchyDefines.h"

#define UE_API CONTROLRIG_API

namespace UE::ControlRig::Promises
{
	/** Returns true if the promise system is enabled */
	UE_API bool ArePromisesEnabled();

	/** Returns true if a promise covers the element type. A connection point carries its contract through the connection it resolves. */
	[[nodiscard]] inline bool IsPromisableElementType(const ERigElementType InElementType)
	{
		return
			InElementType != ERigElementType::None &&
			InElementType != ERigElementType::Connector &&
			InElementType != ERigElementType::Socket;
	}
}

#undef UE_API
