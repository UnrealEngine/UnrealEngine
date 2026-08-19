// Copyright Epic Games, Inc. All Rights Reserved.

#include "Promises/RigPromiseStore.h"

#include "HAL/IConsoleManager.h"

namespace UE::ControlRig::Promises
{
	static TAutoConsoleVariable<bool> CVarEnablePromises(
		TEXT("ControlRig.Promises.Enable"),
		false,
		TEXT("Enables the Promise system"));

	bool ArePromisesEnabled()
	{
		return CVarEnablePromises.GetValueOnAnyThread();
	}
}
