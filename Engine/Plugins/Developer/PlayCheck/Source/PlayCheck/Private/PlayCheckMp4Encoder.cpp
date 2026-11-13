// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckMp4Encoder.h"
#include "PlayCheckModule.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformTLS.h"
#include "HAL/Event.h"
#include "Async/ParallelFor.h"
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

void UE::PlayCheck::ConvertBgraToI420(const FColor* const Source, const int32 SourcePitch, const int32 ContentWidth, const int32 ContentHeight,
	const int32 EncodedWidth, const int32 EncodedHeight, uint8* const OutI420)
{
	ConvertBgraRowsToI420([Source, SourcePitch](const int32 Row, FColor*) { return Source + static_cast<int64>(Row) * SourcePitch; },
		ContentWidth, ContentHeight, EncodedWidth, EncodedHeight, OutI420);
}

void UE::PlayCheck::ConvertBgraRowsToI420(TFunctionRef<const FColor*(int32 Row, FColor* Scratch)> GetRow, const int32 ContentWidth,
	const int32 ContentHeight, const int32 EncodedWidth, const int32 EncodedHeight, uint8* const OutI420)
{
	check(ContentWidth > 0 && ContentHeight > 0 && EncodedWidth >= ContentWidth && EncodedHeight >= ContentHeight);
	check(EncodedWidth % 2 == 0 && EncodedHeight % 2 == 0);
	// BT.709 limited range, 10 fractional bits: luma 16-235, chroma 16-240 about 128; each chroma row sums to 0, so a grey
	// carries none.
	constexpr int32 YR = 187, YG = 629, YB = 63;
	constexpr int32 UR = -103, UG = -347, UB = 450;
	constexpr int32 VR = 450, VG = -409, VB = -41;
	// Whole 2x2 blocks inside the content; the encoded padding past them repeats the content's last column and row.
	const int32 InnerBlocks = ContentWidth / 2;
	uint8* const OutLuma = OutI420;
	uint8* const OutCb = OutI420 + static_cast<int64>(EncodedWidth) * EncodedHeight;
	uint8* const OutCr = OutCb + static_cast<int64>(EncodedWidth / 2) * (EncodedHeight / 2);
	// Each task's two rows of scratch, for a GetRow that assembles its rows.
	TArray<TArray<FColor>> Scratches;
	ParallelForWithTaskContext(TEXT("PlayCheckConvertBgraToI420"), Scratches, EncodedHeight / 2, 16, [=](TArray<FColor>& Scratch, const int32 BlockRow)
		{
			Scratch.SetNumUninitialized(ContentWidth * 2, EAllowShrinking::No);
			const FColor* const Rows[2] = {
				GetRow(FMath::Min(BlockRow * 2, ContentHeight - 1), Scratch.GetData()),
				GetRow(FMath::Min(BlockRow * 2 + 1, ContentHeight - 1), Scratch.GetData() + ContentWidth) };
			for (int32 Half = 0; Half < 2; ++Half)
			{
				const FColor* const Row = Rows[Half];
				uint8* const Luma = OutLuma + (static_cast<int64>(BlockRow) * 2 + Half) * EncodedWidth;
				for (int32 Column = 0; Column < ContentWidth; ++Column)
				{
					Luma[Column] = static_cast<uint8>(16 + ((YR * Row[Column].R + YG * Row[Column].G + YB * Row[Column].B + 512) >> 10));
				}
				FMemory::Memset(Luma + ContentWidth, Luma[ContentWidth - 1], EncodedWidth - ContentWidth);
			}
			// Each block's four pixels summed, so the shift divides by four too; rounded half up.
			uint8* const Cb = OutCb + static_cast<int64>(BlockRow) * (EncodedWidth / 2);
			uint8* const Cr = OutCr + static_cast<int64>(BlockRow) * (EncodedWidth / 2);
			const auto WriteBlock = [&Rows, Cb, Cr](const int32 Block, const int32 Left, const int32 Right)
			{
				const int32 R = Rows[0][Left].R + Rows[0][Right].R + Rows[1][Left].R + Rows[1][Right].R;
				const int32 G = Rows[0][Left].G + Rows[0][Right].G + Rows[1][Left].G + Rows[1][Right].G;
				const int32 B = Rows[0][Left].B + Rows[0][Right].B + Rows[1][Left].B + Rows[1][Right].B;
				Cb[Block] = static_cast<uint8>(FMath::Clamp(128 + ((UR * R + UG * G + UB * B + 2048) >> 12), 16, 240));
				Cr[Block] = static_cast<uint8>(FMath::Clamp(128 + ((VR * R + VG * G + VB * B + 2048) >> 12), 16, 240));
			};
			for (int32 Block = 0; Block < InnerBlocks; ++Block)
			{
				WriteBlock(Block, Block * 2, Block * 2 + 1);
			}
			for (int32 Block = InnerBlocks; Block < EncodedWidth / 2; ++Block)
			{
				WriteBlock(Block, FMath::Min(Block * 2, ContentWidth - 1), ContentWidth - 1);
			}
		}, EParallelForFlags::BackgroundPriority);
}

bool ReadPlayCheckMp4SyncSamples(const FString& Path, TArray<bool>& OutIsSync)
{
	OutIsSync.Reset();
	const TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
	if (!File.IsValid())
	{
		return false;
	}
	struct FBox
	{
		uint32 Type = 0;
		int64 Payload = 0;
		int64 End = 0;
	};
	// Big-endian reads and boxes within Bytes; a read past its end sets bOverrun and reads 0.
	struct FReader
	{
		TArray<uint8> Bytes;
		bool bOverrun = false;

		uint64 Read(const int64 Offset, const int32 Count)
		{
			if (Offset < 0 || Offset + Count > Bytes.Num())
			{
				bOverrun = true;
				return 0;
			}
			uint64 Value = 0;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Value = (Value << 8) | Bytes[Offset + Index];
			}
			return Value;
		}

		// The whole box at Offset, ending by Limit.
		bool ReadBox(const int64 Offset, const int64 Limit, FBox& OutBox)
		{
			if (Offset + 8 > Limit)
			{
				return false;
			}
			uint64 Size = Read(Offset, 4);
			OutBox.Type = static_cast<uint32>(Read(Offset + 4, 4));
			int64 Header = 8;
			if (Size == 1)
			{
				Size = Read(Offset + 8, 8);
				Header = 16;
			}
			else if (Size == 0)
			{
				Size = static_cast<uint64>(Limit - Offset);
			}
			if (bOverrun || Size < static_cast<uint64>(Header) || Size > static_cast<uint64>(Limit - Offset))
			{
				return false;
			}
			OutBox.Payload = Offset + Header;
			OutBox.End = Offset + static_cast<int64>(Size);
			return true;
		}
	};
	const auto FourCC = [](const ANSICHAR (&Name)[5])
	{
		return (static_cast<uint32>(Name[0]) << 24) | (static_cast<uint32>(Name[1]) << 16) | (static_cast<uint32>(Name[2]) << 8) | static_cast<uint32>(Name[3]);
	};
	// ISO/IEC 14496-12 sample_is_non_sync_sample.
	constexpr uint32 NonSyncFlag = 0x00010000;
	constexpr int64 MaxIndexBoxBytes = 64 * 1024 * 1024;
	constexpr uint64 MaxSamples = 16 * 1024 * 1024;
	const int64 FileSize = File->TotalSize();
	uint32 TrackDefaultFlags = 0;
	bool bFragmented = false;
	FReader Header;
	FReader Index;
	for (int64 Offset = 0; Offset + 8 <= FileSize;)
	{
		// Only the headers of the top-level boxes and the index boxes are read; sample data is skipped.
		Header.Bytes.SetNumUninitialized(static_cast<int32>(FMath::Min<int64>(16, FileSize - Offset)));
		File->Seek(Offset);
		File->Serialize(Header.Bytes.GetData(), Header.Bytes.Num());
		FBox Box;
		if (File->IsError() || !Header.ReadBox(0, FileSize - Offset, Box))
		{
			// A box that does not fit the file: the index read so far may not be the whole of it.
			OutIsSync.Reset();
			return false;
		}
		const int64 BoxSize = Box.End;
		if (Box.Type == FourCC("moov") || Box.Type == FourCC("moof"))
		{
			if (BoxSize > MaxIndexBoxBytes)
			{
				OutIsSync.Reset();
				return false;
			}
			Index.Bytes.SetNumUninitialized(static_cast<int32>(BoxSize));
			File->Seek(Offset);
			File->Serialize(Index.Bytes.GetData(), Index.Bytes.Num());
			if (File->IsError())
			{
				OutIsSync.Reset();
				return false;
			}
			FBox Child;
			for (int64 ChildOffset = Box.Payload; Index.ReadBox(ChildOffset, Box.End, Child); ChildOffset = Child.End)
			{
				if (Box.Type == FourCC("moov") && Child.Type == FourCC("mvex"))
				{
					FBox Trex;
					for (int64 TrexOffset = Child.Payload; Index.ReadBox(TrexOffset, Child.End, Trex); TrexOffset = Trex.End)
					{
						if (Trex.Type == FourCC("trex"))
						{
							// version/flags, track_ID, default_sample_description_index, default_sample_duration, default_sample_size
							TrackDefaultFlags = static_cast<uint32>(Index.Read(Trex.Payload + 20, 4));
						}
					}
				}
				else if (Box.Type == FourCC("moof") && Child.Type == FourCC("traf"))
				{
					bFragmented = true;
					uint32 DefaultFlags = TrackDefaultFlags;
					FBox Track;
					for (int64 TrackOffset = Child.Payload; Index.ReadBox(TrackOffset, Child.End, Track); TrackOffset = Track.End)
					{
						const uint32 Flags = static_cast<uint32>(Index.Read(Track.Payload, 4)) & 0xffffff;
						if (Track.Type == FourCC("tfhd") && (Flags & 0x20) != 0)
						{
							// track_ID, then base_data_offset, sample_description_index, default duration and size when present.
							const int64 FlagsOffset = Track.Payload + 8 + ((Flags & 0x01) != 0 ? 8 : 0) + ((Flags & 0x02) != 0 ? 4 : 0)
								+ ((Flags & 0x08) != 0 ? 4 : 0) + ((Flags & 0x10) != 0 ? 4 : 0);
							DefaultFlags = static_cast<uint32>(Index.Read(FlagsOffset, 4));
						}
						else if (Track.Type == FourCC("trun"))
						{
							const uint64 SampleCount = Index.Read(Track.Payload + 4, 4);
							// More samples than any recording holds is a damaged file, not an allocation.
							if (OutIsSync.Num() + SampleCount > MaxSamples)
							{
								OutIsSync.Reset();
								return false;
							}
							int64 Cursor = Track.Payload + 8 + ((Flags & 0x01) != 0 ? 4 : 0);
							const bool bFirstFlags = (Flags & 0x04) != 0;
							const uint32 FirstFlags = bFirstFlags ? static_cast<uint32>(Index.Read(Cursor, 4)) : 0;
							Cursor += bFirstFlags ? 4 : 0;
							// Duration, size, flags and composition offset, each present or not for every sample.
							const int64 SampleBytes = ((Flags & 0x100) != 0 ? 4 : 0) + ((Flags & 0x200) != 0 ? 4 : 0) + ((Flags & 0x400) != 0 ? 4 : 0)
								+ ((Flags & 0x800) != 0 ? 4 : 0);
							// A trun whose samples do not fit its box is damaged.
							if (Cursor + static_cast<int64>(SampleCount) * SampleBytes > Track.End)
							{
								OutIsSync.Reset();
								return false;
							}
							for (uint64 Sample = 0; Sample < SampleCount && !Index.bOverrun; ++Sample)
							{
								Cursor += ((Flags & 0x100) != 0 ? 4 : 0) + ((Flags & 0x200) != 0 ? 4 : 0);
								uint32 SampleFlags = Sample == 0 && bFirstFlags ? FirstFlags : DefaultFlags;
								if ((Flags & 0x400) != 0)
								{
									SampleFlags = static_cast<uint32>(Index.Read(Cursor, 4));
									Cursor += 4;
								}
								Cursor += (Flags & 0x800) != 0 ? 4 : 0;
								OutIsSync.Add((SampleFlags & NonSyncFlag) == 0);
							}
						}
					}
				}
			}
			if (Index.bOverrun)
			{
				OutIsSync.Reset();
				return false;
			}
		}
		Offset += BoxSize;
	}
	if (!bFragmented)
	{
		OutIsSync.Reset();
		return false;
	}
	return true;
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
#include <strmif.h>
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
	// The H.264 encoder's own settings, for forcing keyframes; null when the writer does not expose it.
	TRefCountPtr<ICodecAPI> EncoderApi;
	// Sample buffers kept for reuse. One is free again once the writer has released the sample that held it, when this is
	// its only reference.
	TArray<TRefCountPtr<IMFMediaBuffer>, TInlineAllocator<4>> BufferPool;
	static constexpr int32 MaxPooledBuffers = 4;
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
	const int32 InFps, const int32 KeyframeIntervalFrames, const FPlayCheckMp4EncoderOptions& Options)
{
	check(!bInitialized && !bFinalized && !HoldsResources());
	check(InSourceWidth > 0 && InSourceHeight > 0 && InFps > 0 && KeyframeIntervalFrames > 0);

	OwningThreadId = FPlatformTLS::GetCurrentThreadId();
	OutputPath = AbsoluteMp4Path;
	SourceWidth = InSourceWidth;
	SourceHeight = InSourceHeight;
	Fps = InFps;
	FramesWritten = 0;
	SamplesEncoded = -1;
	bCanForceKeyframes = false;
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
	MP4_ENC_CHECK_HR(WriterAttributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, Options.bThrottleWrites ? FALSE : TRUE));
	MP4_ENC_CHECK_HR(WriterAttributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, FALSE));
	MP4_ENC_CHECK_HR(MFCreateSinkWriterFromMediaSink(Impl->Sink, WriterAttributes, Impl->Writer.GetInitReference()));
	// The sink's only stream.
	StreamIndex = 0;

	// I420 converted here, which the H.264 encoder takes as it is: the video processor the writer inserts for RGB32 converts
	// with BT.601 below 720 lines whatever the types say, and resamples to the declared rate. A positive stride and an
	// explicit sample size make every encoder read the frame top-down.
	const UINT32 InputStride = static_cast<UINT32>(EncodedWidth);
	TRefCountPtr<IMFMediaType> InputType;
	MP4_ENC_CHECK_HR(MFCreateMediaType(InputType.GetInitReference()));
	MP4_ENC_CHECK_HR(InputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
	// IYUV is I420's bytes without the frame-rate-converting video processor the writer inserts for MFVideoFormat_I420.
	MP4_ENC_CHECK_HR(InputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_IYUV));
	MP4_ENC_CHECK_HR(InputType->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709));
	MP4_ENC_CHECK_HR(InputType->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235));
	MP4_ENC_CHECK_HR(MFSetAttributeRatio(InputType, MF_MT_FRAME_RATE, static_cast<UINT32>(Fps), 1));
	MP4_ENC_CHECK_HR(MFSetAttributeSize(InputType, MF_MT_FRAME_SIZE, static_cast<UINT32>(EncodedWidth), static_cast<UINT32>(EncodedHeight)));
	MP4_ENC_CHECK_HR(MFSetAttributeRatio(InputType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
	MP4_ENC_CHECK_HR(InputType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
	MP4_ENC_CHECK_HR(InputType->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE));
	MP4_ENC_CHECK_HR(InputType->SetUINT32(MF_MT_DEFAULT_STRIDE, InputStride));
	MP4_ENC_CHECK_HR(InputType->SetUINT32(MF_MT_SAMPLE_SIZE, InputStride * static_cast<UINT32>(EncodedHeight) * 3 / 2));

	const auto MakeEncoderParameters = [this, KeyframeIntervalFrames, BitrateBitsPerSecond, &Options](const bool bQualityMode,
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
		MP4_ENC_CHECK_HR(OutParameters->SetUINT32(CODECAPI_AVLowLatencyMode, Options.bLowLatency ? TRUE : FALSE));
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

	// The H.264 encoder, for forcing keyframes; a video processor would recolour or retime the frames.
	TRefCountPtr<IMFSinkWriterEx> WriterEx;
	if (SUCCEEDED(Impl->Writer->QueryInterface(IID_PPV_ARGS(WriterEx.GetInitReference()))))
	{
		GUID Category = GUID_NULL;
		TRefCountPtr<IMFTransform> Transform;
		for (DWORD TransformIndex = 0;
			SUCCEEDED(WriterEx->GetTransformForStream(StreamIndex, TransformIndex, &Category, Transform.GetInitReference())); ++TransformIndex)
		{
			if (Category == MFT_CATEGORY_VIDEO_ENCODER && !Impl->EncoderApi.IsValid())
			{
				Transform->QueryInterface(IID_PPV_ARGS(Impl->EncoderApi.GetInitReference()));
			}
			else if (Category == MFT_CATEGORY_VIDEO_PROCESSOR)
			{
				UE_LOGF(LogPlayCheck, Warning,
					"FPlayCheckMp4Encoder: the writer put a video processor ahead of the H.264 encoder for %ls, so its colours or frame times may differ from the frames written",
					*OutputPath);
			}
		}
	}
	bCanForceKeyframes = Impl->EncoderApi.IsValid() && Impl->EncoderApi->IsSupported(&CODECAPI_AVEncVideoForceKeyFrame) == S_OK;

	MP4_ENC_CHECK_HR(Impl->Writer->BeginWriting());

	bInitialized = true;
	UE_LOGF(LogPlayCheck, Log,
		"FPlayCheckMp4Encoder: writing %ls (published as %ls when finalized) -- source %dx%d, encoded %dx%d @ %d fps, %lld bps, rate control %ls, GOP %d (a fragment each), %ls, keyframes %ls, thread %u",
		*PartialPath, *OutputPath, SourceWidth, SourceHeight, EncodedWidth, EncodedHeight, Fps, BitrateBitsPerSecond,
		*RateControlModeName, KeyframeIntervalFrames, Options.bThrottleWrites ? (Options.bLowLatency ? TEXT("throttled, low latency") : TEXT("throttled"))
			: (Options.bLowLatency ? TEXT("unthrottled, low latency") : TEXT("unthrottled")),
		bCanForceKeyframes ? TEXT("forceable") : TEXT("by GOP only"), OwningThreadId);
	return true;
}

// Each time is computed from the frame index rather than accumulated, so no rounding drifts.
static int64 GetPlayCheckFixedRateSampleTime(const int32 FrameIndex, const int32 Fps)
{
	constexpr int64 HundredNanosecondsPerSecond = 10000000;
	return static_cast<int64>(FrameIndex) * HundredNanosecondsPerSecond / Fps;
}

bool FPlayCheckMp4Encoder::WriteFrame(TConstArrayView<FColor> Pixels, const int32 Width, const int32 Height)
{
	const int64 SampleTime = GetPlayCheckFixedRateSampleTime(FramesWritten, Fps);
	return WriteFrameAt(Pixels, Width, Height, SampleTime, GetPlayCheckFixedRateSampleTime(FramesWritten + 1, Fps) - SampleTime);
}

bool FPlayCheckMp4Encoder::WriteFrameRows(TFunctionRef<const FColor*(int32 Row, FColor* Scratch)> GetRow)
{
	check(ContentWidth == SourceWidth && ContentHeight == SourceHeight);
	const int64 SampleTime = GetPlayCheckFixedRateSampleTime(FramesWritten, Fps);
	return WriteSample(SampleTime, GetPlayCheckFixedRateSampleTime(FramesWritten + 1, Fps) - SampleTime, false, GetRow);
}

bool FPlayCheckMp4Encoder::WriteFrameInPlaceAt(const int32 Width, const int32 Height, TFunctionRef<void(FColor* OutPixels)> Fill,
	const int64 SampleTime, const int64 SampleDuration, const bool bForceKeyframe)
{
	check(Width > 0 && Height > 0);
	// Reused, so a steady size allocates nothing.
	InPlacePixels.SetNumUninitialized(Width * Height);
	Fill(InPlacePixels.GetData());
	if (Width == ContentWidth && Height == ContentHeight)
	{
		return WriteSample(SampleTime, SampleDuration, bForceKeyframe,
			[this](const int32 Row, FColor*) { return InPlacePixels.GetData() + static_cast<int64>(Row) * ContentWidth; });
	}
	return WriteFrameAt(InPlacePixels, Width, Height, SampleTime, SampleDuration, bForceKeyframe);
}

bool FPlayCheckMp4Encoder::WriteFrameAt(TConstArrayView<FColor> Pixels, const int32 Width, const int32 Height, const int64 SampleTime,
	const int64 SampleDuration, const bool bForceKeyframe)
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

	return WriteSample(SampleTime, SampleDuration, bForceKeyframe,
		[this, ContentPixels](const int32 Row, FColor*) { return ContentPixels + static_cast<int64>(Row) * ContentWidth; });
}

bool FPlayCheckMp4Encoder::WriteSample(const int64 SampleTime, const int64 SampleDuration, const bool bForceKeyframe,
	TFunctionRef<const FColor*(int32 Row, FColor* Scratch)> GetRow)
{
	check(FPlatformTLS::GetCurrentThreadId() == OwningThreadId);
	check(SampleDuration > 0);
	check(bInitialized && !bFinalized);

	const DWORD LumaBytes = static_cast<DWORD>(EncodedWidth) * static_cast<DWORD>(EncodedHeight);
	const DWORD BufferBytes = LumaBytes * 3 / 2;
	TRefCountPtr<IMFMediaBuffer> Buffer;
	for (const TRefCountPtr<IMFMediaBuffer>& Pooled : Impl->BufferPool)
	{
		Pooled->AddRef();
		if (Pooled->Release() == 1)
		{
			Buffer = Pooled;
			break;
		}
	}
	if (!Buffer.IsValid())
	{
		MP4_ENC_CHECK_HR(MFCreateMemoryBuffer(BufferBytes, Buffer.GetInitReference()));
		if (Impl->BufferPool.Num() < FImpl::MaxPooledBuffers)
		{
			Impl->BufferPool.Add(Buffer);
		}
	}

	BYTE* Destination = nullptr;
	MP4_ENC_CHECK_HR(Buffer->Lock(&Destination, nullptr, nullptr));
	UE::PlayCheck::ConvertBgraRowsToI420(GetRow, ContentWidth, ContentHeight, EncodedWidth, EncodedHeight, Destination);
	MP4_ENC_CHECK_HR(Buffer->Unlock());
	MP4_ENC_CHECK_HR(Buffer->SetCurrentLength(BufferBytes));

	TRefCountPtr<IMFSample> Sample;
	MP4_ENC_CHECK_HR(MFCreateSample(Sample.GetInitReference()));
	MP4_ENC_CHECK_HR(Sample->AddBuffer(Buffer));
	MP4_ENC_CHECK_HR(Sample->SetSampleTime(static_cast<LONGLONG>(SampleTime)));
	MP4_ENC_CHECK_HR(Sample->SetSampleDuration(static_cast<LONGLONG>(SampleDuration)));
	if (bForceKeyframe && bCanForceKeyframes)
	{
		VARIANT Force;
		::VariantInit(&Force);
		Force.vt = VT_UI4;
		Force.ulVal = 1;
		const HRESULT ForceResult = Impl->EncoderApi->SetValue(&CODECAPI_AVEncVideoForceKeyFrame, &Force);
		if (FAILED(ForceResult) && !bWarnedForceKeyframeFailed)
		{
			bWarnedForceKeyframeFailed = true;
			UE_LOGF(LogPlayCheck, Warning, "FPlayCheckMp4Encoder: the H.264 encoder refused a forced keyframe at frame %d (0x%08X - %ls); keyframes then come by GOP (said once)",
				FramesWritten, static_cast<uint32>(ForceResult), *GetPlayCheckComErrorMessage(ForceResult));
		}
	}
	MP4_ENC_CHECK_HR(Impl->Writer->WriteSample(StreamIndex, Sample));
	++FramesWritten;
	return true;
}

bool FPlayCheckMp4Encoder::Finalize()
{
	check(FPlatformTLS::GetCurrentThreadId() == OwningThreadId);
	check(bInitialized && !bFinalized);

	MP4_ENC_CHECK_HR(Impl->Writer->Finalize());
	MF_SINK_WRITER_STATISTICS Statistics = {};
	Statistics.cb = sizeof(Statistics);
	if (SUCCEEDED(Impl->Writer->GetStatistics(StreamIndex, &Statistics)))
	{
		SamplesEncoded = static_cast<int64>(Statistics.qwNumSamplesEncoded);
	}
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

void FPlayCheckMp4Encoder::AbandonKeepingPartial()
{
	check(!bFinalized);
	ReleaseAll();
	UE_LOGF(LogPlayCheck, Log, "FPlayCheckMp4Encoder: stopped the encode of %ls after %d frames, keeping %ls as it is",
		*OutputPath, FramesWritten, *PartialPath);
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

bool FPlayCheckMp4Encoder::Initialize(const FString&, const int32, const int32, const int32, const int32, const FPlayCheckMp4EncoderOptions&)
{
	LastError = TEXT("mp4 encoding is only supported on Windows (Media Foundation)");
	return false;
}

bool FPlayCheckMp4Encoder::WriteFrame(TConstArrayView<FColor>, const int32, const int32)
{
	LastError = TEXT("mp4 encoding is only supported on Windows (Media Foundation)");
	return false;
}

bool FPlayCheckMp4Encoder::WriteFrameAt(TConstArrayView<FColor>, const int32, const int32, const int64, const int64, const bool)
{
	LastError = TEXT("mp4 encoding is only supported on Windows (Media Foundation)");
	return false;
}

bool FPlayCheckMp4Encoder::WriteFrameInPlaceAt(const int32, const int32, TFunctionRef<void(FColor*)>, const int64, const int64, const bool)
{
	LastError = TEXT("mp4 encoding is only supported on Windows (Media Foundation)");
	return false;
}

bool FPlayCheckMp4Encoder::WriteFrameRows(TFunctionRef<const FColor*(int32, FColor*)>)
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
void FPlayCheckMp4Encoder::AbandonKeepingPartial() {}
void FPlayCheckMp4Encoder::ReleaseAll() {}

#endif // PLATFORM_WINDOWS

namespace UE::PlayCheck
{
	// EncodeFrameSequence's loop and outcome: ProduceFrame readies frame FrameIndex and gives its size, WriteFrame writes it.
	static FPlayCheckMp4EncodeOutcome EncodeFrames(const FString& AbsoluteMp4Path, const int32 FrameCount, const int32 Fps, const int32 KeyframeIntervalFrames,
		TFunctionRef<bool(int32 FrameIndex, int32& OutWidth, int32& OutHeight, FString& OutError)> ProduceFrame,
		TFunctionRef<bool(FPlayCheckMp4Encoder& Encoder, int32 Width, int32 Height)> WriteFrame, const std::atomic<bool>& bCancelRequested);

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
		TArray<FColor> FramePixels;
		return EncodeFrames(AbsoluteMp4Path, FrameCount, Fps, KeyframeIntervalFrames,
			[&ProduceFrame, &FramePixels](const int32 FrameIndex, int32& OutWidth, int32& OutHeight, FString& OutError)
			{
				if (!ProduceFrame(FrameIndex, FramePixels, OutWidth, OutHeight, OutError))
				{
					return false;
				}
				// The encoder asserts these; from a producer they are a failed encode, not a crash.
				if (OutWidth <= 0 || OutHeight <= 0 || FramePixels.Num() != static_cast<int64>(OutWidth) * OutHeight)
				{
					OutError = FString::Printf(TEXT("the producer returned a %dx%d frame with %d pixels"), OutWidth, OutHeight, FramePixels.Num());
					return false;
				}
				return true;
			},
			[&FramePixels](FPlayCheckMp4Encoder& Encoder, const int32 Width, const int32 Height) { return Encoder.WriteFrame(FramePixels, Width, Height); },
			bCancelRequested);
	}

	FPlayCheckMp4EncodeOutcome EncodeFrameRowsSequence(const FString& AbsoluteMp4Path, const int32 FrameCount, const int32 Fps,
		const int32 KeyframeIntervalFrames, const int32 Width, const int32 Height, TFunctionRef<bool(int32 FrameIndex, FString& OutError)> ProduceFrame,
		TFunctionRef<const FColor*(int32 Row, FColor* Scratch)> GetRow, const std::atomic<bool>& bCancelRequested)
	{
		return EncodeFrames(AbsoluteMp4Path, FrameCount, Fps, KeyframeIntervalFrames,
			[&ProduceFrame, Width, Height](const int32 FrameIndex, int32& OutWidth, int32& OutHeight, FString& OutError)
			{
				OutWidth = Width;
				OutHeight = Height;
				return ProduceFrame(FrameIndex, OutError);
			},
			[&GetRow](FPlayCheckMp4Encoder& Encoder, const int32, const int32) { return Encoder.WriteFrameRows(GetRow); },
			bCancelRequested);
	}

	static FPlayCheckMp4EncodeOutcome EncodeFrames(const FString& AbsoluteMp4Path, const int32 FrameCount, const int32 Fps, const int32 KeyframeIntervalFrames,
		TFunctionRef<bool(int32 FrameIndex, int32& OutWidth, int32& OutHeight, FString& OutError)> ProduceFrame,
		TFunctionRef<bool(FPlayCheckMp4Encoder& Encoder, int32 Width, int32 Height)> WriteFrame, const std::atomic<bool>& bCancelRequested)
	{
		check(FrameCount > 0 && Fps > 0 && KeyframeIntervalFrames > 0);

		const double StartSeconds = FPlatformTime::Seconds();
		UE_LOGF(LogPlayCheck, Log,
			"UE::PlayCheck::EncodeFrameSequence: %d frames @ %d fps -> %ls (thread %u)",
			FrameCount, Fps, *AbsoluteMp4Path, FPlatformTLS::GetCurrentThreadId());

		FPlayCheckMp4EncodeOutcome Outcome;
		FPlayCheckMp4Encoder Encoder;
		bool bEncoderStarted = false;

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
			if (!ProduceFrame(FrameIndex, FrameWidth, FrameHeight, ProducerError))
			{
				Outcome.Error = FString::Printf(TEXT("frame %d: %s"), FrameIndex, *ProducerError);
				bFailed = true;
				break;
			}

			if (FrameIndex == 0)
			{
				bEncoderStarted = true;
				// Throttled, so frames wait here rather than piling up inside Media Foundation.
				FPlayCheckMp4EncoderOptions Options;
				Options.bThrottleWrites = true;
				if (!Encoder.Initialize(AbsoluteMp4Path, FrameWidth, FrameHeight, Fps, KeyframeIntervalFrames, Options))
				{
					Outcome.Error = Encoder.GetLastError();
					bFailed = true;
					break;
				}
			}

			if (!WriteFrame(Encoder, FrameWidth, FrameHeight))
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
