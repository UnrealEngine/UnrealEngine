// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/IConsoleManager.h"
#include "MediaIOCoreEncodeTime.h"
#include "MediaPlayer.h"
#include "MediaTexture.h"
#include "Misc/Guid.h"
#include "NDIMediaAPI.h"
#include "NDIMediaModule.h"
#include "NDIMediaSource.h"
#include "Player/NDISourceSettings.h"
#include "Player/NDIStreamReceiver.h"
#include "Player/NDIStreamReceiverManager.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "Tests/NDIMediaTestRuntime.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

/**
 * Plays every video frame format the NDI player accepts through a UMediaPlayer and a UMediaTexture, with and without
 * Just-In-Time Rendering and Burn Frame Timecode, and reads the texture back.
 *
 * The frames come from a fake receive function table instead of the network, so the test is deterministic and needs
 * no sender. Everything from the stream receiver on is the code a real stream goes through.
 */
namespace UE::NDIMedia::VideoFormat::Tests
{
	constexpr int32 Width = 512;
	constexpr int32 Height = 128;

	/** Eight vertical bars, each made of 2-pixel pairs so 4:2:2 chroma never mixes two bars. */
	constexpr int32 BarWidth = 64;

	/** The burned timecode covers this area from the top left corner: 11 characters of 8x11 pixels, drawn 4 times larger. */
	constexpr int32 TimecodeWidth = 352;
	constexpr int32 TimecodeHeight = 44;

	/** Row the bars are checked on, below the timecode. */
	constexpr int32 BarCheckY = 96;

	/** Per channel. Covers 8-bit code rounding, and the sRGB decode some readbacks apply near 1. */
	constexpr float Tolerance = 0.05f;

	/** Alpha of the formats that carry one. */
	constexpr float SourceAlpha = 0.5f;

	/** Value of the unused byte of BGRX and RGBX. Not 0xFF, so the color is checked with an X the runtime might send. */
	constexpr uint8 PaddingByte = 0x40;

	/** 01:02:03:04 at 30 fps, as computed by hand in NDITimecodeTest.cpp. */
	constexpr int64 SourceNDITimecode = 37231333332;
	constexpr uint32 SourceTimecode[4] = { 1, 2, 3, 4 };

	constexpr float TimeoutSeconds = 10.0f;

	/** 100% bars, so the expected values are the same before and after an sRGB transfer function. */
	const FLinearColor Bars[] =
	{
		FLinearColor(1.0f, 1.0f, 1.0f),
		FLinearColor(1.0f, 1.0f, 0.0f),
		FLinearColor(0.0f, 1.0f, 1.0f),
		FLinearColor(0.0f, 1.0f, 0.0f),
		FLinearColor(1.0f, 0.0f, 1.0f),
		FLinearColor(1.0f, 0.0f, 0.0f),
		FLinearColor(0.0f, 0.0f, 1.0f),
		FLinearColor(0.0f, 0.0f, 0.0f),
	};
	const TCHAR* const BarNames[] = { TEXT("white"), TEXT("yellow"), TEXT("cyan"), TEXT("green"), TEXT("magenta"), TEXT("red"), TEXT("blue"), TEXT("black") };
	static_assert(UE_ARRAY_COUNT(Bars) * BarWidth == Width && UE_ARRAY_COUNT(BarNames) == UE_ARRAY_COUNT(Bars));

	enum class EAlpha
	{
		/** The format has no alpha, so the output is opaque. */
		None,
		/** The format carries alpha. */
		Straight,
		/** The format has an unused byte (X) where alpha would be, so the output alpha is undefined. */
		Unused,
	};

	struct FFormat
	{
		const TCHAR* Name;
		NDIlib_FourCC_video_type_e FourCC;
		EAlpha Alpha;
	};

	/** Every FourCC FNDIMediaTextureSample::Initialize accepts. */
	const FFormat Formats[] =
	{
		{ TEXT("UYVY"), NDIlib_FourCC_video_type_UYVY, EAlpha::None },
		{ TEXT("UYVA"), NDIlib_FourCC_video_type_UYVA, EAlpha::Straight },
		{ TEXT("BGRA"), NDIlib_FourCC_video_type_BGRA, EAlpha::Straight },
		{ TEXT("BGRX"), NDIlib_FourCC_video_type_BGRX, EAlpha::Unused },
		{ TEXT("RGBA"), NDIlib_FourCC_video_type_RGBA, EAlpha::Straight },
		{ TEXT("RGBX"), NDIlib_FourCC_video_type_RGBX, EAlpha::Unused },
		{ TEXT("P216"), NDIlib_FourCC_video_type_P216, EAlpha::None },
		{ TEXT("PA16"), NDIlib_FourCC_video_type_PA16, EAlpha::Straight },
	};

	const FLinearColor& GetBar(int32 InX)
	{
		return Bars[InX / BarWidth];
	}

	/** Rec. 709 Y'PbPr, with Y' in [0, 1] and Pb, Pr in [-0.5, 0.5]. */
	FVector3f ToYPbPr(const FLinearColor& InColor)
	{
		const float Y = 0.2126f * InColor.R + 0.7152f * InColor.G + 0.0722f * InColor.B;
		return FVector3f(Y, (InColor.B - Y) / 1.8556f, (InColor.R - Y) / 1.5748f);
	}

	/** Narrow-range 8-bit codes: luma 16-235, chroma 16-240. */
	uint8 ToLuma8(float InY) { return static_cast<uint8>(FMath::RoundToInt(16.0f + 219.0f * InY)); }
	uint8 ToChroma8(float InC) { return static_cast<uint8>(FMath::RoundToInt(128.0f + 224.0f * InC)); }

	/** Narrow-range 10-bit codes in the high bits of 16-bit samples, as NDI P216 and PA16. */
	uint16 ToLuma16(float InY) { return static_cast<uint16>(FMath::RoundToInt(64.0f + 876.0f * InY) << 6); }
	uint16 ToChroma16(float InC) { return static_cast<uint16>(FMath::RoundToInt(512.0f + 896.0f * InC) << 6); }

	uint8 ToByte(float InValue) { return static_cast<uint8>(FMath::RoundToInt(255.0f * InValue)); }

	/** Builds the bars in the given format, laid out as the NDI runtime delivers it. */
	TArray<uint8> BuildFrame(const FFormat& InFormat, int32& OutStride)
	{
		TArray<uint8> Frame;

		switch (InFormat.FourCC)
		{
		case NDIlib_FourCC_video_type_BGRA:
		case NDIlib_FourCC_video_type_BGRX:
		case NDIlib_FourCC_video_type_RGBA:
		case NDIlib_FourCC_video_type_RGBX:
		{
			const bool bBgr = InFormat.FourCC == NDIlib_FourCC_video_type_BGRA || InFormat.FourCC == NDIlib_FourCC_video_type_BGRX;
			const uint8 Alpha = InFormat.Alpha == EAlpha::Straight ? ToByte(SourceAlpha) : PaddingByte;
			OutStride = Width * 4;
			Frame.SetNumUninitialized(OutStride * Height);
			for (int32 Y = 0; Y < Height; ++Y)
			{
				for (int32 X = 0; X < Width; ++X)
				{
					const FLinearColor& Color = GetBar(X);
					uint8* Pixel = Frame.GetData() + Y * OutStride + X * 4;
					Pixel[0] = ToByte(bBgr ? Color.B : Color.R);
					Pixel[1] = ToByte(Color.G);
					Pixel[2] = ToByte(bBgr ? Color.R : Color.B);
					Pixel[3] = Alpha;
				}
			}
			break;
		}

		case NDIlib_FourCC_video_type_UYVY:
		case NDIlib_FourCC_video_type_UYVA:
		{
			// A UYVY plane, followed for UYVA by an 8-bit alpha plane with a pitch of the width.
			OutStride = Width * 2;
			const bool bAlphaPlane = InFormat.FourCC == NDIlib_FourCC_video_type_UYVA;
			Frame.SetNumUninitialized(OutStride * Height + (bAlphaPlane ? Width * Height : 0));
			for (int32 Y = 0; Y < Height; ++Y)
			{
				for (int32 X = 0; X < Width; X += 2)
				{
					const FVector3f YPbPr = ToYPbPr(GetBar(X));
					uint8* Pair = Frame.GetData() + Y * OutStride + X * 2;
					Pair[0] = ToChroma8(YPbPr.Y);
					Pair[1] = ToLuma8(YPbPr.X);
					Pair[2] = ToChroma8(YPbPr.Z);
					Pair[3] = ToLuma8(YPbPr.X);
				}
			}
			if (bAlphaPlane)
			{
				FMemory::Memset(Frame.GetData() + OutStride * Height, ToByte(SourceAlpha), Width * Height);
			}
			break;
		}

		case NDIlib_FourCC_video_type_P216:
		case NDIlib_FourCC_video_type_PA16:
		{
			// A Y plane, an interleaved CbCr plane and, for PA16, a 16-bit alpha plane, all with the same pitch.
			OutStride = Width * sizeof(uint16);
			const bool bAlphaPlane = InFormat.FourCC == NDIlib_FourCC_video_type_PA16;
			const int32 NumPlanes = bAlphaPlane ? 3 : 2;
			Frame.SetNumUninitialized(OutStride * Height * NumPlanes);
			uint16* const Luma = reinterpret_cast<uint16*>(Frame.GetData());
			uint16* const Chroma = Luma + Width * Height;
			for (int32 Y = 0; Y < Height; ++Y)
			{
				for (int32 X = 0; X < Width; X += 2)
				{
					const FVector3f YPbPr = ToYPbPr(GetBar(X));
					Luma[Y * Width + X] = ToLuma16(YPbPr.X);
					Luma[Y * Width + X + 1] = ToLuma16(YPbPr.X);
					Chroma[Y * Width + X] = ToChroma16(YPbPr.Y);
					Chroma[Y * Width + X + 1] = ToChroma16(YPbPr.Z);
				}
			}
			if (bAlphaPlane)
			{
				uint16* const Alpha = Chroma + Width * Height;
				for (int32 Index = 0; Index < Width * Height; ++Index)
				{
					Alpha[Index] = static_cast<uint16>(FMath::RoundToInt(65535.0f * SourceAlpha));
				}
			}
			break;
		}

		default:
			checkNoEntry();
			break;
		}

		return Frame;
	}

	/** A frame the fake receiver delivers on every capture. */
	struct FFakeSource
	{
		TArray<uint8> Frame;
		NDIlib_FourCC_video_type_e FourCC = NDIlib_FourCC_video_type_UYVY;
		int32 Stride = 0;
		int64 Timestamp = 0;
	};

	/** The source the next receiver instance created through the fake table reads from. */
	FFakeSource* PendingSource = nullptr;

	NDIlib_recv_instance_t FakeRecvCreate(const NDIlib_recv_create_v3_t*)
	{
		return reinterpret_cast<NDIlib_recv_instance_t>(PendingSource);
	}

	void FakeRecvConnect(NDIlib_recv_instance_t, const NDIlib_source_t*)
	{
	}

	void FakeRecvDestroy(NDIlib_recv_instance_t)
	{
	}

	NDIlib_frame_type_e FakeRecvCaptureV2(NDIlib_recv_instance_t InInstance, NDIlib_video_frame_v2_t* OutVideo, NDIlib_audio_frame_v2_t*, NDIlib_metadata_frame_t*, uint32_t)
	{
		FFakeSource* Source = reinterpret_cast<FFakeSource*>(InInstance);
		if (!Source || !OutVideo)
		{
			return NDIlib_frame_type_none;
		}

		// A new timestamp each time, so the receiver treats every capture as a new frame.
		*OutVideo = NDIlib_video_frame_v2_t(Width, Height, Source->FourCC, 30, 1, 0.0f, NDIlib_frame_format_type_progressive,
			SourceNDITimecode, Source->Frame.GetData(), Source->Stride, nullptr, ++Source->Timestamp);
		return NDIlib_frame_type_video;
	}

	NDIlib_frame_type_e FakeRecvCaptureV3(NDIlib_recv_instance_t, NDIlib_video_frame_v2_t*, NDIlib_audio_frame_v3_t*, NDIlib_metadata_frame_t*, uint32_t)
	{
		return NDIlib_frame_type_none;
	}

	void FakeRecvFreeVideo(NDIlib_recv_instance_t, const NDIlib_video_frame_v2_t*)
	{
	}

	void FakeRecvFreeAudio(NDIlib_recv_instance_t, const NDIlib_audio_frame_v2_t*)
	{
	}

	void FakeRecvFreeMetadata(NDIlib_recv_instance_t, const NDIlib_metadata_frame_t*)
	{
	}

	bool FakeRecvSendMetadata(NDIlib_recv_instance_t, const NDIlib_metadata_frame_t*)
	{
		return false;
	}

	void FakeRecvGetPerformance(NDIlib_recv_instance_t, NDIlib_recv_performance_t* OutTotal, NDIlib_recv_performance_t* OutDropped)
	{
		if (OutTotal)
		{
			*OutTotal = NDIlib_recv_performance_t();
		}
		if (OutDropped)
		{
			*OutDropped = NDIlib_recv_performance_t();
		}
	}

	int FakeRecvGetNoConnections(NDIlib_recv_instance_t)
	{
		return 1;
	}

	/**
	 * A runtime library whose receive functions deliver the pending source's frame.
	 * Must outlive every receiver created with it.
	 */
	class FFakeLibrary
	{
	public:
		FFakeLibrary()
			: Library(MakeShared<FNDIMediaRuntimeLibrary>(FString()))
		{
			// Only the functions the stream receiver calls with frame sync off are set, so any other call fails on a null pointer
			// instead of reaching the real runtime with a fake instance.
			FMemory::Memzero(Table);
			Table.recv_create_v3 = &FakeRecvCreate;
			Table.recv_connect = &FakeRecvConnect;
			Table.recv_destroy = &FakeRecvDestroy;
			Table.recv_capture_v2 = &FakeRecvCaptureV2;
			Table.recv_capture_v3 = &FakeRecvCaptureV3;
			Table.recv_free_video_v2 = &FakeRecvFreeVideo;
			Table.recv_free_audio_v2 = &FakeRecvFreeAudio;
			Table.recv_free_metadata = &FakeRecvFreeMetadata;
			Table.recv_send_metadata = &FakeRecvSendMetadata;
			Table.recv_get_performance = &FakeRecvGetPerformance;
			Table.recv_get_no_connections = &FakeRecvGetNoConnections;
			Library->Lib = &Table;
		}

		~FFakeLibrary()
		{
			// The table is not a loaded runtime, so the library must not destroy it.
			Library->Lib = nullptr;
		}

		TSharedPtr<FNDIMediaRuntimeLibrary> Library;

	private:
		NDIlib_v5 Table;
	};

	/** A fake source played into a media texture, torn down even if the test times out. */
	struct FPlayback
	{
		~FPlayback()
		{
			if (MediaTexture)
			{
				MediaTexture->SetMediaPlayer(nullptr);
			}

			if (MediaPlayer)
			{
				MediaPlayer->Close();
			}

			if (Receiver)
			{
				Receiver->Shutdown();
			}
		}

		// Declared first so it is destroyed last.
		FFakeLibrary FakeLibrary;
		FFakeSource Source;
		TSharedPtr<FNDIStreamReceiver> Receiver;
		TStrongObjectPtr<UNDIMediaSource> MediaSource;
		TStrongObjectPtr<UMediaPlayer> MediaPlayer;
		TStrongObjectPtr<UMediaTexture> MediaTexture;

		/** Failures of the last check, reported if the output never matches. */
		TArray<FString> Failures;
	};

	/** Reads the media texture's output back. Returns false if it has none yet. */
	bool ReadBack(UMediaTexture* InTexture, TArray<FLinearColor>& OutPixels, FIntPoint& OutSize)
	{
		FTextureResource* Resource = InTexture->GetResource();
		if (!Resource)
		{
			return false;
		}

		ENQUEUE_RENDER_COMMAND(NDIMediaVideoFormatTestReadBack)(
			[Resource, &OutPixels, &OutSize](FRHICommandListImmediate& RHICmdList)
			{
				if (FRHITexture* Texture = Resource->TextureRHI.GetReference())
				{
					OutSize = Texture->GetSizeXY();
					RHICmdList.ReadSurfaceData(Texture, FIntRect(FIntPoint::ZeroValue, OutSize), OutPixels, FReadSurfaceDataFlags());
				}
			});
		FlushRenderingCommands();

		return !OutPixels.IsEmpty();
	}

	bool IsNear(const FLinearColor& InActual, const FLinearColor& InExpected, bool bInCheckAlpha)
	{
		// Clamped, so codes outside the nominal range, such as the UYVY burn-in's black at code 0, count as black.
		auto Near = [](float InValue, float InExpectedValue)
		{
			return FMath::Abs(FMath::Clamp(InValue, 0.0f, 1.0f) - InExpectedValue) <= Tolerance;
		};
		return Near(InActual.R, InExpected.R) && Near(InActual.G, InExpected.G) && Near(InActual.B, InExpected.B)
			&& (!bInCheckAlpha || Near(InActual.A, InExpected.A));
	}

	/** Returns a description of every way the output differs from the source, or nothing if it matches. */
	TArray<FString> CheckOutput(const FFormat& InFormat, bool bInBurnIn, const TArray<uint32>& InTimecodeReference, const TArray<FLinearColor>& InPixels, const FIntPoint& InSize)
	{
		TArray<FString> Failures;

		if (InSize != FIntPoint(Width, Height) || InPixels.Num() != Width * Height)
		{
			Failures.Add(FString::Printf(TEXT("The output is %dx%d instead of %dx%d."), InSize.X, InSize.Y, Width, Height));
			return Failures;
		}

		const float ExpectedAlpha = InFormat.Alpha == EAlpha::Straight ? SourceAlpha : 1.0f;
		const bool bCheckAlpha = InFormat.Alpha != EAlpha::Unused;

		auto CheckPixel = [&InPixels, &Failures](const FString& InWhat, int32 InX, int32 InY, const FLinearColor& InExpected, bool bInCheckAlpha)
		{
			const FLinearColor& Actual = InPixels[InY * Width + InX];
			if (!IsNear(Actual, InExpected, bInCheckAlpha))
			{
				Failures.Add(FString::Printf(TEXT("%s at (%d, %d) is %s instead of %s%s."), *InWhat, InX, InY, *Actual.ToString(), *InExpected.ToString(),
					bInCheckAlpha ? TEXT("") : TEXT(" (alpha not checked)")));
			}
		};

		for (int32 Bar = 0; Bar < static_cast<int32>(UE_ARRAY_COUNT(Bars)); ++Bar)
		{
			FLinearColor Expected = Bars[Bar];
			Expected.A = ExpectedAlpha;
			CheckPixel(FString::Printf(TEXT("The %s bar"), BarNames[Bar]), Bar * BarWidth + BarWidth / 2, BarCheckY, Expected, bCheckAlpha);
		}

		FLinearColor BarUnderTimecode = GetBar(100);
		BarUnderTimecode.A = ExpectedAlpha;

		if (bInBurnIn)
		{
			// The last pair of columns is left out: a chroma filter may mix it with the bar to the right of the timecode.
			constexpr int32 CheckedWidth = TimecodeWidth - 4;
			int32 NumMismatches = 0;
			FString FirstMismatch;
			for (int32 Y = 0; Y < TimecodeHeight; ++Y)
			{
				for (int32 X = 0; X < CheckedWidth; ++X)
				{
					const bool bWhite = InTimecodeReference[Y * Width + X] == FColor::White.ToPackedARGB();
					const FLinearColor Expected = bWhite ? FLinearColor::White : FLinearColor::Black;
					const FLinearColor& Actual = InPixels[Y * Width + X];

					// Alpha is left as the source has it, except for the 8-bit RGB formats, so it is not checked here.
					if (!IsNear(Actual, Expected, false))
					{
						if (NumMismatches++ == 0)
						{
							FirstMismatch = FString::Printf(TEXT("(%d, %d) is %s instead of %s"), X, Y, *Actual.ToString(), *Expected.ToString());
						}
					}
				}
			}

			if (NumMismatches > 0)
			{
				Failures.Add(FString::Printf(TEXT("%d of %d timecode pixels differ from the reference drawn in BGRA. First: %s."), NumMismatches, CheckedWidth * TimecodeHeight, *FirstMismatch));
			}

			FLinearColor BarRightOfTimecode = GetBar(TimecodeWidth + 8);
			BarRightOfTimecode.A = ExpectedAlpha;
			CheckPixel(TEXT("The bar right of the timecode"), TimecodeWidth + 8, TimecodeHeight / 2, BarRightOfTimecode, bCheckAlpha);
			CheckPixel(TEXT("The bar below the timecode"), 100, TimecodeHeight + 4, BarUnderTimecode, bCheckAlpha);
		}
		else
		{
			CheckPixel(TEXT("The bar where the timecode would be"), 100, TimecodeHeight / 2, BarUnderTimecode, bCheckAlpha);
		}

		return Failures;
	}

	const FFormat* FindFormat(const FString& InName)
	{
		for (const FFormat& Format : Formats)
		{
			if (InName == Format.Name)
			{
				return &Format;
			}
		}
		return nullptr;
	}
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNDIMediaVideoFormatTest, "System.Plugins.NDIMedia.Player.VideoFormat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

void FNDIMediaVideoFormatTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	using namespace UE::NDIMedia::VideoFormat::Tests;

	for (const FFormat& Format : Formats)
	{
		for (const TCHAR* Rendering : { TEXT("JITR"), TEXT("NoJITR") })
		{
			for (const TCHAR* BurnIn : { TEXT("NoBurnIn"), TEXT("BurnIn") })
			{
				const FString Name = FString::Printf(TEXT("%s.%s.%s"), Format.Name, Rendering, BurnIn);
				OutBeautifiedNames.Add(Name);
				OutTestCommands.Add(Name);
			}
		}
	}
}

bool FNDIMediaVideoFormatTest::RunTest(const FString& Parameters)
{
	using namespace UE::NDIMedia::VideoFormat::Tests;

	TArray<FString> Parts;
	Parameters.ParseIntoArray(Parts, TEXT("."));
	const FFormat* Format = Parts.Num() == 3 ? FindFormat(Parts[0]) : nullptr;
	if (!Format)
	{
		AddError(FString::Printf(TEXT("Test parameters '%s' do not name a format."), *Parameters));
		return false;
	}
	const bool bJustInTimeRendering = Parts[1] == TEXT("JITR");
	const bool bBurnIn = Parts[2] == TEXT("BurnIn");

	// The player factory only plays ndi:// URLs while the runtime is loaded, even though the frames come from the fake table.
	if (!UE::NDIMedia::Tests::GetLoadedRuntimeOrSkip(*this))
	{
		return true;
	}

	// The fake table has no frame sync functions, which the receiver calls when frame sync is on.
	const IConsoleVariable* UseFrameSync = IConsoleManager::Get().FindConsoleVariable(TEXT("NDIMediaReceiver.UseFrameSync"));
	if (UseFrameSync && UseFrameSync->GetBool())
	{
		AddWarning(TEXT("Skipped: the test does not cover NDIMediaReceiver.UseFrameSync."));
		return true;
	}

	FNDIMediaModule* Module = FNDIMediaModule::Get();
	if (!TestNotNull(TEXT("NDIMedia module is loaded"), Module))
	{
		return false;
	}

	// Constructing the fake library from an empty path is what keeps it from loading a second runtime.
	AddExpectedMessage(TEXT("Specified Path is empty"), ELogVerbosity::Warning);
	// The source is not on the network, which the media source reports when it is opened.
	AddExpectedMessage(TEXT("that is not currently available"), ELogVerbosity::Warning);

	const TSharedRef<FPlayback> Playback = MakeShared<FPlayback>();
	Playback->Source.Frame = BuildFrame(*Format, Playback->Source.Stride);
	Playback->Source.FourCC = Format->FourCC;

	const FString SourceName = FString::Printf(TEXT("UE NDIMedia Video Format Test %s"), *FGuid::NewGuid().ToString());

	// A receiver registered for the source name is the one the player uses when it opens that source.
	FNDISourceSettings SourceSettings;
	SourceSettings.SourceName = SourceName;
	Playback->Receiver = MakeShared<FNDIStreamReceiver>(Playback->FakeLibrary.Library);
	PendingSource = &Playback->Source;
	const bool bReceiverInitialized = Playback->Receiver->Initialize(SourceSettings, FNDIStreamReceiver::ECaptureMode::Manual);
	PendingSource = nullptr;
	if (!TestTrue(TEXT("Fake receiver connects"), bReceiverInitialized)
		|| !TestTrue(TEXT("Fake receiver is registered"), Module->GetStreamReceiverManager().AddReceiver(Playback->Receiver)))
	{
		return false;
	}

	Playback->MediaSource.Reset(NewObject<UNDIMediaSource>(GetTransientPackage()));
	UNDIMediaSource* MediaSource = Playback->MediaSource.Get();
	MediaSource->bAutoDetectInput = true;
	MediaSource->MediaConfiguration.bIsInput = true;
	MediaSource->MediaConfiguration.MediaConnection.Device.DeviceName = FName(*SourceName);
	MediaSource->MediaConfiguration.MediaConnection.Device.DeviceIdentifier = 1;
	MediaSource->MediaConfiguration.MediaConnection.PortIdentifier = 0;
	MediaSource->MediaConfiguration.MediaConnection.Protocol = TEXT("ndi");
	MediaSource->bRenderJIT = bJustInTimeRendering;
	MediaSource->EvaluationType = EMediaIOSampleEvaluationType::PlatformTime;
	MediaSource->bEncodeTimecodeInTexel = bBurnIn;
	MediaSource->bLogDropFrame = false;

	Playback->MediaPlayer.Reset(NewObject<UMediaPlayer>(GetTransientPackage()));
	Playback->MediaTexture.Reset(NewObject<UMediaTexture>(GetTransientPackage()));
	Playback->MediaTexture->SetMediaPlayer(Playback->MediaPlayer.Get());
	Playback->MediaTexture->UpdateResource();

	if (!TestTrue(TEXT("Player opens the fake source"), Playback->MediaPlayer->OpenSource(MediaSource)))
	{
		return false;
	}

	// The timecode as FMediaIOCoreEncodeTime draws it in the simplest format, to compare every format against.
	TArray<uint32> TimecodeReference;
	TimecodeReference.Init(0, Width * Height);
	FMediaIOCoreEncodeTime(EMediaIOCoreEncodePixelFormat::CharBGRA, TimecodeReference.GetData(), Width * 4, Width, Height)
		.Render(SourceTimecode[0], SourceTimecode[1], SourceTimecode[2], SourceTimecode[3]);

	// Frames take a few engine ticks to reach the texture, so the output is checked until it matches or the time runs out.
	ADD_LATENT_AUTOMATION_COMMAND(FUntilCommand(
		[Playback, Format, bBurnIn, TimecodeReference]()
		{
			TArray<FLinearColor> Pixels;
			FIntPoint Size = FIntPoint::ZeroValue;
			if (!ReadBack(Playback->MediaTexture.Get(), Pixels, Size))
			{
				Playback->Failures = { FString(TEXT("The media texture has no output.")) };
				return false;
			}

			Playback->Failures = CheckOutput(*Format, bBurnIn, TimecodeReference, Pixels, Size);
			return Playback->Failures.IsEmpty();
		},
		[this, Playback]()
		{
			for (const FString& Failure : Playback->Failures)
			{
				AddError(Failure);
			}
			return true;
		},
		TimeoutSeconds));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
