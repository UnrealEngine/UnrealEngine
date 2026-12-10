// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/Core/Misc/DDoSDetection.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

namespace UE::Net::DDoSDetectionTests
{
	/** Detection that is on without config, with one state that has no quotas */
	class FDDoSDetectionForTest : public FDDoSDetection
	{
	public:
		FDDoSDetectionForTest()
		{
			SetMaxTickRate(30);
			bDDoSDetection = true;
			// InitConfig sets this limit, which stops the warning logs of each frame
			DDoSLogSpamLimit = 64;
			DetectionSeverity.AddDefaulted();
			CounterPerSecHistory.SetNum(1);
		}

		int32 GetFramePacketCount() const
		{
			return NonConnPacketCounter - StartFramePacketCount;
		}

		double GetStartFrameRecvTimestamp() const
		{
			return StartFrameRecvTimestamp;
		}

		double GetEndFrameRecvTimestamp() const
		{
			return EndFrameRecvTimestamp;
		}

		int32 GetWorstFrameReceiveTimeMS() const
		{
			return WorstFrameReceiveTimeMS;
		}

		/** PreFrameReceive applies the state's limits, so call these after it */
		void SetPacketLimitPerFrame(int32 Limit)
		{
			PacketLimitPerFrame = Limit;
		}

		void SetNetConnPacketTimeLimitMSPerFrame(int32 LimitMS)
		{
			NetConnPacketTimeLimitMSPerFrame = LimitMS;
		}

		/** Only the check of the state, because the test has one severity state */
		void SetActiveState(int8 State)
		{
			ActiveState = State;
		}

		/** The next receive pass then starts a new per second quota window */
		void EndPerSecQuotaWindow()
		{
			LastPerSecQuotaBegin = FPlatformTime::Seconds() - 2.0;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDDoSDetectionExtraReceivePassTest, "System.Core.Networking.DDoSDetection.ExtraReceivePass",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FDDoSDetectionExtraReceivePassTest::RunTest(const FString& Parameters)
{
	using namespace UE::Net::DDoSDetectionTests;

	// The game thread work between the passes, which is not receive time. The checks below use only lower bounds of
	// this sleep, so a descheduled test thread cannot fail them.
	constexpr double GapSeconds = 0.1;
	// A sleep can end a little early
	constexpr double MinGapSeconds = 0.9 * GapSeconds;

	FDDoSDetectionForTest Detection;

	// The world's receive pass
	const double FrameStart = FPlatformTime::Seconds();
	Detection.PreFrameReceive(1.0f / 30.0f);
	Detection.IncNonConnPacketCounter();
	Detection.IncNonConnPacketCounter();
	Detection.PostFrameReceive();
	const double FirstPassEnd = Detection.GetEndFrameRecvTimestamp();
	const double StartBeforeGap = Detection.GetStartFrameRecvTimestamp();

	FPlatformProcess::Sleep(static_cast<float>(GapSeconds));

	// The extra receive pass continues the frame
	TestTrue(TEXT("The extra pass receives below the frame's limits"), Detection.CanStartExtraFrameReceive());
	Detection.PreExtraFrameReceive();
	TestTrue(TEXT("The time quotas leave out the time between the passes"), Detection.GetStartFrameRecvTimestamp() - StartBeforeGap >= MinGapSeconds);

	Detection.IncNonConnPacketCounter();
	Detection.IncNonConnPacketCounter();
	Detection.IncNonConnPacketCounter();
	TestEqual(TEXT("The frame packet count covers both passes"), Detection.GetFramePacketCount(), 5);

	Detection.PostExtraFrameReceive();
	const double FrameElapsedMS = (FPlatformTime::Seconds() - FrameStart) * 1000.0;
	TestEqual(TEXT("The hitch detection measures from the end of the first pass"), Detection.GetEndFrameRecvTimestamp(), FirstPassEnd);
	TestTrue(FString::Printf(TEXT("The worst frame receive time counts receive time only (%d ms of a %.1f ms frame)"), Detection.GetWorstFrameReceiveTimeMS(), FrameElapsedMS),
		Detection.GetWorstFrameReceiveTimeMS() <= static_cast<int32>(FrameElapsedMS - MinGapSeconds * 1000.0) + 1);

	// The next frame starts a new frame count
	Detection.PreFrameReceive(1.0f / 30.0f);
	TestEqual(TEXT("The next frame starts at zero"), Detection.GetFramePacketCount(), 0);
	Detection.PostFrameReceive();

	{
		// The end check of the first pass reaches the frame's packet limit, which then blocks the extra pass
		FDDoSDetectionForTest LimitDetection;
		LimitDetection.PreFrameReceive(1.0f / 30.0f);
		LimitDetection.SetPacketLimitPerFrame(2);
		LimitDetection.IncNonConnPacketCounter();
		LimitDetection.IncNonConnPacketCounter();
		LimitDetection.PostFrameReceive();
		TestFalse(TEXT("The first pass blocks nothing before its end check"), LimitDetection.ShouldBlockNonConnPackets());

		TestFalse(TEXT("The extra pass at the frame's packet limit leaves the packets in the socket"), LimitDetection.CanStartExtraFrameReceive());
		LimitDetection.PreExtraFrameReceive();
		TestTrue(TEXT("The extra pass blocks non-connection packets after the frame's limit"), LimitDetection.ShouldBlockNonConnPackets());
	}

	{
		// The first pass uses up the frame's receive time for connected packets, which then blocks the extra pass
		FDDoSDetectionForTest TimeLimitDetection;
		TimeLimitDetection.PreFrameReceive(1.0f / 30.0f);
		TimeLimitDetection.SetNetConnPacketTimeLimitMSPerFrame(1);
		// A sleep can end early, so the pass waits until its receive time is past the limit
		const double PassStart = FPlatformTime::Seconds();
		while (FPlatformTime::Seconds() - PassStart < 0.005)
		{
			FPlatformProcess::Sleep(0.001f);
		}
		TimeLimitDetection.PostFrameReceive();
		TestFalse(TEXT("The first pass blocks no connected packets before a periodic check"), TimeLimitDetection.ShouldBlockNetConnPackets());

		FPlatformProcess::Sleep(static_cast<float>(GapSeconds));
		TestFalse(TEXT("The extra pass at the frame's receive time limit leaves the packets in the socket"), TimeLimitDetection.CanStartExtraFrameReceive());
		TimeLimitDetection.PreExtraFrameReceive();
		TestTrue(TEXT("The extra pass blocks connected packets after the frame's receive time limit"), TimeLimitDetection.ShouldBlockNetConnPackets());
	}

	{
		// The per second quota window ends between the passes. The frame's limits still cover both passes.
		FDDoSDetectionForTest RolloverDetection;
		RolloverDetection.PreFrameReceive(1.0f / 30.0f);
		RolloverDetection.SetPacketLimitPerFrame(2);
		RolloverDetection.IncNonConnPacketCounter();
		RolloverDetection.IncNonConnPacketCounter();
		RolloverDetection.PostFrameReceive();

		RolloverDetection.EndPerSecQuotaWindow();
		TestFalse(TEXT("The extra pass at the frame's limit in the new window leaves the packets in the socket"), RolloverDetection.CanStartExtraFrameReceive());
		RolloverDetection.PreExtraFrameReceive();
		TestEqual(TEXT("The extra pass starts a new per second window"), RolloverDetection.GetNonConnPacketCounter(), 0);
		TestEqual(TEXT("The frame packet count continues in the new window"), RolloverDetection.GetFramePacketCount(), 2);
		TestTrue(TEXT("The extra pass blocks non-connection packets after the frame's limit in the new window"), RolloverDetection.ShouldBlockNonConnPackets());
	}

	{
		// An escalated severity leaves the packets for the next frame, below the frame's limits too
		FDDoSDetectionForTest EscalatedDetection;
		EscalatedDetection.PreFrameReceive(1.0f / 30.0f);
		EscalatedDetection.PostFrameReceive();
		EscalatedDetection.SetActiveState(1);
		TestFalse(TEXT("The extra pass does not receive while the severity is escalated"), EscalatedDetection.CanStartExtraFrameReceive());
	}

	{
		// A driver whose first receive is an extra pass starts a frame, so its time quotas do not measure from zero
		FDDoSDetectionForTest FirstPassDetection;
		const double BeforePass = FPlatformTime::Seconds();
		TestTrue(TEXT("An extra pass without an earlier pass receives"), FirstPassDetection.CanStartExtraFrameReceive());
		FirstPassDetection.PreExtraFrameReceive();
		TestTrue(TEXT("An extra pass without an earlier pass starts the frame now"), FirstPassDetection.GetStartFrameRecvTimestamp() >= BeforePass);
		FirstPassDetection.PostExtraFrameReceive();
		TestTrue(TEXT("The hitch detection measures from a first extra pass"), FirstPassDetection.GetEndFrameRecvTimestamp() >= BeforePass);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
