// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassNetFragmentSerializer.h"

/**
 * MassIrisReplication serializer for FMassCharacterReplicatedTransformFragment. Fixed 15-byte slot:
 *   - Location: X 22b / Y 22b / Z 20b signed centimeters in one uint64 (8 bytes). 1 cm precision;
 *     range X/Y +/-20.97 km, Z +/-5.24 km. Saturates out of range.
 *   - Yaw: uint8 via FRotator::CompressAxisToByte (~1.4 degrees), 1 byte.
 *   - Velocity: int16 per axis at 0.1 cm/s (1 mm/s, +/-32.77 m/s, saturating), 6 bytes.
 */
class FMassCharacterTransformNetSerializer final : public IMassNetFragmentSerializer
{
public:
	static constexpr uint32 SlotSize = 15;

	virtual uint32 GetSlotSize() const override
	{
		return SlotSize;
	}
	virtual void Pack(const void* Fragment, void* SlotBytes) const override;
	virtual void Unpack(const void* SlotBytes, void* Fragment) const override;
	virtual FName GetVersionTag() const override;

	/** Drop our registry entry on module unload. No-op if we are not the registered entry. */
	static void UnregisterIfActive();

	/** Queues the registration to run once reflection is ready. Call from module startup. */
	static void QueueDeferredRegistration();
};
