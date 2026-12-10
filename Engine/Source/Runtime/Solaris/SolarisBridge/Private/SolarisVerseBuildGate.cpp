// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SolarisVerseBuildGate.h"

namespace
{
	int32 GHoldRefCount = 0;
	TArray<TPair<FDelegateHandle, FSolarisVerseBuildGate::FHoldPredicate>> GHoldPredicates;

	bool AnyPredicateHeld()
	{
		for (const TPair<FDelegateHandle, FSolarisVerseBuildGate::FHoldPredicate>& Entry : GHoldPredicates)
		{
			if (Entry.Value.IsBound() && Entry.Value.Execute())
			{
				return true;
			}
		}
		return false;
	}
}

FSolarisVerseBuildGate::FOnAllHoldsReleased FSolarisVerseBuildGate::OnAllHoldsReleased;

FSolarisVerseBuildHold FSolarisVerseBuildGate::AcquireHold()
{
	AddRef();
	return FSolarisVerseBuildHold(/*bInHeld*/ true);
}

FDelegateHandle FSolarisVerseBuildGate::RegisterHoldPredicate(FHoldPredicate Predicate)
{
	check(IsInGameThread());
	FDelegateHandle Handle = Predicate.GetHandle();
	GHoldPredicates.Emplace(Handle, MoveTemp(Predicate));
	return Handle;
}

void FSolarisVerseBuildGate::UnregisterHoldPredicate(FDelegateHandle Handle)
{
	check(IsInGameThread());
	GHoldPredicates.RemoveAll([Handle](const TPair<FDelegateHandle, FHoldPredicate>& Entry) { return Entry.Key == Handle; });
}

bool FSolarisVerseBuildGate::IsHeld()
{
	return GHoldRefCount > 0 || AnyPredicateHeld();
}

void FSolarisVerseBuildGate::NotifyPredicateSourceMayHaveReleased()
{
	BroadcastIfReleased();
}

void FSolarisVerseBuildGate::AddRef()
{
	// Unsynchronized statics; all mutation must be game-thread.
	check(IsInGameThread());
	++GHoldRefCount;
}

void FSolarisVerseBuildGate::ReleaseRef()
{
	check(IsInGameThread());
	check(GHoldRefCount > 0);
	--GHoldRefCount;
	BroadcastIfReleased();
}

void FSolarisVerseBuildGate::BroadcastIfReleased()
{
	if (!IsHeld())
	{
		OnAllHoldsReleased.Broadcast();
	}
}

FSolarisVerseBuildHold::~FSolarisVerseBuildHold()
{
	Release();
}

void FSolarisVerseBuildHold::Release()
{
	if (bHeld)
	{
		bHeld = false;
		FSolarisVerseBuildGate::ReleaseRef();
	}
}
