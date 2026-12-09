// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/Function.h"

#if !UE_BUILD_SHIPPING

namespace UE::MTF
{
	// Test seams over the worker endpoint's op deferral. Game thread only.
	// Runs the op inline, or queues it behind the deferred ops while a PostLoad is routing, as RunOpOnGameThread does once its task reaches the game thread.
	MODULARTESTFRAMEWORK_API void RunOrDeferOpForTest(TFunction<void()> RunOp);

	// The body the worker hands the frame schedule queue for RunOp (bAcked: the op was parked and acked). Running it goes through RunOrDeferOpForTest's path.
	MODULARTESTFRAMEWORK_API TFunction<void()> MakeScheduledOpBodyForTest(TFunction<void()> RunOp, bool bAcked);

	// True while an acked scheduled op runs; a RunOp reads it to see whether its final reply would go out reliable.
	MODULARTESTFRAMEWORK_API bool IsRunningAckedOpForTest();

	// The seconds a deferral ack carries: TimeoutSeconds when set, else a frame-only wait as TimeoutFrames x max(frame time, 1/60 s), else 0 (no cap).
	MODULARTESTFRAMEWORK_API double GetDeferAckSecondsForTest(double TimeoutSeconds, int64 TimeoutFrames);

	// Runs the queued ops in order, as the next core tick does.
	MODULARTESTFRAMEWORK_API void DrainDeferredOpsForTest();

	// The next op reply this worker sends (the calling op's own, when an op calls it) goes out twice; the second copy reaches the controller as a duplicate of an op no longer pending.
	MODULARTESTFRAMEWORK_API void SendNextOpReplyTwiceForTest();
}

#endif
