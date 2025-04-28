// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Common/UdpSocketReceiver.h"

#include "HAL/PlatformProcess.h"

#include <atomic>

/**
 * Same as FUdpSocketReceiver but with a function that blocks while inside Run(),
 * which is useful when making sure it is safe to destroy the underlying sockets.
 */
class FLiveLinkOpenTrackIOUdpSocketReceiver
	: public FUdpSocketReceiver
{
	using Super = FUdpSocketReceiver;

public:

	FLiveLinkOpenTrackIOUdpSocketReceiver(FSocket* InSocket, const FTimespan& InWaitTime, const TCHAR* InThreadName)
		: Super(InSocket, InWaitTime, InThreadName)
	{
	}

public:

	//~ FRunnable interface Begin
	virtual uint32 Run() override
	{
		bIsRunning = true;

		uint32 RetVal = 0;

		if (!bDoNotRunEverAgain)
		{
			RetVal = Super::Run();
		}

		bIsRunning = false;

		return RetVal;
	}
	//~ FRunnable interface End

	/** 
	 * Blocks while inside Super::Run(). Call before destroying the sockets. 
	 * Note: It won't be possible to ever Super::Run() after this call.
	 */
	void WaitForStop()
	{
		// We call stop just in case the user didn't, in which case we'd spin forever.
		Stop();

		// This flag will prevent entering Super::Run() even after WaitForStop() returns.
		bDoNotRunEverAgain = true;

		while (bIsRunning)
		{
			FPlatformProcess::SleepNoStats(2e-3); // 2 ms
		}
	}

private:

	/** Flag to determine if it is currently inside Super::Run() */
	std::atomic<bool> bIsRunning = false;

	/** Flag to avoid a posible race condition of WaitForStop called before Super::Run() enters */
	std::atomic<bool> bDoNotRunEverAgain = false;
};
