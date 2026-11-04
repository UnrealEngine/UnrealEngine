// Copyright Epic Games, Inc. All Rights Reserved.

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

struct FPlayCheckMp4Muxer::FImpl
{
	TRefCountPtr<IMFSinkWriter> Writer;
};

FPlayCheckMp4Muxer::FPlayCheckMp4Muxer() = default;

FPlayCheckMp4Muxer::~FPlayCheckMp4Muxer()
{
	ReleaseAll();
	// A container that never finalized has no index and does not play, so it is not left behind. One
	// that finalized but could not be moved into place is the only copy of the footage, and stays.
	if (!bContainerComplete && !PartialPath.IsEmpty() && IFileManager::Get().FileExists(*PartialPath))
	{
		const bool bDeleted = IFileManager::Get().Delete(*PartialPath, false, true, true);
		UE_LOGF(LogPlayCheck, Log, "FPlayCheckMp4Muxer: %ls the unfinished %ls",
			bDeleted ? TEXT("deleted") : TEXT("could NOT delete"), *PartialPath);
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
	PartialPath = FPaths::GetPath(AbsoluteMp4Path) / FPaths::GetBaseFilename(AbsoluteMp4Path) + TEXT(".partial.mp4");

	// Throttling off: with it on, WriteSample can block until the sink catches up, and the realtime
	// recorder writes from the game thread while it films.
	TRefCountPtr<IMFAttributes> WriterAttributes;
	MP4_MUX_CHECK_HR(MFCreateAttributes(WriterAttributes.GetInitReference(), 1));
	MP4_MUX_CHECK_HR(WriterAttributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE));
	MP4_MUX_CHECK_HR(MFCreateSinkWriterFromURL(*PartialPath, nullptr, WriterAttributes, Impl->Writer.GetInitReference()));

	// The output media type IS the input media type -- no transcode. MF parses the in-band
	// SPS/PPS from the first IDR sample (the recorder forces a keyframe on frame 0).
	TRefCountPtr<IMFMediaType> MediaType;
	MP4_MUX_CHECK_HR(MFCreateMediaType(MediaType.GetInitReference()));
	MP4_MUX_CHECK_HR(MediaType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
	MP4_MUX_CHECK_HR(MediaType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264));
	MP4_MUX_CHECK_HR(MediaType->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(BitrateBitsPerSecond)));
	MP4_MUX_CHECK_HR(MFSetAttributeRatio(MediaType, MF_MT_FRAME_RATE, static_cast<UINT32>(Fps), 1));
	MP4_MUX_CHECK_HR(MFSetAttributeSize(MediaType, MF_MT_FRAME_SIZE, static_cast<UINT32>(Width), static_cast<UINT32>(Height)));
	MP4_MUX_CHECK_HR(MFSetAttributeRatio(MediaType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
	MP4_MUX_CHECK_HR(MediaType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));

	DWORD AssignedStreamIndex = 0;
	MP4_MUX_CHECK_HR(Impl->Writer->AddStream(MediaType, &AssignedStreamIndex));
	MP4_MUX_CHECK_HR(Impl->Writer->SetInputMediaType(AssignedStreamIndex, MediaType, nullptr));
	StreamIndex = AssignedStreamIndex;

	MP4_MUX_CHECK_HR(Impl->Writer->BeginWriting());

	bInitialized = true;
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckMp4Muxer: initialized %ls (%dx%d @ %d fps, %d bps, stream=%u)",
		*AbsoluteMp4Path, Width, Height, Fps, BitrateBitsPerSecond, StreamIndex);
	return true;
}

bool FPlayCheckMp4Muxer::WriteFrame(const uint8* Data, int32 NumBytes, int64 TimestampHns, int64 DurationHns, bool bIsKeyframe)
{
	check(bInitialized);
	check(Data != nullptr && NumBytes > 0);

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
	MP4_MUX_CHECK_HR(Sample->SetSampleTime(static_cast<LONGLONG>(TimestampHns)));
	MP4_MUX_CHECK_HR(Sample->SetSampleDuration(static_cast<LONGLONG>(DurationHns)));
	if (bIsKeyframe)
	{
		MP4_MUX_CHECK_HR(Sample->SetUINT32(MFSampleExtension_CleanPoint, 1));
	}

	MP4_MUX_CHECK_HR(Impl->Writer->WriteSample(StreamIndex, Sample));
	return true;
}

bool FPlayCheckMp4Muxer::Finalize()
{
	if (!bInitialized || bFinalized)
	{
		return false;
	}
	bFinalized = true;

	const HRESULT Res = Impl->Writer->Finalize();
	if (FAILED(Res))
	{
		UE_LOGF(LogPlayCheck, Error, "FPlayCheckMp4Muxer: Finalize failed: 0x%08X - %ls",
			static_cast<uint32>(Res), *Mp4ComError(Res));
		ReleaseAll();
		return false;
	}

	ReleaseAll();
	bContainerComplete = true;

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
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckMp4Muxer: finalized %ls (%lld bytes)", *FinalPath, FileManager.FileSize(*FinalPath));
	return true;
}

void FPlayCheckMp4Muxer::ReleaseAll()
{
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
	bInitialized = false;
}

#undef MP4_MUX_CHECK_HR

#include "Windows/HideWindowsPlatformTypes.h"

#else // !PLATFORM_WINDOWS

struct FPlayCheckMp4Muxer::FImpl {};

FPlayCheckMp4Muxer::FPlayCheckMp4Muxer() = default;
FPlayCheckMp4Muxer::~FPlayCheckMp4Muxer() = default;

bool FPlayCheckMp4Muxer::Initialize(const FString&, int32, int32, int32, int32) { return false; }
bool FPlayCheckMp4Muxer::WriteFrame(const uint8*, int32, int64, int64, bool) { return false; }
bool FPlayCheckMp4Muxer::Finalize() { return false; }
void FPlayCheckMp4Muxer::ReleaseAll() {}

#endif // PLATFORM_WINDOWS
