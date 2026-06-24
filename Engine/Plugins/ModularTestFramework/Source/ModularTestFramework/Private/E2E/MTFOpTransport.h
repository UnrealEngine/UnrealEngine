// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IMessageContext.h"

class FMTFWireSession;

// Private transport payload for UMTF{Server,Client}OpHandler's proxy state. Kept out of
// the public handler header so test plugins don't inherit a Messaging dependency.

struct FMTFOpTransport
{
	FMTFWireSession* WireSession = nullptr;
	FMessageAddress WorkerAddress;

	FMTFOpTransport(FMTFWireSession* InSession, const FMessageAddress& InAddress)
		: WireSession(InSession)
		, WorkerAddress(InAddress)
	{
	}
};
