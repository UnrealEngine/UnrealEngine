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

bool FRigPromiseStore::operator==(const FRigPromiseStore& InOther) const
{
	const auto ArePromiseArraysIdentical = [](const TArray<FRigPromise>& FirstArray, const TArray<FRigPromise>& SecondArray)
		{
			if (FirstArray.Num() != SecondArray.Num())
			{
				return false;
			}

			// A store carries no meaningful order, so each promise is matched off rather than compared by index.
			TArray<FRigPromise> Unmatched(SecondArray);
			for (const FRigPromise& FirstPromise : FirstArray)
			{
				if (Unmatched.RemoveSingle(FirstPromise) == 0)
				{
					return false;
				}
			}

			return true;
		};

	return
		ArePromiseArraysIdentical(TenablePromises, InOther.TenablePromises) &&
		ArePromiseArraysIdentical(UntenablePromises, InOther.UntenablePromises);
}
