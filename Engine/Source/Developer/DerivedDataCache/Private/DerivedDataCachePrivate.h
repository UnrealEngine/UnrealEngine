// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DerivedDataCacheStore.h"
#include "HAL/Platform.h"
#include "Misc/UEOps.h"
#include "Templates/FunctionWithContext.h"

namespace UE::DerivedData { class FCacheKeyFilter; }
namespace UE::DerivedData { class FCacheMethodFilter; }
namespace UE::DerivedData { class FCacheVerifier; }
namespace UE::DerivedData { class ICacheReplayWriter; }
namespace UE::DerivedData { struct FCacheReplayEpoch; }

namespace UE::DerivedData
{

UE_OPS_NAMESPACE_VISIBLE()

class ICachePrivate
{
public:
	virtual FCacheStoreFlagMasks GetFlags() const = 0;

	virtual bool IsShuttingDown() const = 0;

	virtual FCacheReplayEpoch GetReplayEpoch() const = 0;

	/** When the current replay epoch matches the captured replay epoch, invokes the visitor under a lock that keeps the replay active. */
	virtual void VisitReplayWriter(
		FCacheReplayEpoch CapturedReplayEpoch,
		TFunctionWithContext<void (ICacheReplayWriter&, const FCacheKeyFilter&, const FCacheMethodFilter&)> Visitor) = 0;

	virtual FCacheVerifier& GetVerifier() = 0;
};

/**
 * A period in which replay was continuously active or continuously inactive.
 *
 * The epoch advances when replay starts and when it stops, which makes it odd while replay is active.
 */
struct FCacheReplayEpoch
{
	uint32 Value = 0;

	[[nodiscard]] constexpr bool IsActive() const { return (Value & 1) != 0; }
	[[nodiscard]] constexpr FCacheReplayEpoch Next() const { return {Value + 1}; }
	[[nodiscard]] constexpr bool UEOpEquals(const FCacheReplayEpoch Other) const { return Value == Other.Value; }
};

} // UE::DerivedData
