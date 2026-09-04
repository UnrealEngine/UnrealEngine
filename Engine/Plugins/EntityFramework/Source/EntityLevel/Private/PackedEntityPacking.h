// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#if WITH_EDITORONLY_DATA
namespace UE::EntityPacking
{
	/** Binds the Entity module's pack/restore/unpack delegates (see Entity.h) to this module's implementation. */
	void RegisterPackedEntityPacking();

	/** Unbinds the delegates bound by RegisterPackedEntityPacking(). */
	void UnregisterPackedEntityPacking();
}
#endif // WITH_EDITORONLY_DATA
