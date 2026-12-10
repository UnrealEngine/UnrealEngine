// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "CoreMinimal.h"
#include "AsyncCompilationHelpers.h"
#include "IAssetCompilingManager.h"
#include "Internationalization/Text.h"

#include <atomic>

class URL5SharedRigs;

namespace UE::RL5Module::Private
{
	// The rigs whose task is in flight, as the engine's asset compiling manager counts and finishes them; game thread.
	// A pump takes every ended task that changes no standing rig, so pumping until none remain leaves the first rigs
	// standing. Only a first use is counted: an arrival changes a standing rig and an unload makes none, so no loop on the
	// count waits for a take a pump may not make. FinishAllCompilation finishes every residency, arrivals included where
	// no world is inside its tick; FinishCompilationForObjects is not overridden: a rig is no asset's compile state.
	class FRigCompilingManager final : public IAssetCompilingManager
	{
	public:
		FRigCompilingManager();

		virtual FName GetAssetTypeName() const override;
		virtual FTextFormat GetAssetNameFormat() const override;
		virtual TArrayView<FName> GetDependentTypeNames() const override;
		// Any thread, as the engine's own managers answer it: off the game thread (a stage monitor's frame provider asks
		// there) the count the game thread last recorded, with no walk of the residencies.
		virtual int32 GetNumRemainingAssets() const override;
		// The residencies are walked as they stood at the call: a load a task wait pumps may add one.
		virtual void FinishAllCompilation() override;
		virtual void Shutdown() override;

		// The rigs walked from here on, null for none; the count is recorded at once. Game thread.
		void SetRigs(URL5SharedRigs* InRigs);
		// At each frame's end and each pump and finish of the engine's.
		void RecordNumRemainingAssets();

	protected:
		// bLimitExecutionTime is not read: a take is a move and a short walk, and the rigs are few.
		virtual void ProcessAsyncTasks(bool bLimitExecutionTime) override;

	private:
		int32 CountFirstUsesInFlight() const;

		// The subsystem from its Initialize to its Deinitialize. Null outside, where every game-thread function walks no
		// rig and counts none: the engine calls this manager ahead of the subsystem's start and behind its end (in a
		// commandlet Shutdown follows Deinitialize). Written and read on the game thread alone.
		URL5SharedRigs* Rigs = nullptr;
		FAsyncCompilationNotification Notification;
		// Atomic, as a thread the engine owns reads it while the game thread, its one writer, records it.
		std::atomic<int32> NumRemainingAssets{0};
	};
}

#endif
