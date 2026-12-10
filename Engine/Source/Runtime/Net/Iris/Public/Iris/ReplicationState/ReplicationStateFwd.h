// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Net/Core/NetHandle/NetHandle.h"

namespace UE::Net
{

namespace Private
{
	struct FReplicationStateHeaderAccessor;
}

/**
 * A ReplicationState always contains a ReplicationStateHeader which binds the state to the replicated object it belongs to
 */
struct FReplicationStateHeader
{
	/** Bits of the id a state is bound with. */
	static constexpr uint32 BoundIdBits = 62U;

	FReplicationStateHeader() : BoundId(0), bInitStateIsDirty(0), bStateIsDirty(0) {}

	/** Returns true if the state is bound to a replicated object */
	bool IsBound() const { return BoundId != 0; }

private:
	friend Private::FReplicationStateHeaderAccessor;

	// The push id of the state's owner, or the NetHandle id of the replicated object if the owner has no dirty tracker slot
	uint64 BoundId : BoundIdBits;
	// Init state doesn't use changemasks, instead we have a reserved bit here
	uint64 bInitStateIsDirty : 1;
	// Track whether any state is dirty.
	uint64 bStateIsDirty : 1;
};

static_assert(FNetHandle::IdBits <= FReplicationStateHeader::BoundIdBits, "NetHandle ids must fit in the bound id of a replication state header.");

namespace Private
{

/** 
 * Internal access, should only be used by internal code
 */
struct FReplicationStateHeaderAccessor
{
	static uint64 GetBoundId(const FReplicationStateHeader& Header) { return Header.BoundId; }
	static bool GetIsInitStateDirty(const FReplicationStateHeader& Header) { return Header.bInitStateIsDirty; }
	static bool GetIsStateDirty(const FReplicationStateHeader& Header) { return Header.bStateIsDirty; }

	static void MarkInitStateDirty(FReplicationStateHeader& Header) { Header.bInitStateIsDirty = true; }
	static void MarkStateDirty(FReplicationStateHeader& Header) { Header.bStateIsDirty = true; }

	/** Clears both state and init state dirtiness. */
	static void ClearAllStateIsDirty(FReplicationStateHeader& Header)
	{ 
		Header.bInitStateIsDirty = false;
		Header.bStateIsDirty = false;
	}

	/** Binds the state with a push id or a NetHandle id, or unbinds it with 0. */
	static void SetBoundId(FReplicationStateHeader& Header, uint64 BoundId) { Header.BoundId = BoundId; }
};

}

}
