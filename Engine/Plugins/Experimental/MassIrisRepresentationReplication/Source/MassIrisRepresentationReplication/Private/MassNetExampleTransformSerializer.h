// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassNetFragmentSerializer.h"

/**
 * Example IMassNetFragmentSerializer for FTransformFragment. Demonstration only; registered
 * (process-wide) only when UMassIrisRepresentationReplicationSettings::bRegisterExampleTransformSerializer
 * is true. Encodes a 10-byte slot: position as int16-per-axis within a fixed +/-500 m bound
 * (6 bytes) + smallest-three quaternion at 2-bit index + 3x10-bit components (4 bytes). Scale
 * is dropped and reconstructed as identity on unpack.
 *
 * The +/-500 m bound is a compile-time constant: server and client built from this source share
 * it, so there is no runtime bound divergence. The version tag carries the bound so a change to
 * the constant forces a SchemaId rebuild on both ends.
 */
class FMassNetExampleTransformSerializer final : public IMassNetFragmentSerializer
{
public:
	virtual uint32 GetSlotSize() const override { return SlotSize; }
	virtual void   Pack(const void* Fragment, void* SlotBytes) const override;
	virtual void   Unpack(const void* SlotBytes, void* Fragment) const override;
	virtual FName  GetVersionTag() const override;

	/**
	 * Removes this serializer from the process-wide registry if (and only if) it is still the
	 * registered serializer for FTransformFragment. Called on module shutdown so an unload/reload
	 * never leaves the registry holding a pointer into this module. No-op if registration was off
	 * or another serializer has since replaced it.
	 */
	static void UnregisterIfActive();

	enum class ERegistrationState : uint8
	{
		/** The EndOfEngineInit registration has not read the opt-in setting yet. */
		NotRun,
		/** Not registered for FTransformFragment, and nothing replaced a registration of ours. */
		NotRegistered,
		/** This serializer is the one registered for FTransformFragment. */
		Registered,
		/** This module registered it, and a different serializer has since replaced it (last writer wins). */
		Overridden,
	};

	static ERegistrationState GetRegistrationState();

	/**
	 * The rule behind GetRegistrationState once the registration has run. Registered is what the registry
	 * holds for FTransformFragment; RegisteredByThisModule is what this module registered (nullptr if the
	 * opt-in was off).
	 */
	static ERegistrationState ComputeRegistrationState(const IMassNetFragmentSerializer* Registered, const IMassNetFragmentSerializer* RegisteredByThisModule);

	static constexpr uint32 SlotSize = 10;          // 6 position + 4 rotation

	/**
	 * Positions are quantized within +/-WorldBoundCm; anything past it saturates (clamps, does not
	 * wrap) and loses precision. A copier targeting a larger world must raise this - and because the
	 * bound is folded into GetVersionTag(), doing so forces a SchemaId rebuild on both ends.
	 */
	static constexpr double WorldBoundCm = 50000.0; // +/-500 m  => int16 step ~1.5 cm
};
