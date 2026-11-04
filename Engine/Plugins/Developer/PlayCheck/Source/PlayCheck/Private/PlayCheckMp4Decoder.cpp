// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckMp4Decoder.h"
#include "PlayCheckModule.h"
#include "PlayCheckMp4Encoder.h"

#include "HAL/PlatformTLS.h"

#if PLATFORM_WINDOWS

#include "Templates/RefCounting.h"

#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include <objbase.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
THIRD_PARTY_INCLUDES_END

// Logs, records the failure in OutError and returns false.
#define MP4_DEC_CHECK_HR(COM_call) \
	{ \
		const HRESULT DecoderResult_ = (COM_call); \
		if (FAILED(DecoderResult_)) \
		{ \
			OutError = FString::Printf(TEXT("%s: `%s` failed: 0x%08X - %s"), *Path, TEXT(#COM_call), \
				static_cast<uint32>(DecoderResult_), *GetPlayCheckComErrorMessage(DecoderResult_)); \
			UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Decoder: %ls", *OutError); \
			return false; \
		} \
	}

struct FPlayCheckMp4Decoder::FImpl
{
	TRefCountPtr<IMFSourceReader> Reader;
};

FPlayCheckMp4Decoder::FPlayCheckMp4Decoder() = default;

FPlayCheckMp4Decoder::~FPlayCheckMp4Decoder()
{
	Close();
}

bool FPlayCheckMp4Decoder::HoldsResources() const
{
	return Impl.IsValid() || bMediaFoundationStarted || bComInitialized;
}

bool FPlayCheckMp4Decoder::Open(const FString& AbsoluteMp4Path, FString& OutError)
{
	check(!bOpen && !HoldsResources());
	OwningThreadId = FPlatformTLS::GetCurrentThreadId();
	Path = AbsoluteMp4Path;
	FramesRead = 0;
	DurationSeconds = 0.0;

	if (!IsPlayCheckMediaFoundationAvailable())
	{
		OutError = FString::Printf(TEXT("%s: Media Foundation is not installed on this machine (mfplat.dll or mfreadwrite.dll did not load)"), *Path);
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Decoder: %ls", *OutError);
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
			"FPlayCheckMp4Decoder: thread %u is already in a single-threaded COM apartment; using it as it is", OwningThreadId);
	}
	else
	{
		OutError = FString::Printf(TEXT("%s: CoInitializeEx failed: 0x%08X - %s"), *Path, static_cast<uint32>(ComResult), *GetPlayCheckComErrorMessage(ComResult));
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Decoder: %ls", *OutError);
		return false;
	}

	// Released again by Close on any failure below, so a failed Open holds nothing.
	const auto OpenReader = [this, &OutError]() -> bool
	{
		// MFStartup is reference counted; paired with MFShutdown in Close.
		MP4_DEC_CHECK_HR(MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET));
		bMediaFoundationStarted = true;

		Impl = MakeUnique<FImpl>();
		TRefCountPtr<IMFAttributes> ReaderAttributes;
		MP4_DEC_CHECK_HR(MFCreateAttributes(ReaderAttributes.GetInitReference(), 1));
		// The Video Processor MFT converts the decoder's NV12 to RGB32 with the stream's own colour matrix. The
		// source reader's basic MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING converts every stream as BT.601, which
		// shifted a BT.709 clip's green by 21 code values.
		MP4_DEC_CHECK_HR(ReaderAttributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE));
		MP4_DEC_CHECK_HR(MFCreateSourceReaderFromURL(*Path, ReaderAttributes, Impl->Reader.GetInitReference()));
		MP4_DEC_CHECK_HR(Impl->Reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE));
		MP4_DEC_CHECK_HR(Impl->Reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), TRUE));

		TRefCountPtr<IMFMediaType> OutputType;
		MP4_DEC_CHECK_HR(MFCreateMediaType(OutputType.GetInitReference()));
		MP4_DEC_CHECK_HR(OutputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
		MP4_DEC_CHECK_HR(OutputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32));
		MP4_DEC_CHECK_HR(Impl->Reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, OutputType));
		if (!ReadCurrentFormat(OutError))
		{
			return false;
		}

		PROPVARIANT DurationVariant;
		PropVariantInit(&DurationVariant);
		if (SUCCEEDED(Impl->Reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &DurationVariant))
			&& DurationVariant.vt == VT_UI8)
		{
			DurationSeconds = static_cast<double>(DurationVariant.uhVal.QuadPart) / 1.0e7;
		}
		PropVariantClear(&DurationVariant);
		return true;
	};
	if (!OpenReader())
	{
		Close();
		return false;
	}

	bOpen = true;
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckMp4Decoder: opened %ls -- %dx%d (decoded buffer %dx%d, stride %d, aperture at %d,%d), %.3f s, thread %u",
		*Path, Width, Height, BufferWidth, BufferHeight, DefaultStride, ApertureX, ApertureY, DurationSeconds, OwningThreadId);
	return true;
}

bool FPlayCheckMp4Decoder::ReadCurrentFormat(FString& OutError)
{
	TRefCountPtr<IMFMediaType> CurrentType;
	MP4_DEC_CHECK_HR(Impl->Reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), CurrentType.GetInitReference()));
	UINT32 FrameWidth = 0;
	UINT32 FrameHeight = 0;
	MP4_DEC_CHECK_HR(MFGetAttributeSize(CurrentType, MF_MT_FRAME_SIZE, &FrameWidth, &FrameHeight));
	BufferWidth = static_cast<int32>(FrameWidth);
	BufferHeight = static_cast<int32>(FrameHeight);

	// The stride, signed: a negative one means the rows are stored bottom-up.
	UINT32 StrideBits = 0;
	if (SUCCEEDED(CurrentType->GetUINT32(MF_MT_DEFAULT_STRIDE, &StrideBits)))
	{
		DefaultStride = static_cast<int32>(StrideBits);
	}
	else
	{
		LONG ComputedStride = 0;
		MP4_DEC_CHECK_HR(MFGetStrideForBitmapInfoHeader(MFVideoFormat_RGB32.Data1, FrameWidth, &ComputedStride));
		DefaultStride = static_cast<int32>(ComputedStride);
	}

	// A decoder pads to whole macroblocks (a 180-high stream decodes 192 high); the aperture is the picture.
	MFVideoArea Aperture;
	UINT32 ApertureBytes = 0;
	if (SUCCEEDED(CurrentType->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&Aperture), sizeof(Aperture), &ApertureBytes))
		&& ApertureBytes == sizeof(Aperture) && Aperture.Area.cx > 0 && Aperture.Area.cy > 0)
	{
		ApertureX = Aperture.OffsetX.value;
		ApertureY = Aperture.OffsetY.value;
		Width = FMath::Min(static_cast<int32>(Aperture.Area.cx), BufferWidth - ApertureX);
		Height = FMath::Min(static_cast<int32>(Aperture.Area.cy), BufferHeight - ApertureY);
	}
	else
	{
		ApertureX = 0;
		ApertureY = 0;
		Width = BufferWidth;
		Height = BufferHeight;
	}
	if (Width <= 0 || Height <= 0 || FMath::Abs(DefaultStride) < BufferWidth * 4)
	{
		OutError = FString::Printf(TEXT("%s: the decoder reported an unusable RGB32 format (%dx%d, stride %d, picture %dx%d)"),
			*Path, BufferWidth, BufferHeight, DefaultStride, Width, Height);
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Decoder: %ls", *OutError);
		return false;
	}
	return true;
}

bool FPlayCheckMp4Decoder::ReadNextFrame(TArray<FColor>& OutPixels, double& OutPresentationSeconds, bool& bOutEndOfStream, FString& OutError)
{
	check(FPlatformTLS::GetCurrentThreadId() == OwningThreadId);
	check(bOpen);
	bOutEndOfStream = false;

	TRefCountPtr<IMFSample> Sample;
	LONGLONG SampleTime = 0;
	// A read can deliver no sample (a gap in the stream) or announce a new output size; both are read past.
	while (!Sample.IsValid())
	{
		DWORD StreamFlags = 0;
		MP4_DEC_CHECK_HR(Impl->Reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &StreamFlags,
			&SampleTime, Sample.GetInitReference()));
		if ((StreamFlags & MF_SOURCE_READERF_ERROR) != 0)
		{
			OutError = FString::Printf(TEXT("%s: the source reader reported a stream error after %d frames"), *Path, FramesRead);
			UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Decoder: %ls", *OutError);
			return false;
		}
		if ((StreamFlags & MF_SOURCE_READERF_ENDOFSTREAM) != 0)
		{
			bOutEndOfStream = true;
			return true;
		}
		if ((StreamFlags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) != 0 && !ReadCurrentFormat(OutError))
		{
			return false;
		}
	}

	TRefCountPtr<IMFMediaBuffer> Buffer;
	MP4_DEC_CHECK_HR(Sample->ConvertToContiguousBuffer(Buffer.GetInitReference()));
	// A 2D buffer reports its own pitch, signed, with the first scanline; a plain one is laid out at the type's
	// default stride, bottom-up when that is negative.
	TRefCountPtr<IMF2DBuffer> Buffer2D;
	BYTE* FirstScanline = nullptr;
	LONG Pitch = 0;
	BYTE* LockedBytes = nullptr;
	const bool bTwoDimensional = SUCCEEDED(Buffer->QueryInterface(IID_PPV_ARGS(Buffer2D.GetInitReference())));
	if (bTwoDimensional)
	{
		MP4_DEC_CHECK_HR(Buffer2D->Lock2D(&FirstScanline, &Pitch));
	}
	else
	{
		DWORD CurrentLength = 0;
		MP4_DEC_CHECK_HR(Buffer->Lock(&LockedBytes, nullptr, &CurrentLength));
		Pitch = DefaultStride;
		FirstScanline = Pitch >= 0 ? LockedBytes : LockedBytes + (static_cast<int64>(BufferHeight) - 1) * -Pitch;
		if (static_cast<int64>(CurrentLength) < static_cast<int64>(FMath::Abs(Pitch)) * BufferHeight)
		{
			Buffer->Unlock();
			OutError = FString::Printf(TEXT("%s: frame %d holds %u bytes, short of %dx%d at stride %d"), *Path, FramesRead,
				static_cast<uint32>(CurrentLength), BufferWidth, BufferHeight, static_cast<int32>(Pitch));
			UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Decoder: %ls", *OutError);
			return false;
		}
	}

	// RGB32 is B, G, R, X in memory, which is FColor's layout; the unused byte becomes an opaque alpha.
	OutPixels.SetNumUninitialized(Width * Height);
	for (int32 Row = 0; Row < Height; ++Row)
	{
		const BYTE* const SourceRow = FirstScanline + (static_cast<int64>(ApertureY) + Row) * Pitch + static_cast<int64>(ApertureX) * 4;
		FColor* const DestinationRow = OutPixels.GetData() + static_cast<int64>(Row) * Width;
		FMemory::Memcpy(DestinationRow, SourceRow, static_cast<SIZE_T>(Width) * sizeof(FColor));
		for (int32 Column = 0; Column < Width; ++Column)
		{
			DestinationRow[Column].A = 255;
		}
	}
	if (bTwoDimensional)
	{
		MP4_DEC_CHECK_HR(Buffer2D->Unlock2D());
	}
	else
	{
		MP4_DEC_CHECK_HR(Buffer->Unlock());
	}

	OutPresentationSeconds = static_cast<double>(SampleTime) / 1.0e7;
	++FramesRead;
	return true;
}

void FPlayCheckMp4Decoder::Close()
{
	if (HoldsResources())
	{
		check(FPlatformTLS::GetCurrentThreadId() == OwningThreadId);
		UE_LOGF(LogPlayCheck, Verbose, "FPlayCheckMp4Decoder: closing %ls after %d frames", *Path, FramesRead);
	}
	if (Impl.IsValid())
	{
		Impl->Reader.SafeRelease();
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
	bOpen = false;
}

#undef MP4_DEC_CHECK_HR

#include "Windows/HideWindowsPlatformTypes.h"

#else // !PLATFORM_WINDOWS

struct FPlayCheckMp4Decoder::FImpl {};

FPlayCheckMp4Decoder::FPlayCheckMp4Decoder() = default;
FPlayCheckMp4Decoder::~FPlayCheckMp4Decoder() = default;

bool FPlayCheckMp4Decoder::HoldsResources() const { return false; }

bool FPlayCheckMp4Decoder::Open(const FString& AbsoluteMp4Path, FString& OutError)
{
	OutError = FString::Printf(TEXT("%s: mp4 decoding is only supported on Windows (Media Foundation)"), *AbsoluteMp4Path);
	return false;
}

bool FPlayCheckMp4Decoder::ReadCurrentFormat(FString& OutError)
{
	OutError = TEXT("mp4 decoding is only supported on Windows (Media Foundation)");
	return false;
}

bool FPlayCheckMp4Decoder::ReadNextFrame(TArray<FColor>&, double&, bool&, FString& OutError)
{
	OutError = TEXT("mp4 decoding is only supported on Windows (Media Foundation)");
	return false;
}

void FPlayCheckMp4Decoder::Close() {}

#endif // PLATFORM_WINDOWS
