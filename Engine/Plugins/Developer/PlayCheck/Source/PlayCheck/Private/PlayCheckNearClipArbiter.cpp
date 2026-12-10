// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckNearClipArbiter.h"
#include "PlayCheckCameraDirectorSubsystem.h"
#include "PlayCheckModule.h"
#include "RenderCore.h"
#include "Algo/AnyOf.h"

bool FPlayCheckNearClipArbiter::Acquire(const UPlayCheckCameraDirectorSubsystem& Owner, const int32 PlayerNumber, const float NearClip,
	const TConstArrayView<const UPlayCheckCameraDirectorSubsystem*> SameCall, FString& OutError)
{
	check(IsInGameThread());
	// Compared by object identity, not validity: a director releases from Deinitialize, mid-teardown.
	const TWeakObjectPtr<const UPlayCheckCameraDirectorSubsystem> OwnerPointer(&Owner);
	const bool bFirstHolder = Holders.IsEmpty();
	if (bFirstHolder)
	{
		Baseline = GNearClippingPlane;
		UE_LOGF(LogPlayCheck, Log,
			"near clip: player %d's shot is the first to take the engine-wide near-clipping-plane global; recorded its baseline of %f",
			PlayerNumber, Baseline);
	}
	else
	{
		const FHolder* const OtherHolder = Holders.FindByPredicate([&OwnerPointer, SameCall](const FHolder& Holder)
		{
			const bool bInSameCall = Algo::AnyOf(SameCall, [&Holder](const UPlayCheckCameraDirectorSubsystem* const Director)
			{
				return Holder.Owner == TWeakObjectPtr<const UPlayCheckCameraDirectorSubsystem>(Director);
			});
			return Holder.Owner != OwnerPointer && !bInSameCall;
		});
		if (OtherHolder != nullptr && !FMath::IsNearlyEqual(Applied, NearClip, SameValueTolerance))
		{
			OutError = FString::Printf(TEXT("the near clip plane is one engine-wide value: player %d's shot holds %g, so player %d cannot use %g until it releases"),
				OtherHolder->PlayerNumber, Applied, PlayerNumber, NearClip);
			UE_LOGF(LogPlayCheck, Warning, "near clip: refused -- %ls", *OutError);
			return false;
		}
	}

	if (!IsHeldBy(Owner))
	{
		Holders.Add({ OwnerPointer, PlayerNumber });
		if (!bFirstHolder)
		{
			UE_LOGF(LogPlayCheck, Log, "near clip: player %d's shot joins at %f; %d shot(s) now hold it", PlayerNumber, Applied, Holders.Num());
		}
	}
	// Written only when the value changes: a per-call rewrite would make the restore's ownership check meaningless.
	if (bFirstHolder || !FMath::IsNearlyEqual(Applied, NearClip, SameValueTolerance))
	{
		// The typed setter, never a bare assignment to GNearClippingPlane: it also enqueues the render command that
		// keeps GNearClippingPlane_RenderThread in step (RenderCore.cpp).
		SetNearClipPlaneGlobals(NearClip);
		Applied = NearClip;
		UE_LOGF(LogPlayCheck, Log, "near clip: the engine-wide near-clipping-plane global is now %f, for player %d's shot", Applied, PlayerNumber);
	}
	return true;
}

void FPlayCheckNearClipArbiter::Release(const UPlayCheckCameraDirectorSubsystem& Owner)
{
	check(IsInGameThread());
	const TWeakObjectPtr<const UPlayCheckCameraDirectorSubsystem> OwnerPointer(&Owner);
	const int32 HolderIndex = Holders.IndexOfByPredicate([&OwnerPointer](const FHolder& Holder) { return Holder.Owner == OwnerPointer; });
	if (!ensureMsgf(HolderIndex != INDEX_NONE, TEXT("near clip: a shot released the near-clipping-plane global without holding it")))
	{
		return;
	}
	const int32 PlayerNumber = Holders[HolderIndex].PlayerNumber;
	Holders.RemoveAt(HolderIndex);
	if (!Holders.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Log, "near clip: player %d's shot released the near-clipping-plane global; %d shot(s) still hold it at %f",
			PlayerNumber, Holders.Num(), Applied);
		return;
	}

	RestoreBaseline(*FString::Printf(TEXT("player %d's shot was the last to release it"), PlayerNumber));
}

void FPlayCheckNearClipArbiter::ReleaseAll()
{
	check(IsInGameThread());
	// Every play world is cleaned up before modules unload (PIE ends first; UGameEngine::PreExit cleans up its
	// worlds), and each director releases its hold in Deinitialize, so a holder here is a director outliving the
	// module. Its own later release would reach the arbiter through check(Instance).
	if (ensureMsgf(Holders.IsEmpty(), TEXT("near clip: the PlayCheck module is shutting down while %d shot(s) still hold the near-clipping-plane global (%s)"),
		Holders.Num(), *FString::JoinBy(Holders, TEXT(", "), [](const FHolder& Holder) { return FString::Printf(TEXT("player %d"), Holder.PlayerNumber); })))
	{
		return;
	}
	Holders.Reset();
	RestoreBaseline(TEXT("the module shut down"));
}

void FPlayCheckNearClipArbiter::RestoreBaseline(const TCHAR* const Reason)
{
	// Restore the recorded baseline only while the live global still equals what PlayCheck applied; otherwise
	// another writer owns it now, and a restore would overwrite that writer mid-run.
	const float LiveNearClippingPlane = GNearClippingPlane;
	if (FMath::IsNearlyEqual(LiveNearClippingPlane, Applied))
	{
		SetNearClipPlaneGlobals(Baseline);
		UE_LOGF(LogPlayCheck, Log,
			"near clip: handed the near-clipping-plane global back to the %f the first shot found it at (it still held the %f PlayCheck applied; %ls)",
			Baseline, Applied, Reason);
	}
	else
	{
		UE_LOGF(LogPlayCheck, Warning,
			"near clip: the near-clipping-plane global is %f, not the %f PlayCheck applied, so another writer owns it and the restore to %f was SKIPPED (%ls)",
			LiveNearClippingPlane, Applied, Baseline, Reason);
	}
}

bool FPlayCheckNearClipArbiter::IsHeldBy(const UPlayCheckCameraDirectorSubsystem& Owner) const
{
	const TWeakObjectPtr<const UPlayCheckCameraDirectorSubsystem> OwnerPointer(&Owner);
	return Holders.ContainsByPredicate([&OwnerPointer](const FHolder& Holder) { return Holder.Owner == OwnerPointer; });
}
