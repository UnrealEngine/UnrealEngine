// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckMp4Encoder.h"
#include "PlayCheckModule.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformTLS.h"
#include "HAL/Event.h"
#include "ImageCore.h"
#include "Misc/Paths.h"
#include "Tasks/Task.h"

// Deletes Path, read-only or not, when it exists, logging why and whether it went. True when no file
// is left at Path.
static bool DeletePlayCheckEncoderFile(const FString& Path, const TCHAR* const Why)
{
	IFileManager& FileManager = IFileManager::Get();
	if (!FileManager.FileExists(*Path))
	{
		return true;
	}
	if (FileManager.Delete(*Path, false, true, true))
	{
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckMp4Encoder: deleted %ls (%ls)", *Path, Why);
		return true;
	}
	UE_LOGF(LogPlayCheck, Warning, "FPlayCheckMp4Encoder: could NOT delete %ls (%ls)", *Path, Why);
	return false;
}

bool IsPlayCheckMediaFoundationAvailable()
{
	static const bool bAvailable = []()
	{
#if PLATFORM_WINDOWS
		for (const TCHAR* const DllName : { TEXT("mfplat.dll"), TEXT("mfreadwrite.dll") })
		{
			if (FPlatformProcess::GetDllHandle(DllName) == nullptr)
			{
				UE_LOGF(LogPlayCheck, Warning,
					"PlayCheck: %ls did not load, so Media Foundation is not installed and no mp4 can be written (Windows N needs the Media Feature Pack; Windows Server the Media Foundation feature). PNG frames, sheets and manifests still work.",
					DllName);
				return false;
			}
		}
		return true;
#else
		return false;
#endif
	}();
	return bAvailable;
}

#if PLATFORM_WINDOWS

#include "Templates/RefCounting.h"

#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include <objbase.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <codecapi.h>
THIRD_PARTY_INCLUDES_END

FString GetPlayCheckComErrorMessage(const int32 Result)
{
	WIDECHAR Buffer[1024];
	if (::FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, static_cast<DWORD>(Result),
			MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL), Buffer, UE_ARRAY_COUNT(Buffer), nullptr))
	{
		return FString(Buffer).TrimStartAndEnd();
	}
	return TEXT("<no description>");
}

namespace
{
	int32 RoundUpToEven(const int32 Value)
	{
		return Value + (Value & 1);
	}

	int32 RoundDownToEven(const int32 Value)
	{
		return Value & ~1;
	}
}

// Logs, records the failure in LastError and returns false.
#define MP4_ENC_CHECK_HR(COM_call) \
	{ \
		const HRESULT EncoderResult_ = (COM_call); \
		if (FAILED(EncoderResult_)) \
		{ \
			LastError = FString::Printf(TEXT("`%s` failed: 0x%08X - %s"), TEXT(#COM_call), \
				static_cast<uint32>(EncoderResult_), *GetPlayCheckComErrorMessage(EncoderResult_)); \
			UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Encoder: %ls", *LastError); \
			return false; \
		} \
	}

struct FPlayCheckMp4Encoder::FImpl
{
	TRefCountPtr<IMFSinkWriter> Writer;
};

FPlayCheckMp4Encoder::FPlayCheckMp4Encoder() = default;

FPlayCheckMp4Encoder::~FPlayCheckMp4Encoder()
{
	if (!bFinalized && HoldsResources())
	{
		if (bInitialized)
		{
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckMp4Encoder: destroyed after %d frames without Finalize -- abandoning %ls",
				FramesWritten, *OutputPath);
		}
		Abandon();
	}
}

bool FPlayCheckMp4Encoder::HoldsResources() const
{
	return Impl.IsValid() || bMediaFoundationStarted || bComInitialized;
}

bool FPlayCheckMp4Encoder::Initialize(const FString& AbsoluteMp4Path, const int32 InSourceWidth, const int32 InSourceHeight,
	const int32 InFps, const int32 KeyframeIntervalFrames)
{
	check(!bInitialized && !bFinalized && !HoldsResources());
	check(InSourceWidth > 0 && InSourceHeight > 0 && InFps > 0 && KeyframeIntervalFrames > 0);

	OwningThreadId = FPlatformTLS::GetCurrentThreadId();
	OutputPath = AbsoluteMp4Path;
	SourceWidth = InSourceWidth;
	SourceHeight = InSourceHeight;
	Fps = InFps;
	FramesWritten = 0;
	LastError.Reset();

	if (!IsPlayCheckMediaFoundationAvailable())
	{
		LastError = TEXT("Media Foundation is not installed on this machine (mfplat.dll or mfreadwrite.dll did not load)");
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Encoder: %ls", *LastError);
		return false;
	}

	const HRESULT ComResult = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	if (ComResult == S_OK || ComResult == S_FALSE)
	{
		bComInitialized = true;
	}
	else if (ComResult == RPC_E_CHANGED_MODE)
	{
		UE_LOGF(LogPlayCheck, Verbose,
			"FPlayCheckMp4Encoder: thread %u is already in a single-threaded COM apartment; using it as it is",
			OwningThreadId);
	}
	else
	{
		LastError = FString::Printf(TEXT("CoInitializeEx failed: 0x%08X - %s"),
			static_cast<uint32>(ComResult), *GetPlayCheckComErrorMessage(ComResult));
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Encoder: %ls", *LastError);
		return false;
	}

	// MFStartup is reference counted; paired with MFShutdown in ReleaseAll.
	MP4_ENC_CHECK_HR(MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET));
	bMediaFoundationStarted = true;

	if (SourceWidth <= MaxEncodedWidth && SourceHeight <= MaxEncodedHeight)
	{
		ContentWidth = SourceWidth;
		ContentHeight = SourceHeight;
		EncodedWidth = RoundUpToEven(SourceWidth);
		EncodedHeight = RoundUpToEven(SourceHeight);
	}
	else
	{
		const double FitScale = FMath::Min(
			static_cast<double>(MaxEncodedWidth) / SourceWidth, static_cast<double>(MaxEncodedHeight) / SourceHeight);
		ContentWidth = FMath::Max(2, RoundDownToEven(FMath::FloorToInt32(SourceWidth * FitScale)));
		ContentHeight = FMath::Max(2, RoundDownToEven(FMath::FloorToInt32(SourceHeight * FitScale)));
		EncodedWidth = ContentWidth;
		EncodedHeight = ContentHeight;
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckMp4Encoder: source %dx%d exceeds the %dx%d H.264 maximum -- every frame is scaled down to %dx%d",
			SourceWidth, SourceHeight, MaxEncodedWidth, MaxEncodedHeight, EncodedWidth, EncodedHeight);
	}

	// Written beside the output and moved over it only once finalized, so a cancelled or failed encode
	// never costs the mp4 already there. It keeps the .mp4 extension, which is what makes the sink
	// writer choose the MPEG-4 container.
	PartialPath = FPaths::GetPath(OutputPath) / FPaths::GetBaseFilename(OutputPath) + TEXT(".partial.mp4");
	IFileManager& FileManager = IFileManager::Get();
	// Said aloud: a partial left here may be a finished encode whose final move failed, kept as the only
	// copy of its footage, and this encode is about to replace it.
	if (FileManager.FileSize(*PartialPath) > 0)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckMp4Encoder: replacing %ls, left by an earlier encode (a finished one whose move failed is kept there)",
			*PartialPath);
	}
	if (!DeletePlayCheckEncoderFile(PartialPath, TEXT("a partial file left by an earlier encode")))
	{
		LastError = FString::Printf(TEXT("could not delete the stale partial file at %s"), *PartialPath);
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Encoder: %ls", *LastError);
		return false;
	}
	FileManager.MakeDirectory(*FPaths::GetPath(OutputPath), true);

	Impl = MakeUnique<FImpl>();

	TRefCountPtr<IMFAttributes> WriterAttributes;
	// MF_MPEG4SINK_MOOV_BEFORE_MDAT is deliberately not set: on a URL-opened stream Finalize fails with
	// E_ACCESSDENIED, and on a read/write stream it wrote chunk offsets that no longer matched the moved
	// mdat, so every sample failed to decode. The moov stays at the end, which a local file does not mind.
	MP4_ENC_CHECK_HR(MFCreateAttributes(WriterAttributes.GetInitReference(), 2));
	MP4_ENC_CHECK_HR(WriterAttributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE));
	MP4_ENC_CHECK_HR(WriterAttributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, FALSE));
	MP4_ENC_CHECK_HR(MFCreateSinkWriterFromURL(*PartialPath, nullptr, WriterAttributes, Impl->Writer.GetInitReference()));

	const int64 BitrateBitsPerSecond = FMath::Clamp(
		static_cast<int64>(EncodedWidth) * EncodedHeight * Fps / 5, static_cast<int64>(2000000), static_cast<int64>(50000000));

	TRefCountPtr<IMFMediaType> OutputType;
	MP4_ENC_CHECK_HR(MFCreateMediaType(OutputType.GetInitReference()));
	MP4_ENC_CHECK_HR(OutputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
	MP4_ENC_CHECK_HR(OutputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264));
	MP4_ENC_CHECK_HR(OutputType->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(BitrateBitsPerSecond)));
	MP4_ENC_CHECK_HR(MFSetAttributeRatio(OutputType, MF_MT_FRAME_RATE, static_cast<UINT32>(Fps), 1));
	MP4_ENC_CHECK_HR(MFSetAttributeSize(OutputType, MF_MT_FRAME_SIZE, static_cast<UINT32>(EncodedWidth), static_cast<UINT32>(EncodedHeight)));
	MP4_ENC_CHECK_HR(MFSetAttributeRatio(OutputType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
	MP4_ENC_CHECK_HR(OutputType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
	MP4_ENC_CHECK_HR(OutputType->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High));
	MP4_ENC_CHECK_HR(OutputType->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709));
	MP4_ENC_CHECK_HR(OutputType->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_sRGB));
	MP4_ENC_CHECK_HR(OutputType->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709));
	MP4_ENC_CHECK_HR(OutputType->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235));

	DWORD AssignedStreamIndex = 0;
	MP4_ENC_CHECK_HR(Impl->Writer->AddStream(OutputType, &AssignedStreamIndex));
	StreamIndex = AssignedStreamIndex;

	// A positive stride and an explicit sample size make every encoder read the frame top-down.
	const UINT32 InputStride = static_cast<UINT32>(EncodedWidth) * 4;
	TRefCountPtr<IMFMediaType> InputType;
	MP4_ENC_CHECK_HR(MFCreateMediaType(InputType.GetInitReference()));
	MP4_ENC_CHECK_HR(InputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
	MP4_ENC_CHECK_HR(InputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32));
	MP4_ENC_CHECK_HR(MFSetAttributeRatio(InputType, MF_MT_FRAME_RATE, static_cast<UINT32>(Fps), 1));
	MP4_ENC_CHECK_HR(MFSetAttributeSize(InputType, MF_MT_FRAME_SIZE, static_cast<UINT32>(EncodedWidth), static_cast<UINT32>(EncodedHeight)));
	MP4_ENC_CHECK_HR(MFSetAttributeRatio(InputType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
	MP4_ENC_CHECK_HR(InputType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
	MP4_ENC_CHECK_HR(InputType->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE));
	MP4_ENC_CHECK_HR(InputType->SetUINT32(MF_MT_DEFAULT_STRIDE, InputStride));
	MP4_ENC_CHECK_HR(InputType->SetUINT32(MF_MT_SAMPLE_SIZE, InputStride * static_cast<UINT32>(EncodedHeight)));

	const auto MakeEncoderParameters = [this, KeyframeIntervalFrames, BitrateBitsPerSecond](const bool bQualityMode,
		TRefCountPtr<IMFAttributes>& OutParameters) -> bool
	{
		MP4_ENC_CHECK_HR(MFCreateAttributes(OutParameters.GetInitReference(), 5));
		if (bQualityMode)
		{
			MP4_ENC_CHECK_HR(OutParameters->SetUINT32(CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_Quality));
			MP4_ENC_CHECK_HR(OutParameters->SetUINT32(CODECAPI_AVEncCommonQuality, 80));
		}
		else
		{
			MP4_ENC_CHECK_HR(OutParameters->SetUINT32(CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_UnconstrainedVBR));
			MP4_ENC_CHECK_HR(OutParameters->SetUINT32(CODECAPI_AVEncCommonMeanBitRate, static_cast<UINT32>(BitrateBitsPerSecond)));
		}
		MP4_ENC_CHECK_HR(OutParameters->SetUINT32(CODECAPI_AVEncMPVGOPSize, static_cast<UINT32>(KeyframeIntervalFrames)));
		MP4_ENC_CHECK_HR(OutParameters->SetUINT32(CODECAPI_AVEncMPVDefaultBPictureCount, 0));
		MP4_ENC_CHECK_HR(OutParameters->SetUINT32(CODECAPI_AVLowLatencyMode, FALSE));
		return true;
	};

	TRefCountPtr<IMFAttributes> QualityParameters;
	if (!MakeEncoderParameters(true, QualityParameters))
	{
		return false;
	}
	const HRESULT QualityResult = Impl->Writer->SetInputMediaType(StreamIndex, InputType, QualityParameters);
	if (SUCCEEDED(QualityResult))
	{
		RateControlModeName = TEXT("quality 80");
	}
	else
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckMp4Encoder: the H.264 encoder refused quality-based rate control (0x%08X - %ls) -- falling back to unconstrained VBR at %lld bps",
			static_cast<uint32>(QualityResult), *GetPlayCheckComErrorMessage(QualityResult), BitrateBitsPerSecond);
		TRefCountPtr<IMFAttributes> BitrateParameters;
		if (!MakeEncoderParameters(false, BitrateParameters))
		{
			return false;
		}
		MP4_ENC_CHECK_HR(Impl->Writer->SetInputMediaType(StreamIndex, InputType, BitrateParameters));
		RateControlModeName = TEXT("unconstrained VBR");
	}

	MP4_ENC_CHECK_HR(Impl->Writer->BeginWriting());

	bInitialized = true;
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckMp4Encoder: writing %ls (published as %ls when finalized) -- source %dx%d, encoded %dx%d @ %d fps, %lld bps, rate control %ls, GOP %d, thread %u",
		*PartialPath, *OutputPath, SourceWidth, SourceHeight, EncodedWidth, EncodedHeight, Fps, BitrateBitsPerSecond,
		*RateControlModeName, KeyframeIntervalFrames, OwningThreadId);
	return true;
}

bool FPlayCheckMp4Encoder::WriteFrame(TConstArrayView<FColor> Pixels, const int32 Width, const int32 Height)
{
	check(FPlatformTLS::GetCurrentThreadId() == OwningThreadId);
	check(bInitialized && !bFinalized);
	check(Width > 0 && Height > 0);
	check(Pixels.Num() == static_cast<int64>(Width) * Height);

	const FColor* ContentPixels = Pixels.GetData();
	if (Width != ContentWidth || Height != ContentHeight)
	{
		if ((Width != SourceWidth || Height != SourceHeight) && !bWarnedMismatchedFrameSize)
		{
			bWarnedMismatchedFrameSize = true;
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckMp4Encoder: frame %d is %dx%d but the encode started at %dx%d -- resizing it and any other mismatched frame to %dx%d",
				FramesWritten, Width, Height, SourceWidth, SourceHeight, ContentWidth, ContentHeight);
		}
		ResizedPixels.SetNumUninitialized(ContentWidth * ContentHeight);
		const FImageView SourceView(Pixels.GetData(), Width, Height, EGammaSpace::sRGB);
		const FImageView ContentView(ResizedPixels.GetData(), ContentWidth, ContentHeight, EGammaSpace::sRGB);
		FImageCore::ResizeImage(SourceView, ContentView);
		ContentPixels = ResizedPixels.GetData();
	}

	const DWORD BufferBytes = static_cast<DWORD>(EncodedWidth) * static_cast<DWORD>(EncodedHeight) * 4;
	TRefCountPtr<IMFMediaBuffer> Buffer;
	MP4_ENC_CHECK_HR(MFCreateMemoryBuffer(BufferBytes, Buffer.GetInitReference()));

	BYTE* Destination = nullptr;
	MP4_ENC_CHECK_HR(Buffer->Lock(&Destination, nullptr, nullptr));
	FColor* const DestinationPixels = reinterpret_cast<FColor*>(Destination);
	for (int32 Row = 0; Row < EncodedHeight; ++Row)
	{
		const FColor* const SourceRow = ContentPixels + static_cast<int64>(FMath::Min(Row, ContentHeight - 1)) * ContentWidth;
		FColor* const DestinationRow = DestinationPixels + static_cast<int64>(Row) * EncodedWidth;
		FMemory::Memcpy(DestinationRow, SourceRow, static_cast<SIZE_T>(ContentWidth) * sizeof(FColor));
		for (int32 Column = ContentWidth; Column < EncodedWidth; ++Column)
		{
			DestinationRow[Column] = SourceRow[ContentWidth - 1];
		}
	}
	MP4_ENC_CHECK_HR(Buffer->Unlock());
	MP4_ENC_CHECK_HR(Buffer->SetCurrentLength(BufferBytes));

	// Each time is computed from the frame index rather than accumulated, so no rounding drifts.
	constexpr int64 HundredNanosecondsPerSecond = 10000000;
	const int64 SampleTime = static_cast<int64>(FramesWritten) * HundredNanosecondsPerSecond / Fps;
	const int64 NextSampleTime = (static_cast<int64>(FramesWritten) + 1) * HundredNanosecondsPerSecond / Fps;

	TRefCountPtr<IMFSample> Sample;
	MP4_ENC_CHECK_HR(MFCreateSample(Sample.GetInitReference()));
	MP4_ENC_CHECK_HR(Sample->AddBuffer(Buffer));
	MP4_ENC_CHECK_HR(Sample->SetSampleTime(static_cast<LONGLONG>(SampleTime)));
	MP4_ENC_CHECK_HR(Sample->SetSampleDuration(static_cast<LONGLONG>(NextSampleTime - SampleTime)));
	MP4_ENC_CHECK_HR(Impl->Writer->WriteSample(StreamIndex, Sample));
	++FramesWritten;
	return true;
}

bool FPlayCheckMp4Encoder::Finalize()
{
	check(FPlatformTLS::GetCurrentThreadId() == OwningThreadId);
	check(bInitialized && !bFinalized);

	MP4_ENC_CHECK_HR(Impl->Writer->Finalize());
	ReleaseAll();
	bContainerComplete = true;

	const int64 FileBytes = IFileManager::Get().FileSize(*PartialPath);
	// Deleted first rather than left to Move's replace flag: the generic file manager's Move does not
	// honour bEvenIfReadOnly, so a read-only mp4 there (a Perforce-synced copy, say) failed a good encode.
	if (!DeletePlayCheckEncoderFile(OutputPath, TEXT("replaced by the finished encode")))
	{
		LastError = FString::Printf(TEXT("could not replace the existing %s with the finished encode, which is kept at %s"), *OutputPath, *PartialPath);
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Encoder: %ls", *LastError);
		return false;
	}
	if (!IFileManager::Get().Move(*OutputPath, *PartialPath, true, true))
	{
		LastError = FString::Printf(TEXT("could not move the finished encode over %s; it is kept at %s"), *OutputPath, *PartialPath);
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Encoder: %ls", *LastError);
		return false;
	}
	bFinalized = true;
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckMp4Encoder: finalized %ls -- %d frames at %dx%d, %lld bytes",
		*OutputPath, FramesWritten, EncodedWidth, EncodedHeight, FileBytes);
	return true;
}

void FPlayCheckMp4Encoder::Abandon()
{
	check(!bFinalized);
	ReleaseAll();
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckMp4Encoder: abandoned the encode of %ls after %d frames",
		*OutputPath, FramesWritten);
	// Empty when Initialize failed before naming it, in which case no partial file was created. A
	// container Finalize completed but could not move is the only copy of the footage, and stays.
	if (bContainerComplete)
	{
		UE_LOGF(LogPlayCheck, Warning, "FPlayCheckMp4Encoder: kept the finished but unpublished %ls", *PartialPath);
	}
	else if (!PartialPath.IsEmpty())
	{
		DeletePlayCheckEncoderFile(PartialPath, TEXT("the partial file of an abandoned encode"));
	}
}

void FPlayCheckMp4Encoder::ReleaseAll()
{
	if (HoldsResources())
	{
		check(FPlatformTLS::GetCurrentThreadId() == OwningThreadId);
	}
	if (Impl.IsValid())
	{
		Impl->Writer.SafeRelease();
		Impl.Reset();
	}
	if (bMediaFoundationStarted)
	{
		MFShutdown();
		bMediaFoundationStarted = false;
	}
	if (bComInitialized)
	{
		::CoUninitialize();
		bComInitialized = false;
	}
	bInitialized = false;
}

#undef MP4_ENC_CHECK_HR

#include "Windows/HideWindowsPlatformTypes.h"

#else // !PLATFORM_WINDOWS

struct FPlayCheckMp4Encoder::FImpl {};

FPlayCheckMp4Encoder::FPlayCheckMp4Encoder() = default;
FPlayCheckMp4Encoder::~FPlayCheckMp4Encoder() = default;

bool FPlayCheckMp4Encoder::HoldsResources() const { return false; }

bool FPlayCheckMp4Encoder::Initialize(const FString&, const int32, const int32, const int32, const int32)
{
	LastError = TEXT("mp4 encoding is only supported on Windows (Media Foundation)");
	return false;
}

bool FPlayCheckMp4Encoder::WriteFrame(TConstArrayView<FColor>, const int32, const int32)
{
	LastError = TEXT("mp4 encoding is only supported on Windows (Media Foundation)");
	return false;
}

bool FPlayCheckMp4Encoder::Finalize()
{
	LastError = TEXT("mp4 encoding is only supported on Windows (Media Foundation)");
	return false;
}

void FPlayCheckMp4Encoder::Abandon() {}
void FPlayCheckMp4Encoder::ReleaseAll() {}

#endif // PLATFORM_WINDOWS

namespace UE::PlayCheck
{
	FPlayCheckMp4EncodeOutcome EncodeFrameSequenceOnWorker(const FString& AbsoluteMp4Path, const int32 FrameCount, const int32 Fps,
		const int32 KeyframeIntervalFrames,
		TUniqueFunction<bool(int32 FrameIndex, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, FString& OutError)>&& ProduceFrame)
	{
		// Waited on through an event rather than TTask::Wait, which runs a task that has not started
		// yet inline on the waiting thread; the encode must stay on a worker in the multithreaded apartment.
		if (!FPlatformProcess::SupportsMultithreading())
		{
			UE_LOGF(LogPlayCheck, Log, "UE::PlayCheck::EncodeFrameSequenceOnWorker: no worker threads -- encoding %ls inline", *AbsoluteMp4Path);
			const std::atomic<bool> bNeverCancelled(false);
			return EncodeFrameSequence(AbsoluteMp4Path, FrameCount, Fps, KeyframeIntervalFrames, ProduceFrame, bNeverCancelled);
		}

		const FSharedEventRef EncodeFinished;
		UE::Tasks::TTask<FPlayCheckMp4EncodeOutcome> Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
			[AbsoluteMp4Path, FrameCount, Fps, KeyframeIntervalFrames, ProduceFrame = MoveTemp(ProduceFrame), EncodeFinished]()
			{
				const std::atomic<bool> bNeverCancelled(false);
				const FPlayCheckMp4EncodeOutcome Outcome =
					EncodeFrameSequence(AbsoluteMp4Path, FrameCount, Fps, KeyframeIntervalFrames, ProduceFrame, bNeverCancelled);
				EncodeFinished->Trigger();
				return Outcome;
			},
			UE::Tasks::ETaskPriority::BackgroundNormal);
		EncodeFinished->Wait();
		return Task.GetResult();
	}

	FPlayCheckMp4EncodeOutcome EncodeFrameSequence(const FString& AbsoluteMp4Path, const int32 FrameCount, const int32 Fps,
		const int32 KeyframeIntervalFrames,
		TFunctionRef<bool(int32 FrameIndex, TArray<FColor>& OutPixels, int32& OutWidth, int32& OutHeight, FString& OutError)> ProduceFrame,
		const std::atomic<bool>& bCancelRequested)
	{
		check(FrameCount > 0 && Fps > 0 && KeyframeIntervalFrames > 0);

		const double StartSeconds = FPlatformTime::Seconds();
		UE_LOGF(LogPlayCheck, Log,
			"UE::PlayCheck::EncodeFrameSequence: %d frames @ %d fps -> %ls (thread %u)",
			FrameCount, Fps, *AbsoluteMp4Path, FPlatformTLS::GetCurrentThreadId());

		FPlayCheckMp4EncodeOutcome Outcome;
		FPlayCheckMp4Encoder Encoder;
		bool bEncoderStarted = false;
		TArray<FColor> FramePixels;

		const auto AbandonPartial = [&Encoder, &bEncoderStarted]()
		{
			if (bEncoderStarted)
			{
				Encoder.Abandon();
			}
		};

		bool bFailed = false;
		for (int32 FrameIndex = 0; FrameIndex < FrameCount; ++FrameIndex)
		{
			if (bCancelRequested.load())
			{
				AbandonPartial();
				Outcome.bCancelled = true;
				Outcome.Error = FString::Printf(TEXT("cancelled before frame %d of %d"), FrameIndex, FrameCount);
				break;
			}

			int32 FrameWidth = 0;
			int32 FrameHeight = 0;
			FString ProducerError;
			if (!ProduceFrame(FrameIndex, FramePixels, FrameWidth, FrameHeight, ProducerError))
			{
				Outcome.Error = FString::Printf(TEXT("frame %d: %s"), FrameIndex, *ProducerError);
				bFailed = true;
				break;
			}
			// The encoder asserts these; from a producer they are a failed encode, not a crash.
			if (FrameWidth <= 0 || FrameHeight <= 0 || FramePixels.Num() != static_cast<int64>(FrameWidth) * FrameHeight)
			{
				Outcome.Error = FString::Printf(TEXT("frame %d: the producer returned a %dx%d frame with %d pixels"),
					FrameIndex, FrameWidth, FrameHeight, FramePixels.Num());
				bFailed = true;
				break;
			}

			if (FrameIndex == 0)
			{
				bEncoderStarted = true;
				if (!Encoder.Initialize(AbsoluteMp4Path, FrameWidth, FrameHeight, Fps, KeyframeIntervalFrames))
				{
					Outcome.Error = Encoder.GetLastError();
					bFailed = true;
					break;
				}
			}

			if (!Encoder.WriteFrame(FramePixels, FrameWidth, FrameHeight))
			{
				Outcome.Error = FString::Printf(TEXT("frame %d: %s"), FrameIndex, *Encoder.GetLastError());
				bFailed = true;
				break;
			}
		}

		if (!bFailed && !Outcome.bCancelled)
		{
			if (Encoder.Finalize())
			{
				Outcome.bSuccess = true;
			}
			else
			{
				Outcome.Error = Encoder.GetLastError();
				bFailed = true;
			}
		}
		bool bOlderMp4Removed = true;
		if (bFailed)
		{
			AbandonPartial();
			bOlderMp4Removed = DeletePlayCheckEncoderFile(AbsoluteMp4Path,
				TEXT("the encode failed, and an older mp4 there must not read as its result"));
		}

		Outcome.FramesWritten = Encoder.GetFramesWritten();
		Outcome.EncodedWidth = Encoder.GetEncodedWidth();
		Outcome.EncodedHeight = Encoder.GetEncodedHeight();
		Outcome.Seconds = FPlatformTime::Seconds() - StartSeconds;

		const TCHAR* const OutcomeName = Outcome.bSuccess ? TEXT("ok") : (Outcome.bCancelled ? TEXT("cancelled") : TEXT("failed"));
		const double MillisecondsPerFrame = Outcome.FramesWritten > 0 ? Outcome.Seconds * 1000.0 / Outcome.FramesWritten : 0.0;
		if (Outcome.bSuccess)
		{
			UE_LOGF(LogPlayCheck, Log,
				"UE::PlayCheck::EncodeFrameSequence: %ls -- %d frames at %dx%d in %.2f s (%.1f ms per frame) -> %ls",
				OutcomeName, Outcome.FramesWritten, Outcome.EncodedWidth, Outcome.EncodedHeight, Outcome.Seconds,
				MillisecondsPerFrame, *AbsoluteMp4Path);
		}
		else if (Outcome.bCancelled)
		{
			UE_LOGF(LogPlayCheck, Log,
				"UE::PlayCheck::EncodeFrameSequence: %ls -- %d of %d frames written in %.2f s, partial deleted, %ls left as it was: %ls",
				OutcomeName, Outcome.FramesWritten, FrameCount, Outcome.Seconds, *AbsoluteMp4Path, *Outcome.Error);
		}
		else
		{
			UE_LOGF(LogPlayCheck, Warning,
				"UE::PlayCheck::EncodeFrameSequence: %ls -- %d of %d frames at %dx%d in %.2f s (%.1f ms per frame), %ls %ls: %ls",
				OutcomeName, Outcome.FramesWritten, FrameCount, Outcome.EncodedWidth, Outcome.EncodedHeight, Outcome.Seconds,
				MillisecondsPerFrame, bOlderMp4Removed ? TEXT("no mp4 left at") : TEXT("an older mp4 could NOT be removed from"),
				*AbsoluteMp4Path, *Outcome.Error);
		}
		return Outcome;
	}
}
