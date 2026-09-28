// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/TaskGraphInterfaces.h"
#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "ToolsetCore/ToolsetPermissionProvider.h"
#include "MediaTestUtils.generated.h"

UCLASS(Hidden)
class UTestMediaPermissionProvider final : public UObject, public IToolsetPermissionProvider
{
	GENERATED_BODY()
public:
	virtual TArray<FString> GetGrantedRoles() const override
	{
		return {};
	}

	virtual bool IsRestricted() const override
	{
		return bRestricted;
	}

	bool bRestricted = false;
};

namespace UE::MediaToolset::Tests
{
	inline bool WaitForCompletion(FAutomationTestBase& Test, UAsyncFunctionResult* Result)
	{
		if (!Test.TestNotNull(TEXT("Async result"), Result))
		{
			return false;
		}
		const double Deadline = FPlatformTime::Seconds() + 10.0;
		while (!Result->bIsComplete && FPlatformTime::Seconds() < Deadline)
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FTSTicker::GetCoreTicker().Tick(0.01f);
			FPlatformProcess::SleepNoStats(0.001f);
		}
		return Test.TestTrue(TEXT("Async result completed"), Result->bIsComplete);
	}

	/** Authored 256x144 H.264: five seconds at 5 fps, red/green/blue/yellow/white bands. */
	TArray<uint8> GetFiveColorVideo();
	TArray<uint8> GetVideoWithAudio();
	TArray<uint8> GetCorruptVideo();
}
