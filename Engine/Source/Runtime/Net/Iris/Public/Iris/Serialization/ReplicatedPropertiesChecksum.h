// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/StringFwd.h"
#include "CoreTypes.h"
#include "Misc/EnumClassFlags.h"

class FProperty;
class UStruct;

namespace UE::Net
{

enum class EReplicatedPropertiesChecksumFlags : uint32
{
	None = 0,

	/** Include members flagged CPF_RepSkip, that is UPROPERTY(NotReplicated). Needed by NetSerializers that hand-serialize non-replicated members. */
	IncludeNotReplicatedProperties = 1U << 0,

	/** Fold only the type name of a struct member rather than recursing into its members. */
	SkipNestedStructMembers = 1U << 1,
};
ENUM_CLASS_FLAGS(EReplicatedPropertiesChecksumFlags);

/**
 * Format version of the checksum. Bumping this invalidates every expected checksum hardcoded in the engine
 * and in licensee code at once, with no graceful transition, so treat the format as frozen once shipped.
 */
inline constexpr uint32 ReplicatedPropertiesChecksumVersion = 1U;

/**
 * Compute a deterministic checksum over a UStruct's replicated FProperty chain.
 *
 * Covers, per member: name, FProperty class, ArrayDim, a narrow mask of serialization relevant property
 * flags, and a per type discriminator such as the nested struct type and its members, container inner
 * types, native bool versus bitfield, enum type etcetera.
 *
 * Deliberately covers no memory offsets, property sizes, struct size or alignment, so that editor and
 * non-editor, development and shipping, and every platform are likely to produce the same value.
 *
 * Intended for validating that a hand-written NetSerializer still matches the struct it serializes.
 * 
 * @return The checksum, or 0 if Struct is null.
 */
[[nodiscard]] IRISCORE_API uint64 ComputeReplicatedPropertiesChecksum(const UStruct* Struct, EReplicatedPropertiesChecksumFlags Flags = EReplicatedPropertiesChecksumFlags::None);

/** As above, over an explicit property list. Order is significant. */
[[nodiscard]] IRISCORE_API uint64 ComputeReplicatedPropertiesChecksum(TConstArrayView<const FProperty*> Properties, EReplicatedPropertiesChecksumFlags Flags = EReplicatedPropertiesChecksumFlags::None);

/**
 * Compare a struct's checksum against the value the calling code was written against.
 *
 * On mismatch this logs a LogIris error naming Context and carrying the actual value in a paste ready form, then returns false.
 *
 * @param Context Name used in the log message, typically the NetSerializer name.
 * @param OutActualChecksum Optional; receives the computed value so callers can use it in their own message.
 */
IRISCORE_API bool ValidateReplicatedPropertiesChecksum(const UStruct* Struct, uint64 ExpectedChecksum, const UTF8CHAR* Context, EReplicatedPropertiesChecksumFlags Flags = EReplicatedPropertiesChecksumFlags::None, uint64* OutActualChecksum = nullptr);

/**
 * Append a per property breakdown of everything folded into the checksum, followed by the value itself.
 *
 * Produced by the same traversal as ComputeReplicatedPropertiesChecksum, so the breakdown cannot disagree with the hash. 
 * Use it to find which member changed after a mismatch, or to localize a divergence to a single property if the value ever differs between build configurations.
 */
IRISCORE_API void AppendReplicatedPropertiesChecksumDetails(FUtf8StringBuilderBase& OutText, const UStruct* Struct, EReplicatedPropertiesChecksumFlags Flags = EReplicatedPropertiesChecksumFlags::None);

}
