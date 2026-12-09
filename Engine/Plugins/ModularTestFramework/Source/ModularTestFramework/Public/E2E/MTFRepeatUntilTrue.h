// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace UE::MTF::Private
{
	/** Value of MTF.E2E.WorkerSideTickUntil (default off). Controller only: it decides whether a TickUntilInline dispatch carries bRepeatUntilTrue. */
	MODULARTESTFRAMEWORK_API bool IsWorkerSideTickUntilEnabled();

	/**
	 * Controller: while alive and bEnable, every op this thread dispatches over the wire carries bRepeatUntilTrue and TimeoutSeconds (0 = no seconds cap).
	 * The worker then re-runs a bool op that returned false once per frame until it returns true, and replies once.
	 * Inert when bEnable is false. Game thread only.
	 */
	class FMTFScopedRepeatUntilTrue
	{
	public:
		MODULARTESTFRAMEWORK_API FMTFScopedRepeatUntilTrue(bool bEnable, double TimeoutSeconds);
		MODULARTESTFRAMEWORK_API ~FMTFScopedRepeatUntilTrue();

		FMTFScopedRepeatUntilTrue(const FMTFScopedRepeatUntilTrue&) = delete;
		FMTFScopedRepeatUntilTrue& operator=(const FMTFScopedRepeatUntilTrue&) = delete;

	private:
		bool bPreviousActive = false;
		double PreviousTimeoutSeconds = 0.0;
	};

	/** Controller: true while a FMTFScopedRepeatUntilTrue with bEnable is alive on this thread. */
	MODULARTESTFRAMEWORK_API bool TryGetActiveRepeatUntilTrue(double& OutTimeoutSeconds);
}
