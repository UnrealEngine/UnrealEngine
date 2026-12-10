// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckMp4Muxer.h"
#include "PlayCheckModule.h"
#include "PlayCheckMp4Encoder.h"

#if PLATFORM_WINDOWS

#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Templates/RefCounting.h"

#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
THIRD_PARTY_INCLUDES_END

namespace
{
	FString Mp4ComError(HRESULT Res)
	{
		WIDECHAR Buffer[1024];
		if (::FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, Res,
				MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL), Buffer, UE_ARRAY_COUNT(Buffer), nullptr))
		{
			return FString(Buffer).TrimStartAndEnd();
		}
		return TEXT("<no description>");
	}

	// Index just past the next 00 00 01 start code at or after From; NumBytes if none.
	int32 NextNalUnitStart(const uint8* const Data, const int32 NumBytes, const int32 From)
	{
		for (int32 Index = From; Index + 2 < NumBytes; ++Index)
		{
			if (Data[Index] == 0 && Data[Index + 1] == 0 && Data[Index + 2] == 1)
			{
				return Index + 3;
			}
		}
		return NumBytes;
	}

	// Appends each SPS and PPS behind a 4-byte start code, as MF_MT_MPEG_SEQUENCE_HEADER takes them; true if both were found.
	bool AppendH264ParameterSets(const uint8* const Data, const int32 NumBytes, TArray<uint8>& OutSequenceHeader)
	{
		constexpr uint8 SpsType = 7;
		constexpr uint8 PpsType = 8;
		bool bFoundSps = false;
		bool bFoundPps = false;
		int32 NalStart = NextNalUnitStart(Data, NumBytes, 0);
		while (NalStart < NumBytes)
		{
			const int32 NextStart = NextNalUnitStart(Data, NumBytes, NalStart);
			int32 NalEnd = NextStart < NumBytes ? NextStart - 3 : NumBytes;
			// Trailing zeros belong to the next start code or to padding, not to the NAL unit.
			while (NalEnd > NalStart && Data[NalEnd - 1] == 0)
			{
				--NalEnd;
			}
			const uint8 NalType = Data[NalStart] & 0x1f;
			if ((NalType == SpsType || NalType == PpsType) && NalEnd > NalStart)
			{
				OutSequenceHeader.Append({ 0x00, 0x00, 0x00, 0x01 });
				OutSequenceHeader.Append(Data + NalStart, NalEnd - NalStart);
				bFoundSps |= NalType == SpsType;
				bFoundPps |= NalType == PpsType;
			}
			NalStart = NextStart;
		}
		return bFoundSps && bFoundPps;
	}
}

// Logs and returns false on failure.
#define MP4_MUX_CHECK_HR(COM_call) \
	{ \
		const HRESULT Res_ = (COM_call); \
		if (FAILED(Res_)) \
		{ \
			UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Muxer: `" #COM_call "` failed: 0x%08X - %ls", \
				static_cast<uint32>(Res_), *Mp4ComError(Res_)); \
			return false; \
		} \
	}

namespace
{
	constexpr int64 MinFrameStepHns = 10000;
}

struct FPlayCheckMp4Muxer::FImpl
{
	// Opened by Initialize, so an unwritable path fails there.
	TRefCountPtr<IMFByteStream> ByteStream;
	// Created by the first keyframe, whose SPS and PPS the sink needs.
	TRefCountPtr<IMFMediaSink> Sink;
	TRefCountPtr<IMFSinkWriter> Writer;
	TRefCountPtr<IMFSample> HeldSample;
	int64 HeldTimestampHns = 0;
	int64 HeldDurationHns = 0;
	// Rebases sample times to 0, so a finalized file (mfra times) and a cut one (durations) agree; -1 until a frame is held.
	int64 FirstTimestampHns = -1;
};

FPlayCheckMp4Muxer::FPlayCheckMp4Muxer() = default;

FPlayCheckMp4Muxer::~FPlayCheckMp4Muxer()
{
	// Shutting the sink down drops its queued writes, so complete the container first; it stays unpublished.
	const bool bDestroyedWhileWriting = bInitialized && !bFinalized && Impl.IsValid() && Impl->Writer.IsValid();
	if (bDestroyedWhileWriting)
	{
		CompleteContainer();
	}
	ReleaseAll();
	if (PartialPath.IsEmpty() || !IFileManager::Get().FileExists(*PartialPath))
	{
		return;
	}
	if (FramesWritten == 0)
	{
		const bool bDeleted = IFileManager::Get().Delete(*PartialPath, false, true, true);
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckMp4Muxer: %ls %ls, which no frame reached",
			bDeleted ? TEXT("deleted") : TEXT("could NOT delete"), *PartialPath);
	}
	else if (bDestroyedWhileWriting)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"FPlayCheckMp4Muxer: destroyed without Finalize -- %ls (%d frames), which is %ls, is left there rather than published over %ls",
			*PartialPath, FramesWritten, DescribePlayCheckMp4Contents(ReadPlayCheckMp4Contents(PartialPath)), *FinalPath);
	}
}

bool FPlayCheckMp4Muxer::Initialize(const FString& AbsoluteMp4Path, int32 Width, int32 Height, int32 Fps, int32 BitrateBitsPerSecond)
{
	// Once per muxer, failed or not: a failed Initialize leaves its Media Foundation startup to the
	// destructor, and a retry on the same instance would start it a second time.
	check(!bInitialized && !Impl.IsValid() && !bMediaFoundationStarted && PartialPath.IsEmpty());
	bFinalized = false;
	check(Width > 0 && Height > 0 && Fps > 0);

	if (!IsPlayCheckMediaFoundationAvailable())
	{
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Muxer: Media Foundation is not installed on this machine -- the realtime mp4 is skipped, its PNG frames are not");
		return false;
	}

	Impl = MakeUnique<FImpl>();

	// MFStartup is reference counted; pair with MFShutdown in ReleaseAll.
	const HRESULT StartupRes = MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET);
	if (FAILED(StartupRes))
	{
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Muxer: MFStartup failed: 0x%08X - %ls",
			static_cast<uint32>(StartupRes), *Mp4ComError(StartupRes));
		Impl.Reset();
		return false;
	}
	bMediaFoundationStarted = true;

	// Written beside the final path and moved over it by Finalize, as FPlayCheckMp4Encoder does, so a
	// failed run never leaves an unplayable mp4 under the name a finished one is published at.
	FinalPath = AbsoluteMp4Path;
	StreamWidth = Width;
	StreamHeight = Height;
	StreamFps = Fps;
	StreamBitrateBitsPerSecond = BitrateBitsPerSecond;
	const FString NewPartialPath = ClaimPlayCheckPartialPath(AbsoluteMp4Path, TEXT("FPlayCheckMp4Muxer"), PartialNote);
	// FAIL_IF_EXIST: only a file this muxer created is its to delete.
	MP4_MUX_CHECK_HR(MFCreateFile(MF_ACCESSMODE_WRITE, MF_OPENMODE_FAIL_IF_EXIST, MF_FILEFLAGS_NONE, *NewPartialPath,
		Impl->ByteStream.GetInitReference()));
	PartialPath = NewPartialPath;

	bInitialized = true;
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckMp4Muxer: initialized %ls (%dx%d @ %d fps, %d bps, a fragment per keyframe interval)",
		*PartialPath, Width, Height, Fps, BitrateBitsPerSecond);
	return true;
}

bool FPlayCheckMp4Muxer::CreateWriter(const uint8* const KeyframeData, const int32 NumBytes)
{
	// The sink writes the header before any fragment, so it takes the SPS and PPS from the first keyframe up front.
	TArray<uint8> SequenceHeader;
	if (!AppendH264ParameterSets(KeyframeData, NumBytes, SequenceHeader))
	{
		// Logged once; every keyframe without them is left out, like the frames before the first keyframe.
		if (KeyframesWithoutParameterSets++ == 0)
		{
			UE_LOGF(LogPlayCheck, Warning,
				"FPlayCheckMp4Muxer: the first keyframe for %ls carries no SPS and PPS, so it is left out, as is every frame until a keyframe carries them (not logged again)",
				*PartialPath);
		}
		return false;
	}
	// A failure from here may have written to the partial file, so no later keyframe retries.
	bWriterFailed = true;

	// The output media type IS the input media type -- no transcode.
	TRefCountPtr<IMFMediaType> MediaType;
	MP4_MUX_CHECK_HR(MFCreateMediaType(MediaType.GetInitReference()));
	MP4_MUX_CHECK_HR(MediaType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
	MP4_MUX_CHECK_HR(MediaType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264));
	MP4_MUX_CHECK_HR(MediaType->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(StreamBitrateBitsPerSecond)));
	MP4_MUX_CHECK_HR(MFSetAttributeRatio(MediaType, MF_MT_FRAME_RATE, static_cast<UINT32>(StreamFps), 1));
	MP4_MUX_CHECK_HR(MFSetAttributeSize(MediaType, MF_MT_FRAME_SIZE, static_cast<UINT32>(StreamWidth), static_cast<UINT32>(StreamHeight)));
	MP4_MUX_CHECK_HR(MFSetAttributeRatio(MediaType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
	MP4_MUX_CHECK_HR(MediaType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
	// The container's colour box says what NVENC converted with, which its stream does not: BT.601 within 768x576, BT.709 above.
	// BT.601 goes with SMPTE 170M primaries, since Media Foundation's decoder takes the matrix from the primaries.
	const bool bBt601 = StreamWidth <= 768 && StreamHeight <= 576;
	MP4_MUX_CHECK_HR(MediaType->SetUINT32(MF_MT_VIDEO_PRIMARIES, bBt601 ? MFVideoPrimaries_SMPTE170M : MFVideoPrimaries_BT709));
	MP4_MUX_CHECK_HR(MediaType->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_sRGB));
	MP4_MUX_CHECK_HR(MediaType->SetUINT32(MF_MT_YUV_MATRIX, bBt601 ? MFVideoTransferMatrix_BT601 : MFVideoTransferMatrix_BT709));
	MP4_MUX_CHECK_HR(MediaType->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235));
	MP4_MUX_CHECK_HR(MediaType->SetBlob(MF_MT_MPEG_SEQUENCE_HEADER, SequenceHeader.GetData(), static_cast<UINT32>(SequenceHeader.Num())));

	MP4_MUX_CHECK_HR(MFCreateFMPEG4MediaSink(Impl->ByteStream, MediaType, nullptr, Impl->Sink.GetInitReference()));
	// One GOP per fragment: with the default ~0.3 s fragments the MPEG-4 source misplaces frames in a process manifested
	// for Windows 10, as the editor is. Only the sink's own attributes are read for this.
	TRefCountPtr<IMFAttributes> SinkAttributes;
	MP4_MUX_CHECK_HR(Impl->Sink->QueryInterface(IID_PPV_ARGS(SinkAttributes.GetInitReference())));
	MP4_MUX_CHECK_HR(SinkAttributes->SetUINT32(MF_MPEG4SINK_MAX_CODED_SEQUENCES_PER_FRAGMENT, 1));

	// Throttling off: with it on, WriteSample can block until the sink catches up, and the realtime
	// recorder writes from the game thread while it films.
	TRefCountPtr<IMFAttributes> WriterAttributes;
	MP4_MUX_CHECK_HR(MFCreateAttributes(WriterAttributes.GetInitReference(), 1));
	MP4_MUX_CHECK_HR(WriterAttributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE));
	MP4_MUX_CHECK_HR(MFCreateSinkWriterFromMediaSink(Impl->Sink, WriterAttributes, Impl->Writer.GetInitReference()));
	// The sink's only stream.
	MP4_MUX_CHECK_HR(Impl->Writer->SetInputMediaType(0, MediaType, nullptr));
	MP4_MUX_CHECK_HR(Impl->Writer->BeginWriting());

	bWriterFailed = false;
	return true;
}

EPlayCheckMp4MuxWrite FPlayCheckMp4Muxer::WriteFrame(const uint8* Data, int32 NumBytes, int64 TimestampHns, int64 DurationHns, bool bIsKeyframe,
	int64* const OutWrittenTimestampHns)
{
	check(bInitialized);
	check(Data != nullptr && NumBytes > 0);

	if (bWriterFailed)
	{
		return EPlayCheckMp4MuxWrite::Failed;
	}
	if (!Impl->Writer.IsValid())
	{
		if (!bIsKeyframe)
		{
			// Normal when the encoder dropped the keyframe it started on: the next forced one starts the stream.
			if (FramesSkippedBeforeKeyframe++ == 0)
			{
				UE_LOGF(LogPlayCheck, Log,
					"FPlayCheckMp4Muxer: left the frame at %.3f s out of %ls, and will leave out any other before the first keyframe -- until a keyframe starts the stream, they cannot be decoded",
					TimestampHns / 1.0e7, *PartialPath);
			}
			return EPlayCheckMp4MuxWrite::SkippedBeforeKeyframe;
		}
		if (!CreateWriter(Data, NumBytes))
		{
			Impl->Writer.SafeRelease();
			if (bWriterFailed)
			{
				return EPlayCheckMp4MuxWrite::Failed;
			}
			++FramesSkippedBeforeKeyframe;
			return EPlayCheckMp4MuxWrite::SkippedBeforeKeyframe;
		}
	}

	if (Impl->HeldSample.IsValid())
	{
		const int64 EarliestTimestampHns = Impl->HeldTimestampHns + MinFrameStepHns;
		if (TimestampHns < EarliestTimestampHns)
		{
			if (FramesRetimed++ == 0)
			{
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckMp4Muxer: the frame at %.4f s does not come after the one at %.4f s before it in %ls -- it is moved to %.4f s, as is any other that does not (Finalize counts them)",
					TimestampHns / 1.0e7, Impl->HeldTimestampHns / 1.0e7, *PartialPath, EarliestTimestampHns / 1.0e7);
			}
			TimestampHns = EarliestTimestampHns;
		}
		if (!WriteHeldSample(TimestampHns - Impl->HeldTimestampHns))
		{
			return EPlayCheckMp4MuxWrite::Failed;
		}
	}
	if (!HoldFrame(Data, NumBytes, TimestampHns, DurationHns, bIsKeyframe))
	{
		bWriterFailed = true;
		return EPlayCheckMp4MuxWrite::Failed;
	}
	if (OutWrittenTimestampHns != nullptr)
	{
		*OutWrittenTimestampHns = TimestampHns;
	}
	return EPlayCheckMp4MuxWrite::Written;
}

bool FPlayCheckMp4Muxer::HoldFrame(const uint8* const Data, const int32 NumBytes, const int64 TimestampHns, const int64 DurationHns, const bool bIsKeyframe)
{
	check(!Impl->HeldSample.IsValid());
	if (Impl->FirstTimestampHns < 0)
	{
		Impl->FirstTimestampHns = TimestampHns;
	}
	TRefCountPtr<IMFMediaBuffer> Buffer;
	MP4_MUX_CHECK_HR(MFCreateMemoryBuffer(static_cast<DWORD>(NumBytes), Buffer.GetInitReference()));

	BYTE* Dst = nullptr;
	MP4_MUX_CHECK_HR(Buffer->Lock(&Dst, nullptr, nullptr));
	FMemory::Memcpy(Dst, Data, NumBytes);
	MP4_MUX_CHECK_HR(Buffer->Unlock());
	MP4_MUX_CHECK_HR(Buffer->SetCurrentLength(static_cast<DWORD>(NumBytes)));

	TRefCountPtr<IMFSample> Sample;
	MP4_MUX_CHECK_HR(MFCreateSample(Sample.GetInitReference()));
	MP4_MUX_CHECK_HR(Sample->AddBuffer(Buffer));
	MP4_MUX_CHECK_HR(Sample->SetSampleTime(static_cast<LONGLONG>(TimestampHns - Impl->FirstTimestampHns)));
	if (bIsKeyframe)
	{
		MP4_MUX_CHECK_HR(Sample->SetUINT32(MFSampleExtension_CleanPoint, 1));
	}
	Impl->HeldSample = MoveTemp(Sample);
	Impl->HeldTimestampHns = TimestampHns;
	Impl->HeldDurationHns = DurationHns;
	return true;
}

bool FPlayCheckMp4Muxer::WriteHeldSample(const int64 DurationHns)
{
	check(Impl->HeldSample.IsValid() && DurationHns > 0);
	const TRefCountPtr<IMFSample> Sample = MoveTemp(Impl->HeldSample);
	// A frame the writer refused leaves a gap no later frame can close, so none is written after it.
	bWriterFailed = true;
	MP4_MUX_CHECK_HR(Sample->SetSampleDuration(static_cast<LONGLONG>(DurationHns)));
	MP4_MUX_CHECK_HR(Impl->Writer->WriteSample(0, Sample));
	bWriterFailed = false;
	++FramesWritten;
	return true;
}

bool FPlayCheckMp4Muxer::CompleteContainer()
{
	check(Impl.IsValid() && Impl->Writer.IsValid());
	if (Impl->HeldSample.IsValid())
	{
		const int64 LastDurationHns = Impl->HeldDurationHns > 0 ? Impl->HeldDurationHns : static_cast<int64>(1.0e7 / StreamFps);
		WriteHeldSample(LastDurationHns);
	}
	// Flushed even after a failed write, so the frames before it play; a file missing frames is never complete.
	const HRESULT Res = Impl->Writer->Finalize();
	if (FAILED(Res))
	{
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Muxer: Finalize failed: 0x%08X - %ls -- %ls is kept",
			static_cast<uint32>(Res), *Mp4ComError(Res), *PartialPath);
		return false;
	}
	if (bWriterFailed)
	{
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Muxer: a frame failed to write -- %ls, holding the %d frames before it, is kept",
			*PartialPath, FramesWritten);
		return false;
	}
	bContainerComplete = true;
	return true;
}

bool FPlayCheckMp4Muxer::Finalize()
{
	if (!bInitialized || bFinalized)
	{
		return false;
	}
	bFinalized = true;

	if (!Impl->Writer.IsValid())
	{
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Muxer: no frame was written to %ls, so there is no container to finalize", *PartialPath);
		ReleaseAll();
		return false;
	}
	const bool bCompleted = CompleteContainer();
	ReleaseAll();
	if (!bCompleted)
	{
		return false;
	}

	// Deleted first rather than left to Move's replace flag, as FPlayCheckMp4Encoder does: the generic
	// file manager's Move does not honour bEvenIfReadOnly.
	IFileManager& FileManager = IFileManager::Get();
	if ((FileManager.FileExists(*FinalPath) && !FileManager.Delete(*FinalPath, false, true, true))
		|| !FileManager.Move(*FinalPath, *PartialPath, true, true))
	{
		UE_LOGF(LogPlayCheck, Error,
			"FPlayCheckMp4Muxer: could not move the finished container over %ls -- the playable mp4 is kept at %ls",
			*FinalPath, *PartialPath);
		return false;
	}
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckMp4Muxer: finalized %ls (%d frames, %lld bytes; %d left out before the first keyframe, %d moved after the frame before them)",
		*FinalPath, FramesWritten, FileManager.FileSize(*FinalPath), FramesSkippedBeforeKeyframe, FramesRetimed);
	// Published: a file at the partial path from here on is another recording's.
	PartialPath.Reset();
	return true;
}

void FPlayCheckMp4Muxer::ReleaseAll()
{
	if (Impl.IsValid())
	{
		Impl->HeldSample.SafeRelease();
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
	bInitialized = false;
}

#undef MP4_MUX_CHECK_HR

#include "Windows/HideWindowsPlatformTypes.h"

#else // !PLATFORM_WINDOWS

struct FPlayCheckMp4Muxer::FImpl {};

FPlayCheckMp4Muxer::FPlayCheckMp4Muxer() = default;
FPlayCheckMp4Muxer::~FPlayCheckMp4Muxer() = default;

bool FPlayCheckMp4Muxer::Initialize(const FString&, int32, int32, int32, int32) { return false; }
bool FPlayCheckMp4Muxer::CreateWriter(const uint8*, int32) { return false; }
EPlayCheckMp4MuxWrite FPlayCheckMp4Muxer::WriteFrame(const uint8*, int32, int64, int64, bool, int64*) { return EPlayCheckMp4MuxWrite::Failed; }
bool FPlayCheckMp4Muxer::HoldFrame(const uint8*, int32, int64, int64, bool) { return false; }
bool FPlayCheckMp4Muxer::WriteHeldSample(int64) { return false; }
bool FPlayCheckMp4Muxer::CompleteContainer() { return false; }
bool FPlayCheckMp4Muxer::Finalize() { return false; }
void FPlayCheckMp4Muxer::ReleaseAll() {}

#endif // PLATFORM_WINDOWS
