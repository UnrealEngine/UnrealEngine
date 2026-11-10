// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckMp4Encoder.h"
#include "PlayCheckModule.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformTLS.h"
#include "HAL/Event.h"
#include "ImageCore.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"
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

EPlayCheckMp4Contents ReadPlayCheckMp4Contents(const FString& Path)
{
	// Without FILEREAD_AllowWrite, a file still being written fails to open and reads as Unreadable.
	const TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
	if (!File.IsValid())
	{
		return EPlayCheckMp4Contents::Unreadable;
	}
	const auto ReadBigEndian = [](const uint8* const Bytes, const int32 Count)
	{
		uint64 Value = 0;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Value = (Value << 8) | Bytes[Index];
		}
		return Value;
	};
	const auto FourCC = [](const ANSICHAR (&Name)[5])
	{
		return (static_cast<uint32>(Name[0]) << 24) | (static_cast<uint32>(Name[1]) << 16) | (static_cast<uint32>(Name[2]) << 8) | static_cast<uint32>(Name[3]);
	};
	// Any moof is footage: Media Foundation decodes the whole samples of a cut mdat. So is any byte of a top-level mdat, even
	// with no index to play it by. The file is finished when its last box is mfra.
	const int64 FileSize = File->TotalSize();
	bool bFragmentHeader = false;
	int32 WholeFragments = 0;
	bool bIndex = false;
	bool bData = false;
	bool bAfterFragmentHeader = false;
	bool bLastBoxIsFragmentIndex = false;
	int64 Offset = 0;
	while (Offset + 8 <= FileSize)
	{
		uint8 Header[16];
		const int32 HeaderBytes = static_cast<int32>(FMath::Min<int64>(UE_ARRAY_COUNT(Header), FileSize - Offset));
		File->Seek(Offset);
		File->Serialize(Header, HeaderBytes);
		if (File->IsError())
		{
			return EPlayCheckMp4Contents::Unreadable;
		}
		const uint32 Type = static_cast<uint32>(ReadBigEndian(Header + 4, 4));
		uint64 Size = ReadBigEndian(Header, 4);
		uint64 HeaderSize = 8;
		if (Size == 1)
		{
			if (HeaderBytes < 16)
			{
				break;
			}
			Size = ReadBigEndian(Header + 8, 8);
			HeaderSize = 16;
		}
		else if (Size == 0)
		{
			Size = static_cast<uint64>(FileSize - Offset);
		}
		const bool bTopLevelData = Type == FourCC("mdat") && !bAfterFragmentHeader;
		if (Size < HeaderSize || Size > static_cast<uint64>(FileSize - Offset))
		{
			bData |= bTopLevelData && FileSize - Offset > static_cast<int64>(HeaderSize);
			break;
		}
		if (Type == FourCC("mdat"))
		{
			WholeFragments += bAfterFragmentHeader;
			bData |= bTopLevelData && Size > HeaderSize;
		}
		bIndex |= Type == FourCC("moov");
		bAfterFragmentHeader = Type == FourCC("moof");
		bFragmentHeader |= bAfterFragmentHeader;
		bLastBoxIsFragmentIndex = Type == FourCC("mfra");
		Offset += static_cast<int64>(Size);
	}
	if (bFragmentHeader)
	{
		return WholeFragments > 0 && bLastBoxIsFragmentIndex && Offset == FileSize ? EPlayCheckMp4Contents::Complete : EPlayCheckMp4Contents::Fragments;
	}
	if (!bData)
	{
		return EPlayCheckMp4Contents::NoFrame;
	}
	return bIndex ? EPlayCheckMp4Contents::Complete : EPlayCheckMp4Contents::Unindexed;
}

const TCHAR* DescribePlayCheckMp4Contents(const EPlayCheckMp4Contents Contents)
{
	switch (Contents)
	{
	case EPlayCheckMp4Contents::Complete:
		return TEXT("a finished container, which plays whole");
	case EPlayCheckMp4Contents::Fragments:
		return TEXT("unfinished, and plays up to about where it was cut short");
	case EPlayCheckMp4Contents::NoFrame:
		return TEXT("holds no frame, so it plays nothing");
	case EPlayCheckMp4Contents::Unindexed:
		return TEXT("holds frames but no index, so players may not open it");
	case EPlayCheckMp4Contents::Unreadable:
	default:
		return TEXT("could not be read (it may still be open for writing)");
	}
}

bool IsPlayCheckPartialMp4Filename(const FString& Filename, const FString& Tag)
{
	const FString Prefix = Tag + TEXT(".partial");
	if (Tag.IsEmpty() || !Filename.StartsWith(Prefix) || !Filename.EndsWith(TEXT(".mp4")))
	{
		return false;
	}
	// ".mp4", or ".<YYYYMMDD-HHMMSS>[-n].mp4" as ClaimPlayCheckPartialPath names them.
	const FString Rest = Filename.Mid(Prefix.Len(), Filename.Len() - Prefix.Len() - 4);
	if (Rest.IsEmpty())
	{
		return true;
	}
	if (Rest.Len() < 16 || Rest[0] != TEXT('.') || Rest[9] != TEXT('-') || (Rest.Len() > 16 && (Rest.Len() < 18 || Rest[16] != TEXT('-'))))
	{
		return false;
	}
	for (int32 Index = 1; Index < Rest.Len(); ++Index)
	{
		if (Index != 9 && Index != 16 && !FChar::IsDigit(Rest[Index]))
		{
			return false;
		}
	}
	return true;
}

FString ClaimPlayCheckPartialPath(const FString& AbsoluteMp4Path, const TCHAR* const OwnerName, FString& OutNote)
{
	OutNote.Reset();
	IFileManager& FileManager = IFileManager::Get();
	const FString Stem = FPaths::GetPath(AbsoluteMp4Path) / FPaths::GetBaseFilename(AbsoluteMp4Path) + TEXT(".partial");
	const FString PartialPath = Stem + TEXT(".mp4");
	if (!FileManager.FileExists(*PartialPath))
	{
		return PartialPath;
	}
	// Local time, as the run folders are named.
	const auto FreePathAt = [&FileManager, &Stem](const FDateTime When)
	{
		const FString TimedStem = Stem + TEXT(".") + When.ToString(TEXT("%Y%m%d-%H%M%S"));
		FString Path = TimedStem + TEXT(".mp4");
		for (int32 Suffix = 2; FileManager.FileExists(*Path); ++Suffix)
		{
			Path = FString::Printf(TEXT("%s-%d.mp4"), *TimedStem, Suffix);
		}
		return Path;
	};

	const EPlayCheckMp4Contents Contents = ReadPlayCheckMp4Contents(PartialPath);
	const TCHAR* LeftBecause = TEXT("it could not be read: another recording or encode may still be writing it");
	if (Contents == EPlayCheckMp4Contents::NoFrame)
	{
		const int64 StaleBytes = FileManager.FileSize(*PartialPath);
		if (FileManager.Delete(*PartialPath, false, true, true))
		{
			UE_LOGF(LogPlayCheck, Log, "%ls: deleted %ls, left by an earlier run, which holds no frame (%lld bytes)", OwnerName, *PartialPath, StaleBytes);
			return PartialPath;
		}
		LeftBecause = TEXT("it holds no frame but could not be deleted");
	}
	else if (Contents != EPlayCheckMp4Contents::Unreadable)
	{
		// GetTimeStamp is UTC.
		const FString AsidePath = FreePathAt(FileManager.GetTimeStamp(*PartialPath) + (FDateTime::Now() - FDateTime::UtcNow()));
		// No retry: a player holding the file would block the caller for the whole retry window.
		if (FileManager.Move(*AsidePath, *PartialPath, false, true, false, true))
		{
			OutNote = FString::Printf(TEXT("an earlier run left %s, which is %s; it was moved aside to %s"),
				*FPaths::GetCleanFilename(PartialPath), DescribePlayCheckMp4Contents(Contents), *FPaths::GetCleanFilename(AsidePath));
			UE_LOGF(LogPlayCheck, Warning, "%ls: %ls", OwnerName, *OutNote);
			return PartialPath;
		}
		LeftBecause = TEXT("it holds footage but could not be moved aside (it may be open in a player)");
	}
	const FString FreePath = FreePathAt(FDateTime::Now());
	OutNote = FString::Printf(TEXT("an earlier run's %s was left as it was, because %s; this one was written as %s"),
		*FPaths::GetCleanFilename(PartialPath), LeftBecause, *FPaths::GetCleanFilename(FreePath));
	UE_LOGF(LogPlayCheck, Warning, "%ls: %ls", OwnerName, *OutNote);
	return FreePath;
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

bool IsPlayCheckMediaFoundationAvailable()
{
	static const bool bAvailable = []()
	{
		// System32 only, never the working or application directory; the delay-load stubs then bind to these.
		for (const TCHAR* const DllName : { TEXT("mfplat.dll"), TEXT("mfreadwrite.dll"), TEXT("mf.dll") })
		{
			if (::LoadLibraryExW(DllName, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) == nullptr)
			{
				UE_LOGF(LogPlayCheck, Warning,
					"PlayCheck: %ls did not load from the system directory (error %u), so Media Foundation is not installed and no mp4 can be written (Windows N needs the Media Feature Pack; Windows Server the Media Foundation feature). PNG frames, sheets and manifests still work.",
					DllName, static_cast<uint32>(::GetLastError()));
				return false;
			}
		}
		return true;
	}();
	return bAvailable;
}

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
	TRefCountPtr<IMFByteStream> ByteStream;
	TRefCountPtr<IMFMediaSink> Sink;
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
		LastError = TEXT("Media Foundation is not installed on this machine (mfplat.dll, mfreadwrite.dll or mf.dll did not load)");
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
	// never costs the mp4 already there.
	const FString NewPartialPath = ClaimPlayCheckPartialPath(OutputPath, TEXT("FPlayCheckMp4Encoder"), PartialNote);
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(OutputPath), true);

	Impl = MakeUnique<FImpl>();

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

	// FAIL_IF_EXIST: only a file this encoder created is its to delete.
	MP4_ENC_CHECK_HR(MFCreateFile(MF_ACCESSMODE_WRITE, MF_OPENMODE_FAIL_IF_EXIST, MF_FILEFLAGS_NONE, *NewPartialPath,
		Impl->ByteStream.GetInitReference()));
	PartialPath = NewPartialPath;
	MP4_ENC_CHECK_HR(MFCreateFMPEG4MediaSink(Impl->ByteStream, OutputType, nullptr, Impl->Sink.GetInitReference()));
	// One GOP per fragment; only the sink's own attributes are read for this.
	TRefCountPtr<IMFAttributes> SinkAttributes;
	MP4_ENC_CHECK_HR(Impl->Sink->QueryInterface(IID_PPV_ARGS(SinkAttributes.GetInitReference())));
	MP4_ENC_CHECK_HR(SinkAttributes->SetUINT32(MF_MPEG4SINK_MAX_CODED_SEQUENCES_PER_FRAGMENT, 1));

	TRefCountPtr<IMFAttributes> WriterAttributes;
	MP4_ENC_CHECK_HR(MFCreateAttributes(WriterAttributes.GetInitReference(), 2));
	MP4_ENC_CHECK_HR(WriterAttributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE));
	MP4_ENC_CHECK_HR(WriterAttributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, FALSE));
	MP4_ENC_CHECK_HR(MFCreateSinkWriterFromMediaSink(Impl->Sink, WriterAttributes, Impl->Writer.GetInitReference()));
	// The sink's only stream.
	StreamIndex = 0;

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
		"FPlayCheckMp4Encoder: writing %ls (published as %ls when finalized) -- source %dx%d, encoded %dx%d @ %d fps, %lld bps, rate control %ls, GOP %d (a fragment each), thread %u",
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
	// Empty unless this encoder created the partial file. A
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
		// The writer does not shut down a sink it was handed; the file stays open until the byte stream closes.
		if (Impl->Sink.IsValid())
		{
			Impl->Sink->Shutdown();
			Impl->Sink.SafeRelease();
		}
		if (Impl->ByteStream.IsValid())
		{
			Impl->ByteStream->Close();
			Impl->ByteStream.SafeRelease();
		}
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

bool IsPlayCheckMediaFoundationAvailable()
{
	return false;
}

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

		Outcome.Note = Encoder.GetPartialNote();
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
