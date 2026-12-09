// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Sensitive/SensitiveStoreWaitUtils.h"

#include "HAL/PlatformTime.h"
#include "Misc/ScopedSlowTask.h"

namespace UE::AssetProvenance::SensitiveStoreWaitUtilsDetail
{
bool WaitWithinTimeout(TFunctionRef<bool(FTimespan)> InWaitFor, const FText& InTaskText, float InTimeoutSeconds)
{
	constexpr float DialogDelaySeconds = 1.f;
	constexpr double SliceMilliseconds = 100.0;

	const double Deadline = FPlatformTime::Seconds() + InTimeoutSeconds;
	const FTimespan Slice = FTimespan::FromMilliseconds(SliceMilliseconds);

	FScopedSlowTask SlowTask(0.f, InTaskText);
	SlowTask.MakeDialogDelayed(DialogDelaySeconds);
	while (!InWaitFor(Slice))
	{
		if (FPlatformTime::Seconds() >= Deadline)
		{
			return false;
		}

		SlowTask.EnterProgressFrame(0.f);
	}

	return true;
}

Sensitivity::FSensitiveDataStoreError MakeTimeoutError(float InTimeoutSeconds)
{
	using namespace Sensitivity;

	const FString Message = FString::Printf(TEXT("The storage service did not answer within %.1f seconds. "), InTimeoutSeconds);
	return FSensitiveDataStoreError{ .ErrorCode = ESensitiveDataStoreErrorCode::Unavailable, .Message = Message };
}
}
