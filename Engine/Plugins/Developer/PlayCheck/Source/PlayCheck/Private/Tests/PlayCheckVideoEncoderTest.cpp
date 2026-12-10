// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "PlayCheckMp4Decoder.h"
#include "PlayCheckMp4Encoder.h"
#include "PlayCheckMp4Muxer.h"
#include "PlayCheckVideoEncoder.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "RHIResources.h"
#include "RHITextureInitializer.h"
#include "Tasks/Task.h"
#include "Tests/PlayCheckCaptureTestHelpers.h"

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

namespace PlayCheckVideoEncoderTest
{
	// What sending FrameCount frames in one render command, to an encoder that sleeps EncodeDelayMs over each, came to.
	struct FWaitedSends
	{
		bool bOpened = false;
		bool bNoBackend = false;
		FString OpenError;
		TArray<bool> Sent;
		TArray<double> WaitedSeconds;
		TArray<FPlayCheckVideoPacket> Packets;
	};

	FWaitedSends SendFramesOrWait(const int32 FrameCount, const int32 EncodeDelayMs, const double TimeoutSeconds)
	{
		constexpr int32 Size = 256;
		FWaitedSends Result;
		const PlayCheckCaptureTestHelpers::FScopedConsoleVariable EncodeDelay(TEXT("capture.GpuRecorderDebugEncodeDelayMs"), EncodeDelayMs);
		FPlayCheckVideoEncoder Encoder;
		FTextureRHIRef Source;
		ENQUEUE_RENDER_COMMAND(PlayCheckVideoEncoderWaitOpen)(
			[&Encoder, &Source, &Result](FRHICommandListImmediate& RHICmdList)
			{
				FPlayCheckVideoEncoderConfig Config;
				Config.Width = Size;
				Config.Height = Size;
				Result.bOpened = Encoder.Open(Config);
				if (Result.bOpened)
				{
					Source = RHICmdList.CreateTexture(FRHITextureCreateDesc::Create2D(TEXT("PlayCheckVideoEncoderWaitSource"), Size, Size, PF_B8G8R8A8)
						.SetFlags(ETextureCreateFlags::ShaderResource | ETextureCreateFlags::RenderTargetable)
						.SetInitialState(ERHIAccess::SRVMask));
				}
			});
		FlushRenderingCommands();
		if (!Result.bOpened)
		{
			Result.bNoBackend = Encoder.HasNoHardwareBackend();
			Result.OpenError = Encoder.GetLastError();
			return Result;
		}
		ENQUEUE_RENDER_COMMAND(PlayCheckVideoEncoderWaitSend)(
			[&Encoder, &Source, &Result, FrameCount, TimeoutSeconds](FRHICommandListImmediate&)
			{
				for (int32 Index = 0; Index < FrameCount; ++Index)
				{
					double Waited = 0.0;
					Result.Sent.Add(Encoder.SendFrame(Source, Index / 30.0, Index == 0, TimeoutSeconds, &Waited));
					Result.WaitedSeconds.Add(Waited);
				}
			});
		Encoder.Flush();
		Encoder.ReceivePackets(Result.Packets);
		Encoder.Close();
		ENQUEUE_RENDER_COMMAND(PlayCheckVideoEncoderWaitRelease)(
			[&Source](FRHICommandListImmediate&)
			{
				Source.SafeRelease();
			});
		FlushRenderingCommands();
		return Result;
	}

	// The millisecond timestamp frame Index of a 30 fps send carries.
	uint32 GetFrameTimestampMs(const int32 Index)
	{
		return static_cast<uint32>(Index / 30.0 * 1000.0);
	}
}

// A frame sent to an encoder with every texture in flight waits for the oldest to be encoded instead of being dropped, and
// the wait is reported; a wait that runs out drops its frame and is reported as such, and the frames behind it are
// refused without waiting again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckVideoEncoderWaitTest, "PlayCheck.VideoEncoder.BusyEncoderIsWaitedFor",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FPlayCheckVideoEncoderWaitTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckVideoEncoderTest;
	if (GDynamicRHI == nullptr || GUsingNullRHI || !FApp::CanEverRender())
	{
		AddInfo(TEXT("skipped: no GPU RHI, so no hardware encoder"));
		return true;
	}
	// A copy that did not land in time on a loaded GPU is legitimate here and has its own warnings.
	AddExpectedMessagePlain(TEXT("a frame's copy did not complete within"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
	AddExpectedMessagePlain(TEXT("warm-up frame's upload did not complete within"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
	AddExpectedMessage(TEXT("were encoded though their copy had not completed"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

	// Twenty frames at once, each 30 ms to encode: more than the frames in flight, and no wait near the second allowed.
	constexpr int32 FrameCount = 20;
	const FWaitedSends Waited = SendFramesOrWait(FrameCount, /*EncodeDelayMs=*/30, /*TimeoutSeconds=*/1.0);
	if (!Waited.bOpened)
	{
		if (Waited.bNoBackend)
		{
			AddWarning(FString::Printf(TEXT("skipped: %s"), *Waited.OpenError));
			return true;
		}
		AddError(FString::Printf(TEXT("the encoder did not open: %s"), *Waited.OpenError));
		return false;
	}
	int32 FramesThatWaited = 0;
	for (int32 Index = 0; Index < Waited.Sent.Num(); ++Index)
	{
		TestTrue(FString::Printf(TEXT("frame %d was queued"), Index), Waited.Sent[Index]);
		FramesThatWaited += Waited.WaitedSeconds[Index] > 0.0 ? 1 : 0;
	}
	TestTrue(FString::Printf(TEXT("the frames past those in flight waited (%d of %d)"), FramesThatWaited, FrameCount),
		FramesThatWaited >= FrameCount - FPlayCheckVideoEncoder::MaxFramesInFlight - 2);
	if (TestEqual(TEXT("a packet for every frame"), Waited.Packets.Num(), FrameCount))
	{
		for (int32 Index = 0; Index < FrameCount; ++Index)
		{
			TestEqual(FString::Printf(TEXT("packet %d is frame %d's"), Index, Index), Waited.Packets[Index].TimestampMs, GetFrameTimestampMs(Index));
		}
	}

	// Each frame takes far longer to encode than a frame waits: the first full wait runs out.
	AddExpectedMessagePlain(TEXT("frames are already waiting for the encoder, so a frame is dropped"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FWaitedSends TimedOut = SendFramesOrWait(/*FrameCount=*/12, /*EncodeDelayMs=*/400, /*TimeoutSeconds=*/0.05);
	if (!TestTrue(FString::Printf(TEXT("the encoder opened again (%s)"), *TimedOut.OpenError), TimedOut.bOpened))
	{
		return false;
	}
	TArray<uint32> QueuedTimestampsMs;
	int32 TimeoutCount = 0;
	int32 RefusedCount = 0;
	for (int32 Index = 0; Index < TimedOut.Sent.Num(); ++Index)
	{
		if (TimedOut.Sent[Index])
		{
			QueuedTimestampsMs.Add(GetFrameTimestampMs(Index));
		}
		else if (TimedOut.WaitedSeconds[Index] >= 0.05)
		{
			++TimeoutCount;
		}
		else
		{
			++RefusedCount;
			TestEqual(FString::Printf(TEXT("frame %d, refused behind a wait that ran out, did not wait"), Index), TimedOut.WaitedSeconds[Index], 0.0);
		}
	}
	TestTrue(FString::Printf(TEXT("a wait ran out after the whole 50 ms (%d)"), TimeoutCount), TimeoutCount >= 1);
	TestTrue(FString::Printf(TEXT("frames behind it were refused without waiting (%d)"), RefusedCount), RefusedCount >= 1);
	TestTrue(FString::Printf(TEXT("no more frames were queued than fit in flight (%d)"), QueuedTimestampsMs.Num()),
		QueuedTimestampsMs.Num() >= 1 && QueuedTimestampsMs.Num() <= FPlayCheckVideoEncoder::MaxFramesInFlight + 1);
	TArray<uint32> PacketTimestampsMs;
	for (const FPlayCheckVideoPacket& Packet : TimedOut.Packets)
	{
		PacketTimestampsMs.Add(Packet.TimestampMs);
	}
	TestEqual(TEXT("the packets are those of the frames queued, and no other"), PacketTimestampsMs, QueuedTimestampsMs);
	return true;
}

#if PLATFORM_WINDOWS
namespace PlayCheckVideoEncoderTest
{
	struct FDecodedColour
	{
		bool bOk = false;
		FString Error;
		FColor Centre;
	};

	// Encodes Width x Height frames of Colour with the hardware encoder and muxes them to Mp4Path. False, with OutError,
	// when either fails; bOutNoBackend when there is no hardware encoder at all.
	bool EncodeSolidMp4(const int32 Width, const int32 Height, const FColor Colour, const FString& Mp4Path, bool& bOutNoBackend, FString& OutError)
	{
		constexpr int32 Fps = 30;
		constexpr int32 FrameCount = 8;
		FPlayCheckVideoEncoder Encoder;
		FTextureRHIRef Source;
		bool bOpened = false;
		ENQUEUE_RENDER_COMMAND(PlayCheckVideoEncoderColourOpen)(
			[&Encoder, &Source, &bOpened, Width, Height, Colour](FRHICommandListImmediate& RHICmdList)
			{
				FPlayCheckVideoEncoderConfig Config;
				Config.Width = Width;
				Config.Height = Height;
				Config.Fps = Fps;
				bOpened = Encoder.Open(Config);
				if (bOpened)
				{
					const FRHITextureCreateDesc Desc = FRHITextureCreateDesc::Create2D(TEXT("PlayCheckVideoEncoderColourSource"), Width, Height, PF_B8G8R8A8)
						.SetFlags(ETextureCreateFlags::ShaderResource)
						.SetInitialState(ERHIAccess::SRVMask)
						.SetInitActionInitializer();
					FRHITextureInitializer Initializer = RHICmdList.CreateTextureInitializer(Desc);
					const FRHITextureSubresourceInitializer Mip = Initializer.GetTexture2DSubresource(0);
					for (int32 Row = 0; Row < Height; ++Row)
					{
						FColor* const Pixels = reinterpret_cast<FColor*>(static_cast<uint8*>(Mip.Data) + Row * Mip.Stride);
						for (int32 Column = 0; Column < Width; ++Column)
						{
							Pixels[Column] = Colour;
						}
					}
					Source = Initializer.Finalize();
				}
			});
		FlushRenderingCommands();
		if (!bOpened)
		{
			bOutNoBackend = Encoder.HasNoHardwareBackend();
			OutError = Encoder.GetLastError();
			return false;
		}
		ENQUEUE_RENDER_COMMAND(PlayCheckVideoEncoderColourSend)(
			[&Encoder, &Source](FRHICommandListImmediate&)
			{
				for (int32 Index = 0; Index < FrameCount; ++Index)
				{
					Encoder.SendFrame(Source, static_cast<double>(Index) / Fps, Index == 0);
				}
			});
		Encoder.Flush();
		TArray<FPlayCheckVideoPacket> Packets;
		Encoder.ReceivePackets(Packets);
		Encoder.Close();
		ENQUEUE_RENDER_COMMAND(PlayCheckVideoEncoderColourRelease)(
			[&Source](FRHICommandListImmediate&)
			{
				Source.SafeRelease();
			});
		FlushRenderingCommands();

		FPlayCheckMp4Muxer Muxer;
		if (!Muxer.Initialize(Mp4Path, Width, Height, Fps, 4000000))
		{
			OutError = TEXT("the muxer did not initialize");
			return false;
		}
		for (const FPlayCheckVideoPacket& Packet : Packets)
		{
			Muxer.WriteFrame(Packet.Data.GetData(), Packet.Data.Num(), static_cast<int64>(Packet.TimestampMs) * 10000, 10000000 / Fps, Packet.bKeyframe);
		}
		if (!Muxer.Finalize())
		{
			OutError = FString::Printf(TEXT("the muxer did not finalize %d packets"), Packets.Num());
			return false;
		}
		return true;
	}

	// The first frame's centre pixel through PlayCheck's own decoder, on a worker (multithreaded COM apartment).
	FDecodedColour DecodeCentre(const FString& Mp4Path)
	{
		const auto Decode = [Mp4Path]()
		{
			FDecodedColour Result;
			FPlayCheckMp4Decoder Decoder;
			if (Decoder.Open(Mp4Path, Result.Error))
			{
				TArray<FColor> Pixels;
				double Seconds = 0.0;
				bool bEnd = false;
				Result.bOk = Decoder.ReadNextFrame(Pixels, Seconds, bEnd, Result.Error) && !bEnd
					&& Pixels.Num() == Decoder.GetWidth() * Decoder.GetHeight();
				if (Result.bOk)
				{
					Result.Centre = Pixels[(Decoder.GetHeight() / 2) * Decoder.GetWidth() + Decoder.GetWidth() / 2];
				}
			}
			Decoder.Close();
			return Result;
		};
		if (!FPlatformProcess::SupportsMultithreading())
		{
			return Decode();
		}
		const FSharedEventRef Finished;
		UE::Tasks::TTask<FDecodedColour> Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
			[Decode, Finished]()
			{
				FDecodedColour Result = Decode();
				Finished->Trigger();
				return Result;
			},
			UE::Tasks::ETaskPriority::BackgroundNormal);
		Finished->Wait();
		return Task.GetResult();
	}
}

// A Realtime mp4 decodes to the colours filmed through PlayCheck's own decoder on both sides of 768x576, where NVENC
// switches from BT.601 to BT.709.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckVideoEncoderColourMatrixTest, "PlayCheck.VideoEncoder.ColoursDecodeAtEverySize",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FPlayCheckVideoEncoderColourMatrixTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckVideoEncoderTest;
	if (GDynamicRHI == nullptr || GUsingNullRHI || !FApp::CanEverRender())
	{
		AddInfo(TEXT("skipped: no GPU RHI, so no hardware encoder"));
		return true;
	}
	if (!IsPlayCheckMediaFoundationAvailable())
	{
		AddInfo(TEXT("skipped: Media Foundation is not installed here"));
		return true;
	}
	// Either side of 768x576 in each direction, and the sizes PlayCheck films most.
	const FIntPoint Sizes[] = { { 640, 482 }, { 634, 476 }, { 768, 576 }, { 770, 576 }, { 768, 578 }, { 1280, 722 }, { 1920, 1080 } };
	const FColor Colour(50, 200, 50);
	for (const FIntPoint& Size : Sizes)
	{
		const FString Mp4Path = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("PlayCheckVideoEncoder")
			/ FString::Printf(TEXT("colour_%dx%d.mp4"), Size.X, Size.Y));
		IFileManager::Get().Delete(*Mp4Path, false, true, true);
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Mp4Path), true);
		bool bNoBackend = false;
		FString Error;
		if (!EncodeSolidMp4(Size.X, Size.Y, Colour, Mp4Path, bNoBackend, Error))
		{
			if (bNoBackend)
			{
				AddWarning(FString::Printf(TEXT("skipped: %s"), *Error));
				return true;
			}
			AddError(FString::Printf(TEXT("%dx%d: %s"), Size.X, Size.Y, *Error));
			continue;
		}
		const FDecodedColour Decoded = DecodeCentre(Mp4Path);
		IFileManager::Get().Delete(*Mp4Path, false, true, true);
		if (!TestTrue(FString::Printf(TEXT("%dx%d decodes (%s)"), Size.X, Size.Y, *Decoded.Error), Decoded.bOk))
		{
			continue;
		}
		constexpr int32 Tolerance = 6;
		TestTrue(FString::Printf(TEXT("%dx%d decodes (%d,%d,%d) as (%d,%d,%d), within %d"), Size.X, Size.Y, Decoded.Centre.R, Decoded.Centre.G,
			Decoded.Centre.B, Colour.R, Colour.G, Colour.B, Tolerance),
			FMath::Abs(Decoded.Centre.R - Colour.R) <= Tolerance && FMath::Abs(Decoded.Centre.G - Colour.G) <= Tolerance
				&& FMath::Abs(Decoded.Centre.B - Colour.B) <= Tolerance);
		AddInfo(FString::Printf(TEXT("%dx%d decodes (%d,%d,%d)"), Size.X, Size.Y, Decoded.Centre.R, Decoded.Centre.G, Decoded.Centre.B));
	}
	return true;
}
#endif // PLATFORM_WINDOWS

// A hardware backend is a platform encoder that takes the device, not AVCodecs' RHI wrapper, which is registered for every
// RHI. The null RHI has none; on a GPU RHI an encoder that opens has one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckVideoEncoderHardwareBackendTest, "PlayCheck.VideoEncoder.HardwareBackendIsAPlatformEncoder",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FPlayCheckVideoEncoderHardwareBackendTest::RunTest(const FString& Parameters)
{
	FPlayCheckVideoEncoderConfig Config;
	Config.Width = 256;
	Config.Height = 256;
	TestFalse(TEXT("the null RHI has no hardware backend"), FPlayCheckVideoEncoder::HasHardwareBackend(ERHIInterfaceType::Null, Config));
	if (GDynamicRHI == nullptr || GUsingNullRHI || !FApp::CanEverRender())
	{
		AddInfo(TEXT("no GPU RHI, so only the null RHI is checked"));
		return true;
	}

	const bool bHasBackend = FPlayCheckVideoEncoder::HasHardwareBackend(GDynamicRHI->GetInterfaceType(), Config);
	FPlayCheckVideoEncoder Encoder;
	bool bOpened = false;
	ENQUEUE_RENDER_COMMAND(PlayCheckVideoEncoderBackendOpen)(
		[&Encoder, &Config, &bOpened](FRHICommandListImmediate&)
		{
			bOpened = Encoder.Open(Config);
		});
	FlushRenderingCommands();
	const bool bNoBackend = Encoder.HasNoHardwareBackend();
	const FString Error = Encoder.GetLastError();
	Encoder.Close();
	AddInfo(FString::Printf(TEXT("%s: hardware backend %d, opened %d%s%s"), GDynamicRHI->GetName(), bHasBackend ? 1 : 0, bOpened ? 1 : 0,
		Error.IsEmpty() ? TEXT("") : TEXT(": "), *Error));
	if (bOpened)
	{
		TestTrue(TEXT("an encoder that opens has a hardware backend"), bHasBackend);
	}
	else
	{
		TestEqual(TEXT("a failed open reports the backend check"), bNoBackend, !bHasBackend);
	}
	return true;
}

#endif
