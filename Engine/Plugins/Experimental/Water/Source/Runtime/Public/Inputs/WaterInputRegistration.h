// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

/** Scoped render-thread input registration. Destruction on another thread queues removal; active consumers retain the input. */
class FWaterInputRegistration
{
public:
	WATER_API ~FWaterInputRegistration();
	FWaterInputRegistration(const FWaterInputRegistration&) = delete;
	FWaterInputRegistration& operator=(const FWaterInputRegistration&) = delete;

private:
	friend class FWaterInputsProxy;
	explicit FWaterInputRegistration(TUniqueFunction<void()> Release);

	// Moving this allocation between threads never copies or destroys the release callback's captures there.
	struct FState;
	TUniquePtr<FState> State;
};

/** Unique ownership of a registration. Reset or destruction unregisters the input on its owning thread. */
using FWaterInputHandle = TUniquePtr<FWaterInputRegistration>;
