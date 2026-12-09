// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

// Game thread op running shared by MTFWorkerEndpoint.cpp and MTFWorkerDeferredOps.cpp.
namespace UE::MTF::Private
{
	void RunOpOnGameThread(TFunction<void()> RunOp);

	// Runs the op inline, or queues it while a PostLoad is routing; later ops queue behind a queued one.
	void RunOrDeferOp(TFunction<void()> RunOp);

	void DrainDeferredOps();

	// True while an op parked for a frame schedule runs: the ack stopped the controller's resends, so its final reply must go out reliable.
	extern bool bRunningAckedOp;
}
