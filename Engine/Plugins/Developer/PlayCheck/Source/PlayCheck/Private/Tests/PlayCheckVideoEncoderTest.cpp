// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Misc/App.h"
#include "PlayCheckVideoEncoder.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "RHIResources.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

// A frame whose copy into the encoder's texture is not seen complete in time is still encoded, with a warning, and
// counted for the run's manifest. The timeout is counted with the encoder's debug setting on every second frame; four
// frames and the warm-up frame Open queues fit the frames in flight. The warm-up frame's packet must not come back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckVideoEncoderCopyTimeoutTest, "PlayCheck.VideoEncoder.CopyTimeoutStillEncodes",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FPlayCheckVideoEncoderCopyTimeoutTest::RunTest(const FString& Parameters)
{
	if (GDynamicRHI == nullptr || GUsingNullRHI || !FApp::CanEverRender())
	{
		AddInfo(TEXT("skipped: no GPU RHI, so no hardware encoder"));
		return true;
	}
	static_assert(FPlayCheckVideoEncoder::MaxFramesInFlight >= 5, "the test sends four frames at once, behind the warm-up frame");
	constexpr int32 Size = 256;
	constexpr int32 FrameCount = 4;

	FPlayCheckVideoEncoder Encoder;
	FTextureRHIRef Source;
	bool bOpened = false;
	ENQUEUE_RENDER_COMMAND(PlayCheckVideoEncoderTestOpen)(
		[&Encoder, &Source, &bOpened](FRHICommandListImmediate& RHICmdList)
		{
			FPlayCheckVideoEncoderConfig Config;
			Config.Width = Size;
			Config.Height = Size;
			Config.DebugForceCopyTimeoutEvery = 2;
			bOpened = Encoder.Open(Config);
			if (bOpened)
			{
				Source = RHICmdList.CreateTexture(FRHITextureCreateDesc::Create2D(TEXT("PlayCheckVideoEncoderTestSource"), Size, Size, PF_B8G8R8A8)
					.SetFlags(ETextureCreateFlags::ShaderResource | ETextureCreateFlags::RenderTargetable)
					.SetInitialState(ERHIAccess::SRVMask));
			}
		});
	FlushRenderingCommands();
	if (!bOpened)
	{
		// Only a machine with no hardware encoder backend is skipped; any other refusal (exhausted sessions, a driver
		// error, no worker thread) is a failure.
		if (Encoder.HasNoHardwareBackend())
		{
			AddWarning(FString::Printf(TEXT("skipped: %s"), *Encoder.GetLastError()));
			return true;
		}
		AddError(FString::Printf(TEXT("the encoder did not open: %s"), *Encoder.GetLastError()));
		return false;
	}

	// The forced timeouts are told by their own warning, logged once whatever else times out. A copy that really did not
	// land in time (a loaded GPU) is legitimate here too: it adds to the count and has its own warning, which is ignored.
	AddExpectedMessagePlain(TEXT("counted as timed out by capture.RealtimeDebugForceCopyTimeoutEvery"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("a frame's copy did not complete within"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
	AddExpectedMessagePlain(TEXT("warm-up frame's upload did not complete within"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
	AddExpectedMessage(TEXT("and [0-9]+ were encoded though their copy had not completed"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	// Frames at 0, 33, 66 and 100 ms; the second and fourth are counted as timed out.
	TArray<bool> Sent;
	ENQUEUE_RENDER_COMMAND(PlayCheckVideoEncoderTestSend)(
		[&Encoder, &Source, &Sent](FRHICommandListImmediate&)
		{
			for (int32 Index = 0; Index < FrameCount; ++Index)
			{
				Sent.Add(Encoder.SendFrame(Source, Index / 30.0, Index == 0));
			}
		});
	Encoder.Flush();
	const int32 CopyTimeouts = Encoder.GetCopyTimeoutCount();

	TArray<FPlayCheckVideoPacket> Packets;
	Encoder.ReceivePackets(Packets);
	Encoder.Close();
	ENQUEUE_RENDER_COMMAND(PlayCheckVideoEncoderTestRelease)(
		[&Source](FRHICommandListImmediate&)
		{
			Source.SafeRelease();
		});
	FlushRenderingCommands();

	TestEqual(TEXT("frames sent"), Sent.Num(), FrameCount);
	TestFalse(TEXT("every frame was queued (none hit the frames-in-flight limit)"), Sent.Contains(false));
	TestTrue(FString::Printf(TEXT("copies counted as timed out (%d) include the 2 forced ones"), CopyTimeouts), CopyTimeouts >= 2);
	if (TestEqual(TEXT("a packet for every frame, timed out or not, and none for the warm-up frame"), Packets.Num(), FrameCount))
	{
		const uint32 ExpectedTimestampsMs[] = { 0u, 33u, 66u, 100u };
		for (int32 Index = 0; Index < FrameCount; ++Index)
		{
			TestEqual(FString::Printf(TEXT("packet %d is frame %d's"), Index, Index), Packets[Index].TimestampMs, ExpectedTimestampsMs[Index]);
		}
		TestTrue(TEXT("the first frame is a keyframe"), Packets[0].bKeyframe);
		// The encoder writes the SPS only with its session's first keyframe, the discarded warm-up frame's; the muxer
		// refuses a first keyframe without one.
		bool bFirstHasSps = false;
		const TArray<uint8>& First = Packets[0].Data;
		for (int32 Index = 0; Index + 3 < First.Num(); ++Index)
		{
			if (First[Index] == 0 && First[Index + 1] == 0 && First[Index + 2] == 1 && (First[Index + 3] & 0x1F) == 7)
			{
				bFirstHasSps = true;
				break;
			}
		}
		TestTrue(TEXT("the first packet carries the stream's SPS"), bFirstHasSps);
	}
	return true;
}

#endif
