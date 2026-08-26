// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::EntityPacking
{
	/** Binds the Entity module's pack/restore/unpack delegates (see Entity.h) to this module's implementation. */
	void RegisterPackedEntityPacking();

	/** Unbinds the delegates bound by RegisterPackedEntityPacking(). */
	void UnregisterPackedEntityPacking();
}
