// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/Core/Misc/NetContext.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreMiscDefines.h"

namespace UE::Net
{

bool FNetContext::bIsInRPCStack = false;
int32 FNetContext::ReceivedServerFrameStamp = INDEX_NONE;

FScopedNetContextRPC::FScopedNetContextRPC()
{
	FNetContext::bIsInRPCStack = true;
}

FScopedNetContextRPC::~FScopedNetContextRPC()
{
	checkSlow(FNetContext::bIsInRPCStack); // Cannot have two remote rpc stacked on top of each other
	FNetContext::bIsInRPCStack = false;
}

FScopedNetContextServerFrameStamp::FScopedNetContextServerFrameStamp(int32 ServerFrameStamp)
	: PreviousServerFrameStamp(FNetContext::ReceivedServerFrameStamp)
{
	FNetContext::ReceivedServerFrameStamp = ServerFrameStamp;
}

FScopedNetContextServerFrameStamp::~FScopedNetContextServerFrameStamp()
{
	FNetContext::ReceivedServerFrameStamp = PreviousServerFrameStamp;
}

} // end namespace UE::Net

