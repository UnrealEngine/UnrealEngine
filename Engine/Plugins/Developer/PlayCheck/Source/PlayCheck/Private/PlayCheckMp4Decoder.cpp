// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckMp4Decoder.h"
#include "PlayCheckModule.h"
#include "PlayCheckMp4Encoder.h"

#include "HAL/PlatformTLS.h"

#if PLATFORM_WINDOWS

#include "HAL/FileManager.h"
#include "Serialization/Archive.h"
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

namespace PlayCheckMp4DecoderPrivate
{
	constexpr uint32 BoxType(const ANSICHAR (&Name)[5])
	{
		return (static_cast<uint32>(Name[0]) << 24) | (static_cast<uint32>(Name[1]) << 16) | (static_cast<uint32>(Name[2]) << 8) | static_cast<uint32>(Name[3]);
	}

	struct FMp4Box
	{
		uint32 Type = 0;
		int64 PayloadOffset = 0;
		int64 End = 0;
	};

	// An out-of-range read returns 0 and sets bOverrun, checked once per box.
	struct FBigEndianReader
	{
		const uint8* Data = nullptr;
		int64 Num = 0;
		bool bOverrun = false;

		uint64 Read(const int64 Offset, const int32 Bytes)
		{
			if (Offset < 0 || Offset + Bytes > Num)
			{
				bOverrun = true;
				return 0;
			}
			uint64 Value = 0;
			for (int32 Index = 0; Index < Bytes; ++Index)
			{
				Value = (Value << 8) | Data[Offset + Index];
			}
			return Value;
		}

		bool ReadBox(const int64 Offset, const int64 End, FMp4Box& OutBox)
		{
			if (Offset + 8 > End)
			{
				return false;
			}
			int64 Size = static_cast<int64>(Read(Offset, 4));
			OutBox.Type = static_cast<uint32>(Read(Offset + 4, 4));
			OutBox.PayloadOffset = Offset + 8;
			if (Size == 1)
			{
				Size = static_cast<int64>(Read(Offset + 8, 8));
				OutBox.PayloadOffset = Offset + 16;
			}
			else if (Size == 0)
			{
				Size = End - Offset;
			}
			OutBox.End = Offset + Size;
			return !bOverrun && Size >= OutBox.PayloadOffset - Offset && OutBox.End <= End;
		}

		bool FindChild(const int64 Begin, const int64 End, const uint32 Type, FMp4Box& OutBox)
		{
			for (int64 Offset = Begin; ReadBox(Offset, End, OutBox); Offset = OutBox.End)
			{
				if (OutBox.Type == Type)
				{
					return true;
				}
			}
			return false;
		}
	};

	// Seconds to the end of the last fragment whose mdat is whole; 0 unless a parseable single-track fragmented mp4.
	// Media Foundation's duration comes from the mfra index, which can be a GOP short and is absent after a crash.
	double ReadFragmentedMp4DurationSeconds(const FString& Path)
	{
		const TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Path, FILEREAD_AllowWrite | FILEREAD_Silent));
		if (!File.IsValid())
		{
			return 0.0;
		}
		const int64 FileSize = File->TotalSize();
		constexpr int64 MaxIndexBoxBytes = 64 * 1024 * 1024;
		TArray<uint8> BoxBytes;
		uint64 Timescale = 0;
		uint64 TrackDefaultDuration = 0;
		uint64 DecodeEnd = 0;
		// A fragment's duration counts once the mdat after it is known to be whole.
		uint64 PendingFragmentEnd = 0;
		bool bFragmentPending = false;
		for (int64 Offset = 0; Offset + 8 <= FileSize;)
		{
			uint8 Header[16];
			const int32 HeaderBytes = static_cast<int32>(FMath::Min<int64>(UE_ARRAY_COUNT(Header), FileSize - Offset));
			File->Seek(Offset);
			File->Serialize(Header, HeaderBytes);
			FBigEndianReader HeaderReader{ Header, HeaderBytes };
			FMp4Box Box;
			const bool bWhole = HeaderReader.ReadBox(0, FileSize - Offset, Box);
			if (bFragmentPending && Box.Type == BoxType("mdat") && bWhole)
			{
				DecodeEnd = FMath::Max(DecodeEnd, PendingFragmentEnd);
			}
			bFragmentPending = false;
			if (!bWhole || File->IsError())
			{
				break;
			}
			const int64 BoxSize = Box.End;
			if (Box.Type == BoxType("moov") || Box.Type == BoxType("moof"))
			{
				if (BoxSize > MaxIndexBoxBytes)
				{
					return 0.0;
				}
				BoxBytes.SetNumUninitialized(static_cast<int32>(BoxSize));
				File->Seek(Offset);
				File->Serialize(BoxBytes.GetData(), BoxBytes.Num());
				if (File->IsError() || File->Tell() != Offset + BoxSize)
				{
					return 0.0;
				}
				FBigEndianReader Reader{ BoxBytes.GetData(), BoxBytes.Num() };
				FMp4Box Child;
				if (Box.Type == BoxType("moov"))
				{
					int32 TrackCount = 0;
					FMp4Box Track;
					for (int64 ChildOffset = Box.PayloadOffset; Reader.ReadBox(ChildOffset, Box.End, Child); ChildOffset = Child.End)
					{
						if (Child.Type == BoxType("trak"))
						{
							Track = Child;
							++TrackCount;
						}
						else if (Child.Type == BoxType("mvex"))
						{
							FMp4Box Trex;
							if (Reader.FindChild(Child.PayloadOffset, Child.End, BoxType("trex"), Trex))
							{
								// version/flags, track_ID, default_sample_description_index, default_sample_duration
								TrackDefaultDuration = Reader.Read(Trex.PayloadOffset + 12, 4);
							}
						}
					}
					FMp4Box Media;
					FMp4Box MediaHeader;
					if (TrackCount != 1 || !Reader.FindChild(Track.PayloadOffset, Track.End, BoxType("mdia"), Media)
						|| !Reader.FindChild(Media.PayloadOffset, Media.End, BoxType("mdhd"), MediaHeader))
					{
						return 0.0;
					}
					// Version 1 has 64-bit creation and modification times before the timescale.
					const bool bVersion1 = Reader.Read(MediaHeader.PayloadOffset, 1) == 1;
					Timescale = Reader.Read(MediaHeader.PayloadOffset + (bVersion1 ? 20 : 12), 4);
				}
				else
				{
					uint64 FragmentEnd = DecodeEnd;
					for (int64 ChildOffset = Box.PayloadOffset; Reader.ReadBox(ChildOffset, Box.End, Child); ChildOffset = Child.End)
					{
						if (Child.Type != BoxType("traf"))
						{
							continue;
						}
						uint64 DefaultDuration = TrackDefaultDuration;
						uint64 TrackTime = DecodeEnd;
						FMp4Box TrackChild;
						for (int64 TrackOffset = Child.PayloadOffset; Reader.ReadBox(TrackOffset, Child.End, TrackChild); TrackOffset = TrackChild.End)
						{
							const int64 Payload = TrackChild.PayloadOffset;
							const uint32 Flags = static_cast<uint32>(Reader.Read(Payload, 4)) & 0xffffff;
							if (TrackChild.Type == BoxType("tfhd") && (Flags & 0x08) != 0)
							{
								// track_ID, then base_data_offset (0x01) and sample_description_index (0x02) when present.
								DefaultDuration = Reader.Read(Payload + 8 + ((Flags & 0x01) != 0 ? 8 : 0) + ((Flags & 0x02) != 0 ? 4 : 0), 4);
							}
							else if (TrackChild.Type == BoxType("tfdt"))
							{
								TrackTime = Reader.Read(Payload + 4, Reader.Read(Payload, 1) == 1 ? 8 : 4);
							}
							else if (TrackChild.Type == BoxType("trun"))
							{
								const uint64 SampleCount = Reader.Read(Payload + 4, 4);
								// data_offset (0x01) and first_sample_flags (0x04) precede the per-sample fields.
								int64 SampleOffset = Payload + 8 + ((Flags & 0x01) != 0 ? 4 : 0) + ((Flags & 0x04) != 0 ? 4 : 0);
								const int32 SampleBytes = 4 * (((Flags & 0x100) != 0) + ((Flags & 0x200) != 0) + ((Flags & 0x400) != 0) + ((Flags & 0x800) != 0));
								if ((Flags & 0x100) == 0 || SampleBytes == 0)
								{
									TrackTime += SampleCount * DefaultDuration;
								}
								else
								{
									for (uint64 Sample = 0; Sample < SampleCount && !Reader.bOverrun; ++Sample, SampleOffset += SampleBytes)
									{
										TrackTime += Reader.Read(SampleOffset, 4);
									}
								}
							}
						}
						FragmentEnd = FMath::Max(FragmentEnd, TrackTime);
					}
					PendingFragmentEnd = FragmentEnd;
					bFragmentPending = true;
				}
				if (Reader.bOverrun)
				{
					return 0.0;
				}
			}
			Offset += BoxSize;
		}
		return Timescale > 0 ? static_cast<double>(DecodeEnd) / static_cast<double>(Timescale) : 0.0;
	}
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
	bWarnedFrameRateConversion = false;
	DurationSeconds = 0.0;

	if (!IsPlayCheckMediaFoundationAvailable())
	{
		OutError = FString::Printf(TEXT("%s: Media Foundation is not installed on this machine (mfplat.dll, mfreadwrite.dll or mf.dll did not load)"), *Path);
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
		DisableFrameRateConversion();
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
		// MF_PD_DURATION is unreliable for a fragmented mp4; see PlayCheckMp4DecoderPrivate::ReadFragmentedMp4DurationSeconds.
		const double FragmentedDurationSeconds = PlayCheckMp4DecoderPrivate::ReadFragmentedMp4DurationSeconds(Path);
		if (FragmentedDurationSeconds > 0.0)
		{
			DurationSeconds = FragmentedDurationSeconds;
		}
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

void FPlayCheckMp4Decoder::DisableFrameRateConversion()
{
	// Left on, the video processor resamples to the rate declared from the first fragment, dropping or repeating frames
	// of a variable-rate mp4. Called again after a media type change, which may rebuild the chain.
	TRefCountPtr<IMFSourceReaderEx> ReaderEx;
	bool bFrameRateConversionLeftOn = false;
	if (SUCCEEDED(Impl->Reader->QueryInterface(IID_PPV_ARGS(ReaderEx.GetInitReference()))))
	{
		GUID Category = GUID_NULL;
		TRefCountPtr<IMFTransform> Transform;
		for (DWORD TransformIndex = 0; SUCCEEDED(ReaderEx->GetTransformForStream(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM),
				TransformIndex, &Category, Transform.GetInitReference())); ++TransformIndex)
		{
			TRefCountPtr<IMFAttributes> TransformAttributes;
			if (Category == MFT_CATEGORY_VIDEO_PROCESSOR && (FAILED(Transform->GetAttributes(TransformAttributes.GetInitReference()))
				|| FAILED(TransformAttributes->SetUINT32(MF_XVP_DISABLE_FRC, TRUE))))
			{
				bFrameRateConversionLeftOn = true;
			}
		}
	}
	if (bFrameRateConversionLeftOn && !bWarnedFrameRateConversion)
	{
		bWarnedFrameRateConversion = true;
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckMp4Decoder: could not turn off the video processor's frame rate conversion for %ls -- its frames may come back at evenly spaced times, some repeated or dropped",
			*Path);
	}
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
		if ((StreamFlags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) != 0)
		{
			DisableFrameRateConversion();
			if (!ReadCurrentFormat(OutError))
			{
				return false;
			}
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

void FPlayCheckMp4Decoder::DisableFrameRateConversion() {}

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
