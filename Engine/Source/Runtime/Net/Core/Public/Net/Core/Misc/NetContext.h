// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/PlatformMisc.h"

// Forward declarations
namespace UE::Net::Private
{
	class FNetRPC;
	class FReplicationReader;
}
class FObjectReplicator;

namespace UE::Net
{

/** Stateless class that provides misc network context information */
class FNetContext
{
public:
	
	/** 
	* Tells true if we are inside code executed from a remote RPC.
	* Will be false if the RPC is executed locally.
	*/
	static bool IsInsideNetRPC() { return bIsInRPCStack; }

	/**
	* Server frame stamp of the received root object batch whose callbacks (OnReps, PostNetReceive, RPCs, NetInit) are executing.
	* The stamp covers the root object and all its subobjects.
	* INDEX_NONE outside those callbacks, or when the root object does not replicate a server frame stamp.
	*/
	static int32 GetReceivedServerFrameStamp() { return ReceivedServerFrameStamp; }

private:

	friend class FScopedNetContextRPC;
	friend class FScopedNetContextServerFrameStamp;

	FNetContext() = delete;
	~FNetContext() = delete;

	static NETCORE_API bool bIsInRPCStack;
	static NETCORE_API int32 ReceivedServerFrameStamp;
};


/** Used by friendly class to set the right network context */
class FScopedNetContextRPC
{
private:

	// Only friend class are allowed to push the net context
	friend UE::Net::Private::FNetRPC;
	friend FObjectReplicator;
	
	NETCORE_API FScopedNetContextRPC();
	NETCORE_API ~FScopedNetContextRPC();
};

/** Exposes a received server frame stamp through FNetContext for the lifetime of the scope */
class FScopedNetContextServerFrameStamp
{
private:

	friend UE::Net::Private::FReplicationReader;

	NETCORE_API explicit FScopedNetContextServerFrameStamp(int32 ServerFrameStamp);
	NETCORE_API ~FScopedNetContextServerFrameStamp();

	int32 PreviousServerFrameStamp;
};

} // end namespace UE::Net
