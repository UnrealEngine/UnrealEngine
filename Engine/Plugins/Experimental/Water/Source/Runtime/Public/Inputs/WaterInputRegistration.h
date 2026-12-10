// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

/** Scoped GT or RT input registration. Destruction releases on the owning thread; RT removal waits for active generation to finish. */
class FWaterInputRegistration
{
public:
	WATER_API ~FWaterInputRegistration();
	FWaterInputRegistration(const FWaterInputRegistration&) = delete;
	FWaterInputRegistration& operator=(const FWaterInputRegistration&) = delete;

private:
	friend class FWaterInputsProxy;
	friend class UWaterInputsSubsystem;

	/** Registry thread on which the release callback must run. */
	enum class EReleaseThread : uint8 { Game, Render };

	/** Record where the owning registry must run Release when this token is destroyed, even if destruction happens on another thread.
	 *  Use Game for UWaterInputsSubsystem membership and Render for FWaterInputsProxy membership.
	 *  The registry supplies this explicitly because GT and RT can share an OS thread, making current-thread detection ambiguous. */
	FWaterInputRegistration(EReleaseThread ReleaseThread, TUniqueFunction<void()> Release);

	// Moving this allocation between threads never copies or destroys the release callback's captures there.
	struct FState;
	TUniquePtr<FState> State;
};

/** Unique ownership of a registration. Reset or destruction unregisters the input on its owning thread. */
using FWaterInputHandle = TUniquePtr<FWaterInputRegistration>;
