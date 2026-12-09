// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Map.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

#define UE_API MASSIRISREPLICATION_API

class UScriptStruct;

/**
 * Customization hook for a single Mass fragment type's replication payload.
 *
 * Fragments that are pure POD (FVector, FQuat, numeric, enum) are handled by MassIrisReplication's
 * default raw-memcpy fast path - they don't need this interface and shouldn't implement it.
 *
 * Fragments that carry non-POD members (FName, FString, TArray) or want lossy
 * quantization (e.g. FQuat → 24 bits, position → int16) implement this and register
 * via FMassNetFragmentSerializerRegistry. The profile builder, server sync, and client
 * apply paths all branch on the registry lookup.
 *
 * Contract:
 *   GetSlotSize() must return a constant. The result is baked into the schema; changing
 *   it requires bumping GetVersionTag() so the SchemaId rebuilds on both sides.
 *
 *   Pack/Unpack receive a fixed-size opaque byte slot of exactly GetSlotSize() bytes.
 *   The pair must round-trip: Unpack(Pack(F)) == F for the values you care about.
 *   (Lossy serializers can sacrifice unimportant precision; round-trip is for the bits
 *   the receiver actually observes.)
 *
 *   GetVersionTag() participates in the schema hash. Bump it whenever you change the
 *   wire layout in a way that would corrupt an older receiver, so server and client
 *   refuse to connect rather than silently mis-deserialize.
 */
class IMassNetFragmentSerializer
{
public:
	virtual ~IMassNetFragmentSerializer() = default;

	/** Fixed payload size in bytes. Constant per implementation. */
	virtual uint32 GetSlotSize() const = 0;

	/** Server side: read from the fragment, write GetSlotSize() bytes into SlotBytes. */
	virtual void Pack(const void* Fragment, void* SlotBytes) const = 0;

	/** Client side: read GetSlotSize() bytes from SlotBytes, write into the fragment. */
	virtual void Unpack(const void* SlotBytes, void* Fragment) const = 0;

	/**
	 * Identifies this serializer's wire format. Bump on any layout change that an
	 * older receiver would mis-deserialize. Folded into FMassNetReplicationProfile::SchemaId,
	 * so a mismatch produces distinct schema IDs and the replication handshake fails
	 * cleanly instead of silently corrupting data.
	 */
	virtual FName GetVersionTag() const = 0;
};

/**
 * Process-wide registry mapping Mass fragment types to custom serializers.
 * Plugins (or the host project) register their serializers at module startup.
 * The profile builder consults the registry once per fragment type, at first encounter.
 */
class FMassNetFragmentSerializerRegistry
{
public:
	static UE_API FMassNetFragmentSerializerRegistry& Get();

	/**
	 * Register a serializer for FragmentType. The Serializer pointer must outlive the
	 * process (typically a static-storage singleton in the registering module). The
	 * registry does NOT take ownership.
	 *
	 * Re-registering the same FragmentType with a different serializer logs a warning
	 * and replaces the previous entry - useful for hot-iteration of test fixtures, but
	 * a code smell in shipped code.
	 */
	UE_API void Register(const UScriptStruct* FragmentType, const IMassNetFragmentSerializer* Serializer);

	/** Unregister. Safe to call with an unregistered type (no-op). */
	UE_API void Unregister(const UScriptStruct* FragmentType);

	/** Lookup. Returns nullptr if FragmentType uses the default POD fast path. */
	UE_API const IMassNetFragmentSerializer* Find(const UScriptStruct* FragmentType) const;

	/**
	 * Visits every registration, in no particular order. Visitor must not register or unregister.
	 * Keys and serializers are raw pointers the registry does not keep alive: a registrant that skips Unregister
	 * when its module unloads leaves dangling entries here.
	 */
	UE_API void ForEach(TFunctionRef<void(const UScriptStruct& FragmentType, const IMassNetFragmentSerializer& Serializer)> Visitor) const;

private:
	TMap<const UScriptStruct*, const IMassNetFragmentSerializer*> Serializers;
};

#undef UE_API
