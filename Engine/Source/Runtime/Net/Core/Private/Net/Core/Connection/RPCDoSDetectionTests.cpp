// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Net/Core/Connection/RPCDoSDetection.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

namespace UE::Net::RPCDoSDetectionTests
{
	/** One received packet that holds NumRPCs RPCs */
	static void ReceivePacket(FRPCDoSDetection& Detection, const int32 NumRPCs, const double TimeSeconds)
	{
		static const FName TestRPCName(TEXT("RPCDoSDetectionTestRPC"));

		Detection.PreReceivedPacket(TimeSeconds);

		for (int32 Index = 0; Index < NumRPCs; ++Index)
		{
			Detection.LightweightReceivedRPC(nullptr, TestRPCName);
			Detection.PostReceivedRPC();
		}

		Detection.PostReceivedPacket(TimeSeconds);
	}

	struct FDetectionState
	{
		int32 FrameRPCs = 0;
		int32 SecondRPCs = 0;
		bool bHitchSuspended = false;
	};

	static FDetectionState GetState(const FRPCDoSDetection& Detection)
	{
		FDetectionState State;
		Detection.GetStateForTest(State.FrameRPCs, State.SecondRPCs, State.bHitchSuspended);
		return State;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRPCDoSDetectionResumeTest, "System.Core.Networking.RPCDoSDetection.ResumeTickDispatch",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRPCDoSDetectionResumeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Net::RPCDoSDetectionTests;

	constexpr int32 HitchTimeQuotaMS = 500;
	const double StartTime = FPlatformTime::Seconds();

	{
		FRPCDoSDetection Detection;
		Detection.EnableForTest(HitchTimeQuotaMS);

		// The world's receive pass
		Detection.PreTickDispatch(StartTime);
		ReceivePacket(Detection, 3, StartTime);
		Detection.PostTickDispatch();
		TestEqual(TEXT("The first pass adds its RPCs to the second"), GetState(Detection).SecondRPCs, 3);

		// The extra receive pass reopens the frame
		Detection.ResumeTickDispatch(StartTime + 0.01);
		FDetectionState State = GetState(Detection);
		TestEqual(TEXT("The reopened frame holds the first pass's RPCs"), State.FrameRPCs, 3);
		TestFalse(TEXT("A short gap does not suspend the detection"), State.bHitchSuspended);

		ReceivePacket(Detection, 2, StartTime + 0.01);
		TestEqual(TEXT("The per-frame count covers both passes"), GetState(Detection).FrameRPCs, 5);

		Detection.PostTickDispatch();
		TestEqual(TEXT("The second counts each RPC once"), GetState(Detection).SecondRPCs, 5);

		// The next frame starts a new frame count
		Detection.PreTickDispatch(StartTime + 0.02);
		TestEqual(TEXT("The next frame starts at zero"), GetState(Detection).FrameRPCs, 0);
		ReceivePacket(Detection, 1, StartTime + 0.02);
		Detection.PostTickDispatch();
		TestEqual(TEXT("The second keeps counting"), GetState(Detection).SecondRPCs, 6);
	}

	{
		// A stall between the passes queues packets, so the extra pass suspends the detection like a stall between frames
		FRPCDoSDetection Detection;
		Detection.EnableForTest(HitchTimeQuotaMS);

		Detection.PreTickDispatch(StartTime);
		ReceivePacket(Detection, 1, StartTime);
		Detection.PostTickDispatch();

		Detection.ResumeTickDispatch(StartTime + 2.0 * HitchTimeQuotaMS / 1000.0);
		TestTrue(TEXT("A long gap suspends the detection"), GetState(Detection).bHitchSuspended);

		ReceivePacket(Detection, 2, StartTime + 2.0 * HitchTimeQuotaMS / 1000.0);
		TestEqual(TEXT("A suspended detection does not count RPCs"), GetState(Detection).FrameRPCs, 1);
		Detection.PostTickDispatch();
	}

	{
		// An empty extra pass empties the socket, so the next frame measures its gap from that pass
		FRPCDoSDetection Detection;
		Detection.EnableForTest(HitchTimeQuotaMS);
		const double QuotaSeconds = HitchTimeQuotaMS / 1000.0;

		Detection.PreTickDispatch(StartTime);
		ReceivePacket(Detection, 1, StartTime);
		Detection.PostTickDispatch();

		Detection.ResumeTickDispatch(StartTime + 0.6 * QuotaSeconds);
		Detection.PostTickDispatch();
		TestFalse(TEXT("The extra pass is within the quota"), GetState(Detection).bHitchSuspended);

		Detection.PreTickDispatch(StartTime + 1.2 * QuotaSeconds);
		TestFalse(TEXT("The next frame measures from the extra pass"), GetState(Detection).bHitchSuspended);
		Detection.PostTickDispatch();
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
