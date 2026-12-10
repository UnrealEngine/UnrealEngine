// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlatformWriteMonitorProvider.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/UnrealMathUtility.h"

#if !UE_BUILD_SHIPPING

namespace MockWriteMonitor
{
	constexpr int32 MockProfileMax = 4;

	int32 GMockProfile = MockProfileMax;
	static FAutoConsoleVariableRef CVarMockProfile(
		TEXT("PlatformWrite.Mock.Profile"),
		GMockProfile,
		TEXT("Mock write monitor profile. 0=Unlimited 1=Relaxed 2=Moderate 3=Strict 4=Very Strict"));

	float GBytesConsumedFraction = 0.5f;
	static FAutoConsoleVariableRef CVarBytesConsumedFraction(
		TEXT("PlatformWrite.Mock.BytesConsumedFraction"),
		GBytesConsumedFraction,
		TEXT("Fraction of mock byte budget consumed per window. 0=never depletes 1=fully depletes by window end >1=depletes before window end"));

	float GOpsConsumedFraction = 0.8f;
	static FAutoConsoleVariableRef CVarOpsConsumedFraction(
		TEXT("PlatformWrite.Mock.OpsConsumedFraction"),
		GOpsConsumedFraction,
		TEXT("Fraction of mock ops budget consumed per window. 0=never depletes 1=fully depletes by window end >1=depletes before window end"));

	bool GMockRollingWindow = true;
	static FAutoConsoleVariableRef CVarMockRollingWindow(
		TEXT("PlatformWrite.Mock.RollingWindow"),
		GMockRollingWindow,
		TEXT("Rolling window: remaining ramps to steady-state over the first window, then stays constant. Fixed window: remaining depletes then resets at window end."));


	class FMockPlatformWriteMonitorProvider : public IPlatformWriteMonitorProvider
	{
	public:
		FMockPlatformWriteMonitorProvider()
		{
			WindowStartTime = FPlatformTime::Seconds();
		}

		virtual FPlatformWriteInfo GetLatestWriteInfo() override
		{
			constexpr uint64 MiB = 1024 * 1024;


			// ... get the limits from the selected profile ...
			//
			const int32 Profile = FMath::Clamp(GMockProfile, 0, MockProfileMax);
			uint32 WindowSeconds = 10 * 60; // 10 min
			uint64 ByteLimit     = 0;       // unlimited
			uint32 OpsLimit      = 0;       // unlimited
			switch (Profile)
			{
				default:
				case 0: // Unlimited
				{
				}
				break;

				case 1: // Relaxed
				{
					ByteLimit = 2048 * MiB; // ~200 MiB/min
				}
				break;

				case 2: // Moderate
				{
					ByteLimit = 1024 * MiB; // ~100 MiB/min
				}
				break;

				case 3: // Strict
				{
					ByteLimit = 512 * MiB; // ~50 MiB/min
					OpsLimit  = 1024;      // ~100 ops/min
				}
				break;

				case 4: // Very Strict
				{
					ByteLimit = 128 * MiB; // ~13 MiB/min
					OpsLimit  = 256;       // ~25 ops/min
				}
				break;
			}

			// ... compute how far through our window we are ...
			//
			const double Now = FPlatformTime::Seconds();
			uint64 WindowRemainingMS = 0;
			double Progress = 0.0;
			if (GMockRollingWindow)
			{
				// rolling window: budget ramps to steady-state over first window, then remains constant
				WindowRemainingMS = WindowSeconds * 1000ULL; // fixed
				Progress          = FMath::Min((Now - WindowStartTime) / WindowSeconds, 1.0); // 0..1 through first window, clamped
			}
			else
			{
				// fixed window: budget depletes over window then resets
				WindowRemainingMS = (uint64)((WindowSeconds - FMath::Fmod(Now - WindowStartTime, WindowSeconds)) * 1000.0); // wraps
				Progress          = 1.0 - (double)WindowRemainingMS / (WindowSeconds * 1000ULL); // 0..1 through window, wrapping
			}

			// ... fill in the results using the simulated usage ...
			//
			FPlatformWriteInfo Result;
			Result.WindowMS = WindowSeconds * 1000ULL;
			if (ByteLimit > 0)
			{
				const double BytesUsedFraction       = GBytesConsumedFraction * Progress;
				const double BytesRemainingFraction  = 1.0 - FMath::Clamp(BytesUsedFraction, 0.0, 1.0);

				Result.ByteLimit      = ByteLimit;
				Result.BytesRemaining = (uint64)(ByteLimit * BytesRemainingFraction);
				if (WindowRemainingMS > 0)
				{
					Result.AdvisedBytesPerSec = Result.BytesRemaining * 1000 / WindowRemainingMS;
					Result.MaxBytesPerSec     = Result.AdvisedBytesPerSec; // no burst available in the mock provider as there's no real platform feedback
				}

				const double BytePercentUsed = BytesUsedFraction * 100.0;
				Result.ByteQuota = (BytePercentUsed > 100.0) ? EPlatformWriteQuota::Exceeded
				                 : (BytePercentUsed >= 95.0)  ? EPlatformWriteQuota::Caution
				                 :                              EPlatformWriteQuota::Normal;
			}
			if (OpsLimit > 0)
			{
				const double OpsUsedFraction      = GOpsConsumedFraction * Progress;
				const double OpsRemainingFraction = 1.0 - FMath::Clamp(OpsUsedFraction, 0.0, 1.0);

				Result.OpsLimit     = OpsLimit;
				Result.OpsRemaining = (uint32)(OpsLimit * OpsRemainingFraction);
				if (WindowRemainingMS > 0)
				{
					Result.AdvisedOpsPerMin = (uint32)(Result.OpsRemaining * 60000ULL / WindowRemainingMS);
				}

				const double OpsPercentUsed = OpsUsedFraction * 100.0;
				Result.OpsQuota = (OpsPercentUsed > 100.0) ? EPlatformWriteQuota::Exceeded
				                : (OpsPercentUsed >= 95.0)  ? EPlatformWriteQuota::Caution
				                :                             EPlatformWriteQuota::Normal;
			}

			return Result;
		}

		virtual void GetDebugLines(TArray<FString>& OutLines) override
		{
			static const TCHAR* ProfileNames[] =
			{
				TEXT("Unlimited"),
				TEXT("Relaxed"),
				TEXT("Moderate"),
				TEXT("Strict"),
				TEXT("Very Strict"),
			};
			static_assert(UE_ARRAY_COUNT(ProfileNames) == MockProfileMax + 1, "ProfileNames must have one entry per mock profile");

			const int32 Profile = FMath::Clamp(GMockProfile, 0, MockProfileMax);
			OutLines.Add(FString::Printf(TEXT("Platform write: USING MOCK PROFILE (%s using a %s window)"),
				ProfileNames[Profile],
				GMockRollingWindow ? TEXT("rolling") : TEXT("fixed")
			));
		}

	private:
		double WindowStartTime = 0.0;
	};


	IPlatformWriteMonitorProvider* CreateMockProvider()
	{
		return new FMockPlatformWriteMonitorProvider();
	}

} // namespace MockWriteMonitor

#endif // !UE_BUILD_SHIPPING
