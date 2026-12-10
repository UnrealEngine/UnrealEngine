// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"

/**
 * Neutral gate that lets any subsystem defer incremental Verse build while it is batch-loading
 * plugins, so many plugin loads coalesce into a single build instead of one build per plugin.
 *
 * This is agnostic to who holds or why: it only asks IsHeld() before building and drains the deferred
 * plugins when OnAllHoldsReleased fires. Two independent source styles are supported and may overlap:
 *  - RAII holds (AcquireHold): a caller that owns discrete in-flight work holds a token for its lifetime.
 *  - Predicate sources (RegisterHoldPredicate): a caller that already tracks its own "loading" state exposes
 *    it without a token. Used where the caller's counter has other consumers too.
 *
 * The gate is held while (any RAII holds are live) OR (any registered predicate returns true). OnAllHoldsReleased
 * fires on the transition to fully-released, i.e. the last RAII hold drops while no predicate reports loading.
 * Game-thread only.
 */
struct FSolarisVerseBuildHold;

struct FSolarisVerseBuildGate
{
	DECLARE_MULTICAST_DELEGATE(FOnAllHoldsReleased);
	DECLARE_DELEGATE_RetVal(bool, FHoldPredicate);

	/** Acquire a hold for discrete in-flight work; the returned token releases it on destruction (or Release()). */
	[[nodiscard]] static SOLARISBRIDGE_API FSolarisVerseBuildHold AcquireHold();

	/** Register a caller-owned "am I loading?" predicate. Returns a handle to unregister. */
	static SOLARISBRIDGE_API FDelegateHandle RegisterHoldPredicate(FHoldPredicate Predicate);
	static SOLARISBRIDGE_API void UnregisterHoldPredicate(FDelegateHandle Handle);

	/** True while any RAII hold is live or any registered predicate reports loading. */
	static SOLARISBRIDGE_API bool IsHeld();

	/** A predicate source calls this when its own state may have gone released (e.g. its counter hit zero); fires
	 *  OnAllHoldsReleased if the gate is now fully released. RAII holds do this automatically on destruction. */
	static SOLARISBRIDGE_API void NotifyPredicateSourceMayHaveReleased();

	/** Fires when the gate transitions to fully released; Solaris subscribes to drain the coalesced build. */
	static SOLARISBRIDGE_API FOnAllHoldsReleased OnAllHoldsReleased;

private:
	friend struct FSolarisVerseBuildHold;
	static SOLARISBRIDGE_API void AddRef();
	static SOLARISBRIDGE_API void ReleaseRef();
	static SOLARISBRIDGE_API void BroadcastIfReleased();
};

/** RAII token from FSolarisVerseBuildGate::AcquireHold. Move-only; releases its hold once on destruction. */
struct FSolarisVerseBuildHold
{
	FSolarisVerseBuildHold() = default;
	SOLARISBRIDGE_API ~FSolarisVerseBuildHold();

	FSolarisVerseBuildHold(FSolarisVerseBuildHold&& Other) noexcept { bHeld = Other.bHeld; Other.bHeld = false; }
	FSolarisVerseBuildHold& operator=(FSolarisVerseBuildHold&& Other) noexcept
	{
		if (this != &Other) { Release(); bHeld = Other.bHeld; Other.bHeld = false; }
		return *this;
	}
	FSolarisVerseBuildHold(const FSolarisVerseBuildHold&) = delete;
	FSolarisVerseBuildHold& operator=(const FSolarisVerseBuildHold&) = delete;

	/** Release early; idempotent. */
	SOLARISBRIDGE_API void Release();

	bool IsValid() const { return bHeld; }

private:
	friend struct FSolarisVerseBuildGate;
	explicit FSolarisVerseBuildHold(bool bInHeld) : bHeld(bInHeld) {}
	bool bHeld = false;
};
