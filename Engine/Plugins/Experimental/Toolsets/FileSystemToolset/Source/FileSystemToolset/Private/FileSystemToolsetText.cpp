// Copyright Epic Games, Inc. All Rights Reserved.

#include "FileSystemToolset.h"
#include "FileSystemToolsetAsync.h"
#include "FileSystemToolsetUtils.h"

#include "Async/Async.h"
#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"
#include "Containers/StringConv.h"
#include "HAL/FileManager.h"
#include "HAL/UnrealMemory.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/Archive.h"

namespace UE::FileSystemToolset::Private
{
	bool CanEncodeLegacySingleByte(const FString& Contents)
	{
		for (const TCHAR Character : Contents)
		{
			if (static_cast<uint32>(Character) > 0xff)
			{
				return false;
			}
		}
		return true;
	}

	bool SaveTextFile(const FString& FullPath, const FString& Contents, FFileHelper::EEncodingOptions Encoding)
	{
		if (Contents.IsEmpty())
		{
			TArray<uint8> Bytes;
			if (Encoding == FFileHelper::EEncodingOptions::ForceUTF8)
			{
				Bytes = { 0xef, 0xbb, 0xbf };
			}
			else if (Encoding == FFileHelper::EEncodingOptions::ForceUnicode)
			{
				Bytes = { 0xff, 0xfe };
			}
			return FFileHelper::SaveArrayToFile(Bytes, *FullPath);
		}
		if (Encoding == FFileHelper::EEncodingOptions::ForceAnsi)
		{
			TArray<uint8> Bytes;
			Bytes.Reserve(Contents.Len());
			for (const TCHAR Character : Contents)
			{
				Bytes.Add(static_cast<uint8>(Character));
			}
			return FFileHelper::SaveArrayToFile(Bytes, *FullPath);
		}
		return FFileHelper::SaveStringToFile(Contents, *FullPath, Encoding);
	}

	bool TryWriteTextFile(const FString& Path, const FString& Contents, bool bOverwrite, FFileHelper::EEncodingOptions Encoding)
	{
		FString FullPath;
		if (!TryResolvePath(Path, true, FullPath))
		{
			return false;
		}
		if (Encoding == FFileHelper::EEncodingOptions::ForceAnsi && !CanEncodeLegacySingleByte(Contents))
		{
			RaiseFileSystemError(FString::Printf(TEXT("Could not write '%s': its legacy single-byte encoding cannot represent the new text."), *FullPath));
			return false;
		}
		IFileManager& FileManager = IFileManager::Get();
		const bool bFileExists = FileManager.FileExists(*FullPath);
		if (!bOverwrite && bFileExists)
		{
			RaiseFileSystemError(FString::Printf(TEXT("File '%s' already exists. Set bOverwrite to true to replace it."), *FullPath));
			return false;
		}
		const FString ParentDirectory = FPaths::GetPath(FullPath);
		if (!FileManager.MakeDirectory(*ParentDirectory, true))
		{
			RaiseFileSystemError(FString::Printf(TEXT("Could not write '%s'."), *FullPath));
			return false;
		}
		FString PreparationError;
		if (bFileExists && !TryPrepareFileForWrite(FullPath, PreparationError))
		{
			RaiseFileSystemError(PreparationError);
			return false;
		}
		const FString TemporaryPath = FPaths::Combine(ParentDirectory, FString::Printf(TEXT("%s.%s.tmp"), *FPaths::GetCleanFilename(FullPath), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		bool bDeleteTemporaryFile = true;
		ON_SCOPE_EXIT
		{
			if (bDeleteTemporaryFile)
			{
				FileManager.Delete(*TemporaryPath, false, true, true);
			}
		};
		if (!SaveTextFile(TemporaryPath, Contents, Encoding))
		{
			RaiseFileSystemError(FString::Printf(TEXT("Could not write temporary file '%s'."), *TemporaryPath));
			return false;
		}
		FString MoveError;
		if (!MoveTemporaryFile(FullPath, TemporaryPath, bFileExists, MoveError))
		{
			RaiseFileSystemError(MoveError);
			return false;
		}
		bDeleteTemporaryFile = false;
		return true;
	}

	int64 GetEncodedTextByteCount(const FString& Contents, FFileHelper::EEncodingOptions Encoding)
	{
		if (Contents.IsEmpty())
		{
			return Encoding == FFileHelper::EEncodingOptions::ForceUTF8 ? 3 : Encoding == FFileHelper::EEncodingOptions::ForceUnicode ? 2 : 0;
		}
		if (Encoding == FFileHelper::EEncodingOptions::ForceUTF8 || Encoding == FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
		{
			const FTCHARToUTF8 UTF8Contents(*Contents, Contents.Len());
			return UTF8Contents.Length() + (Encoding == FFileHelper::EEncodingOptions::ForceUTF8 ? 3 : 0);
		}
		if (Encoding == FFileHelper::EEncodingOptions::ForceUnicode || (Encoding == FFileHelper::EEncodingOptions::AutoDetect && !FCString::IsPureAnsi(*Contents, Contents.Len())))
		{
			const FTCHARToUTF16 UTF16Contents(*Contents, Contents.Len());
			return sizeof(UTF16CHAR) + static_cast<int64>(UTF16Contents.Length()) * sizeof(UTF16CHAR);
		}
		return StringCast<ANSICHAR>(*Contents, Contents.Len()).Length();
	}

	bool TryWriteEditedText(const FString& Path, const FString& OriginalContents, const FString& UpdatedContents, FFileHelper::EEncodingOptions Encoding)
	{
		if (UpdatedContents.Equals(OriginalContents, ESearchCase::CaseSensitive))
		{
			RaiseFileSystemError(FString::Printf(TEXT("Edit does not change '%s'."), *Path));
			return false;
		}
		if (GetEncodedTextByteCount(UpdatedContents, Encoding) > MaximumEditableTextFileBytes)
		{
			RaiseFileSystemError(FString::Printf(TEXT("Edited file '%s' would exceed 1 MiB."), *Path));
			return false;
		}
		return TryWriteTextFile(Path, UpdatedContents, true, Encoding);
	}

	const TCHAR* DetectLineEnding(const FString& Contents)
	{
		int32 FirstLineFeed = INDEX_NONE;
		if (!Contents.FindChar(TEXT('\n'), FirstLineFeed))
		{
			return TEXT("\n");
		}
		return FirstLineFeed > 0 && Contents[FirstLineFeed - 1] == TEXT('\r') ? TEXT("\r\n") : TEXT("\n");
	}

	FString ConvertLineEndings(const FString& Text, const TCHAR* LineEnding)
	{
		FString Converted = Text.Replace(TEXT("\r\n"), TEXT("\n"), ESearchCase::CaseSensitive);
		if (FCString::Strcmp(LineEnding, TEXT("\n")) != 0)
		{
			Converted.ReplaceInline(TEXT("\n"), LineEnding, ESearchCase::CaseSensitive);
		}
		return Converted;
	}

	const TCHAR* OppositeLineEnding(const TCHAR* LineEnding)
	{
		return FCString::Strcmp(LineEnding, TEXT("\n")) == 0 ? TEXT("\r\n") : TEXT("\n");
	}

	TArray<int32> FindLineStarts(const FString& Contents)
	{
		TArray<int32> LineStarts;
		LineStarts.Add(0);
		for (int32 Index = 0; Index < Contents.Len(); ++Index)
		{
			if (Contents[Index] == TEXT('\n'))
			{
				LineStarts.Add(Index + 1);
			}
		}
		return LineStarts;
	}

	int32 CountLines(const FString& Contents)
	{
		if (Contents.IsEmpty())
		{
			return 0;
		}
		return FindLineStarts(Contents).Num() - (Contents.EndsWith(TEXT("\n"), ESearchCase::CaseSensitive) ? 1 : 0);
	}

	int32 CountOccurrences(const FString& Contents, const FString& Anchor, int32& OutFirstIndex)
	{
		OutFirstIndex = INDEX_NONE;
		int32 Count = 0;
		int32 SearchFrom = 0;
		while (true)
		{
			const int32 Found = Contents.Find(Anchor, ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchFrom);
			if (Found == INDEX_NONE)
			{
				return Count;
			}
			if (Count == 0)
			{
				OutFirstIndex = Found;
			}
			++Count;
			SearchFrom = Found + 1;
		}
	}

	int32 LineForOffset(const TArray<int32>& LineStarts, int32 Offset)
	{
		int32 Line = 1;
		for (int32 Index = 1; Index < LineStarts.Num() && LineStarts[Index] <= Offset; ++Index)
		{
			Line = Index + 1;
		}
		return Line;
	}

	enum class EStreamTextEncoding : uint8
	{
		UndeterminedNoByteOrderMark,
		Utf8,
		Utf8WithByteOrderMark,
		LegacySingleByte,
		Utf16LittleEndian,
		Utf16BigEndian,
	};

	bool ReadArchiveBytes(FArchive& Archive, TArray<uint8>& Buffer, int64 ByteCount)
	{
		Buffer.SetNumUninitialized(static_cast<int32>(ByteCount));
		Archive.Serialize(Buffer.GetData(), ByteCount);
		return !Archive.IsError();
	}

	struct FUtf8ValidationState
	{
		int32 RemainingContinuationBytes = 0;
		uint8 MinimumContinuationByte = 0x80;
		uint8 MaximumContinuationByte = 0xbf;
	};

	bool ValidateUtf8Bytes(TConstArrayView<uint8> Bytes, FUtf8ValidationState& State)
	{
		for (const uint8 Byte : Bytes)
		{
			if (State.RemainingContinuationBytes > 0)
			{
				if (Byte < State.MinimumContinuationByte || Byte > State.MaximumContinuationByte)
				{
					return false;
				}
				--State.RemainingContinuationBytes;
				State.MinimumContinuationByte = 0x80;
				State.MaximumContinuationByte = 0xbf;
				continue;
			}
			if (Byte <= 0x7f)
			{
				continue;
			}
			if (Byte >= 0xc2 && Byte <= 0xdf)
			{
				State.RemainingContinuationBytes = 1;
			}
			else if (Byte >= 0xe0 && Byte <= 0xef)
			{
				State.RemainingContinuationBytes = 2;
				State.MinimumContinuationByte = Byte == 0xe0 ? 0xa0 : 0x80;
				State.MaximumContinuationByte = Byte == 0xed ? 0x9f : 0xbf;
			}
			else if (Byte >= 0xf0 && Byte <= 0xf4)
			{
				State.RemainingContinuationBytes = 3;
				State.MinimumContinuationByte = Byte == 0xf0 ? 0x90 : 0x80;
				State.MaximumContinuationByte = Byte == 0xf4 ? 0x8f : 0xbf;
			}
			else
			{
				return false;
			}
		}
		return true;
	}

	bool IsValidUtf8(TConstArrayView<uint8> Bytes)
	{
		FUtf8ValidationState State;
		return ValidateUtf8Bytes(Bytes, State) && State.RemainingContinuationBytes == 0;
	}

	bool DetectStreamTextEncoding(FArchive& Archive, const FString& FullPath, EStreamTextEncoding& OutEncoding, int64& OutByteOrderMarkBytes, FString& OutError)
	{
		OutEncoding = EStreamTextEncoding::UndeterminedNoByteOrderMark;
		OutByteOrderMarkBytes = 0;
		const int64 FileBytes = Archive.TotalSize();
		TArray<uint8> Prefix;
		if (!ReadArchiveBytes(Archive, Prefix, FMath::Min<int64>(FileBytes, 3)))
		{
			OutError = FString::Printf(TEXT("Could not read '%s'."), *FullPath);
			return false;
		}
		if (Prefix.Num() >= 2 && Prefix[0] == 0xff && Prefix[1] == 0xfe)
		{
			OutEncoding = EStreamTextEncoding::Utf16LittleEndian;
			OutByteOrderMarkBytes = 2;
			if ((FileBytes - OutByteOrderMarkBytes) % sizeof(UTF16CHAR) == 0)
			{
				return true;
			}
			OutError = FString::Printf(TEXT("File '%s' contains incomplete UTF-16 text."), *FullPath);
			return false;
		}
		if (Prefix.Num() >= 2 && Prefix[0] == 0xfe && Prefix[1] == 0xff)
		{
			OutEncoding = EStreamTextEncoding::Utf16BigEndian;
			OutByteOrderMarkBytes = 2;
			if ((FileBytes - OutByteOrderMarkBytes) % sizeof(UTF16CHAR) == 0)
			{
				return true;
			}
			OutError = FString::Printf(TEXT("File '%s' contains incomplete UTF-16 text."), *FullPath);
			return false;
		}
		if (Prefix.Num() >= 3 && Prefix[0] == 0xef && Prefix[1] == 0xbb && Prefix[2] == 0xbf)
		{
			OutEncoding = EStreamTextEncoding::Utf8WithByteOrderMark;
			OutByteOrderMarkBytes = 3;
		}
		return true;
	}

	bool DecodeStreamLine(const TArray<uint8>& Bytes, EStreamTextEncoding& Encoding, const FString& FullPath, FString& OutLine, FString& OutError)
	{
		OutLine.Reset();
		if (Encoding == EStreamTextEncoding::UndeterminedNoByteOrderMark)
		{
			bool bContainsNonAsciiByte = false;
			for (const uint8 Byte : Bytes)
			{
				bContainsNonAsciiByte |= Byte >= 0x80;
			}
			if (!bContainsNonAsciiByte)
			{
				OutLine.Reserve(Bytes.Num());
				for (const uint8 Byte : Bytes)
				{
					OutLine.AppendChar(static_cast<TCHAR>(Byte));
				}
				return true;
			}
			if (IsValidUtf8(Bytes))
			{
				Encoding = EStreamTextEncoding::Utf8;
			}
			else
			{
#if PLATFORM_TCHAR_IS_UTF8CHAR
				OutError = FString::Printf(TEXT("File '%s' is not valid UTF-8."), *FullPath);
				return false;
#else
				Encoding = EStreamTextEncoding::LegacySingleByte;
#endif
			}
		}
		if (Encoding == EStreamTextEncoding::LegacySingleByte)
		{
			OutLine.Reserve(Bytes.Num());
			for (const uint8 Byte : Bytes)
			{
				OutLine.AppendChar(static_cast<TCHAR>(Byte));
			}
			return true;
		}
		if (Encoding == EStreamTextEncoding::Utf8 || Encoding == EStreamTextEncoding::Utf8WithByteOrderMark)
		{
			if (Bytes.IsEmpty())
			{
				return true;
			}
			if (!IsValidUtf8(Bytes))
			{
				OutError = FString::Printf(TEXT("File '%s' is not valid UTF-8."), *FullPath);
				return false;
			}
			const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
			OutLine = FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
			return true;
		}
		if (Bytes.Num() % sizeof(UTF16CHAR) != 0)
		{
			OutError = FString::Printf(TEXT("File '%s' contains incomplete UTF-16 text."), *FullPath);
			return false;
		}
		TArray<UTF16CHAR> Characters;
		Characters.SetNumUninitialized(Bytes.Num() / sizeof(UTF16CHAR));
		for (int32 CharacterIndex = 0; CharacterIndex < Characters.Num(); ++CharacterIndex)
		{
			const int32 ByteIndex = CharacterIndex * sizeof(UTF16CHAR);
			Characters[CharacterIndex] = Encoding == EStreamTextEncoding::Utf16LittleEndian ? static_cast<UTF16CHAR>(Bytes[ByteIndex] | (Bytes[ByteIndex + 1] << 8)) : static_cast<UTF16CHAR>((Bytes[ByteIndex] << 8) | Bytes[ByteIndex + 1]);
		}
		for (int32 CharacterIndex = 0; CharacterIndex < Characters.Num(); ++CharacterIndex)
		{
			const UTF16CHAR Character = Characters[CharacterIndex];
			if (Character >= 0xd800 && Character <= 0xdbff)
			{
				if (++CharacterIndex >= Characters.Num() || Characters[CharacterIndex] < 0xdc00 || Characters[CharacterIndex] > 0xdfff)
				{
					OutError = FString::Printf(TEXT("File '%s' contains invalid UTF-16 text."), *FullPath);
					return false;
				}
			}
			else if (Character >= 0xdc00 && Character <= 0xdfff)
			{
				OutError = FString::Printf(TEXT("File '%s' contains invalid UTF-16 text."), *FullPath);
				return false;
			}
		}
		const FUTF16ToTCHAR Converted(Characters.GetData(), Characters.Num());
		OutLine = FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
		return true;
	}

	bool TryReadTextFileRange(const FString& FullPath, int32 FirstLine, int32 MaximumLines, TFunctionRef<bool()> IsCancellationRequested, FFileSystemTextReadResult& OutResult, FString& OutError)
	{
		OutResult = {};
		bool bSucceeded = false;
		ON_SCOPE_EXIT
		{
			if (!bSucceeded)
			{
				OutResult = {};
			}
		};
		TUniquePtr<FArchive> Archive(IFileManager::Get().CreateFileReader(*FullPath));
		if (!Archive)
		{
			OutError = FString::Printf(TEXT("Could not read '%s'."), *FullPath);
			return false;
		}
		EStreamTextEncoding Encoding;
		int64 ByteOrderMarkBytes = 0;
		if (!DetectStreamTextEncoding(*Archive, FullPath, Encoding, ByteOrderMarkBytes, OutError))
		{
			return false;
		}
		Archive->Seek(ByteOrderMarkBytes);
		const int64 FileBytes = Archive->TotalSize();
		const int32 CodeUnitBytes = Encoding == EStreamTextEncoding::Utf16LittleEndian || Encoding == EStreamTextEncoding::Utf16BigEndian ? sizeof(UTF16CHAR) : 1;
		TArray<uint8> Buffer;
		TArray<uint8> SelectedLineBytes;
		FUtf8ValidationState SkippedLineUtf8State;
		bool bSkippedLineIsValidUtf8 = true;
		bool bSkippedLineContainsNonAscii = false;
		int32 CurrentLine = 1;
		int32 ReturnedLineCount = 0;
		int64 ReturnedUtf8Bytes = 0;
		bool bStopReading = false;
		bool bReadFailed = false;
		auto FinishSelectedLine = [&]()
		{
			FString Line;
			if (!DecodeStreamLine(SelectedLineBytes, Encoding, FullPath, Line, OutError))
			{
				bReadFailed = true;
				bStopReading = true;
				return;
			}
			const FTCHARToUTF8 Utf8Line(*Line, Line.Len());
			const int64 LineUtf8Bytes = Utf8Line.Length();
			if (LineUtf8Bytes > MaximumTextReadResultBytes)
			{
				OutError = FString::Printf(TEXT("Line %d in '%s' exceeds 1 MiB of UTF-8 text."), CurrentLine, *FullPath);
				bReadFailed = true;
				bStopReading = true;
				return;
			}
			if (ReturnedUtf8Bytes + LineUtf8Bytes > MaximumTextReadResultBytes)
			{
				OutResult.bTruncated = true;
				bStopReading = true;
				return;
			}
			if (ReturnedLineCount == 0)
			{
				OutResult.FirstLine = CurrentLine;
			}
			OutResult.Contents += Line;
			OutResult.LastLine = CurrentLine;
			ReturnedUtf8Bytes += LineUtf8Bytes;
			++ReturnedLineCount;
			SelectedLineBytes.Reset();
		};

		while (!bStopReading && Archive->Tell() < FileBytes)
		{
			if (IsCancellationRequested())
			{
				OutError = TEXT("Text read was canceled.");
				return false;
			}
			const int64 BytesToRead = FMath::Min<int64>(FileReadBufferBytes, FileBytes - Archive->Tell());
			if (BytesToRead % CodeUnitBytes != 0 || !ReadArchiveBytes(*Archive, Buffer, BytesToRead))
			{
				OutError = FString::Printf(TEXT("Could not read '%s'."), *FullPath);
				return false;
			}
			for (int32 ByteIndex = 0; ByteIndex < Buffer.Num() && !bStopReading; ByteIndex += CodeUnitBytes)
			{
				if (CurrentLine >= FirstLine && ReturnedLineCount >= MaximumLines)
				{
					OutResult.bTruncated = true;
					bStopReading = true;
					break;
				}
				const bool bSelectedLine = CurrentLine >= FirstLine;
				if (!bSelectedLine && Encoding == EStreamTextEncoding::UndeterminedNoByteOrderMark)
				{
					bSkippedLineContainsNonAscii |= Buffer[ByteIndex] >= 0x80;
					bSkippedLineIsValidUtf8 = bSkippedLineIsValidUtf8 && ValidateUtf8Bytes(MakeArrayView(Buffer.GetData() + ByteIndex, 1), SkippedLineUtf8State);
				}
				if (bSelectedLine)
				{
					SelectedLineBytes.Append(Buffer.GetData() + ByteIndex, CodeUnitBytes);
					if (SelectedLineBytes.Num() > MaximumTextReadSourceLineBytes)
					{
						OutError = FString::Printf(TEXT("Line %d in '%s' exceeds 1 MiB of UTF-8 text."), CurrentLine, *FullPath);
						return false;
					}
				}
				const uint16 CodeUnit = CodeUnitBytes == 1 ? Buffer[ByteIndex] : Encoding == EStreamTextEncoding::Utf16LittleEndian ? static_cast<uint16>(Buffer[ByteIndex] | (Buffer[ByteIndex + 1] << 8)) : static_cast<uint16>((Buffer[ByteIndex] << 8) | Buffer[ByteIndex + 1]);
				if (CodeUnit == TEXT('\n'))
				{
					if (!bSelectedLine && Encoding == EStreamTextEncoding::UndeterminedNoByteOrderMark)
					{
						if (bSkippedLineContainsNonAscii)
						{
							Encoding = bSkippedLineIsValidUtf8 && SkippedLineUtf8State.RemainingContinuationBytes == 0 ? EStreamTextEncoding::Utf8 : EStreamTextEncoding::LegacySingleByte;
#if PLATFORM_TCHAR_IS_UTF8CHAR
							if (Encoding == EStreamTextEncoding::LegacySingleByte)
							{
								OutError = FString::Printf(TEXT("File '%s' is not valid UTF-8."), *FullPath);
								return false;
							}
#endif
						}
						SkippedLineUtf8State = {};
						bSkippedLineIsValidUtf8 = true;
						bSkippedLineContainsNonAscii = false;
					}
					if (bSelectedLine)
					{
						FinishSelectedLine();
					}
					if (CurrentLine == MAX_int32)
					{
						OutResult.bTruncated = ByteIndex + CodeUnitBytes < Buffer.Num() || Archive->Tell() < FileBytes;
						bStopReading = true;
						break;
					}
					++CurrentLine;
				}
			}
		}
		if (!bStopReading && !SelectedLineBytes.IsEmpty())
		{
			FinishSelectedLine();
		}
		bSucceeded = !bReadFailed;
		return bSucceeded;
	}

	// A failed read must remain distinct from an empty file because an edit could otherwise truncate the file.
	bool TryReadEditableTextFile(const FString& Path, FString& OutContents, FFileHelper::EEncodingOptions& OutEncoding)
	{
		OutContents.Reset();
		FString FullPath;
		if (!TryResolvePath(Path, false, FullPath))
		{
			return false;
		}
		if (IFileManager::Get().FileSize(*FullPath) > MaximumEditableTextFileBytes)
		{
			RaiseFileSystemError(FString::Printf(TEXT("File '%s' exceeds 1 MiB."), *FullPath));
			return false;
		}
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *FullPath))
		{
			RaiseFileSystemError(FString::Printf(TEXT("Could not read '%s'."), *FullPath));
			return false;
		}
		if (Bytes.Num() > MaximumEditableTextFileBytes)
		{
			RaiseFileSystemError(FString::Printf(TEXT("File '%s' exceeds 1 MiB."), *FullPath));
			return false;
		}
		const bool bUtf16BigEndian = Bytes.Num() >= 2 && Bytes[0] == 0xfe && Bytes[1] == 0xff;
		if (bUtf16BigEndian)
		{
			RaiseFileSystemError(FString::Printf(TEXT("File '%s' uses big-endian UTF-16, which this tool cannot edit without changing its encoding."), *FullPath));
			return false;
		}
		const bool bUtf16LittleEndian = Bytes.Num() >= 2 && Bytes[0] == 0xff && Bytes[1] == 0xfe;
		const bool bUTF8WithByteOrderMark = Bytes.Num() >= 3 && Bytes[0] == 0xef && Bytes[1] == 0xbb && Bytes[2] == 0xbf;
		if (bUtf16LittleEndian && (Bytes.Num() - 2) % sizeof(UTF16CHAR) != 0)
		{
			RaiseFileSystemError(FString::Printf(TEXT("File '%s' contains incomplete UTF-16 text."), *FullPath));
			return false;
		}
		if (bUTF8WithByteOrderMark && !IsValidUtf8(MakeArrayView(Bytes).RightChop(3)))
		{
			RaiseFileSystemError(FString::Printf(TEXT("File '%s' is not valid UTF-8."), *FullPath));
			return false;
		}
		if (bUtf16LittleEndian || bUTF8WithByteOrderMark)
		{
			FFileHelper::BufferToString(OutContents, Bytes.GetData(), Bytes.Num());
			OutEncoding = bUtf16LittleEndian ? FFileHelper::EEncodingOptions::ForceUnicode : FFileHelper::EEncodingOptions::ForceUTF8;
			return true;
		}
		if (Bytes.IsEmpty())
		{
			OutEncoding = FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM;
			return true;
		}
		const FUTF8ToTCHAR UTF8(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
		const FTCHARToUTF8 RoundTrip(UTF8.Get(), UTF8.Length());
		const bool bValidUTF8 = RoundTrip.Length() == Bytes.Num() && FMemory::Memcmp(RoundTrip.Get(), Bytes.GetData(), Bytes.Num()) == 0;
		if (bValidUTF8)
		{
			OutContents = FString::ConstructFromPtrSize(UTF8.Get(), UTF8.Length());
			OutEncoding = FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM;
			return true;
		}
#if PLATFORM_TCHAR_IS_UTF8CHAR
		RaiseFileSystemError(FString::Printf(TEXT("File '%s' is not valid UTF-8."), *FullPath));
		return false;
#else
		OutContents.Reserve(Bytes.Num());
		for (const uint8 Byte : Bytes)
		{
			OutContents.AppendChar(static_cast<TCHAR>(Byte));
		}
		OutEncoding = FFileHelper::EEncodingOptions::ForceAnsi;
		return true;
#endif
	}

	int32 EditLinesInSnapshot(const FString& Path, const FString& Contents, FFileHelper::EEncodingOptions Encoding, int32 FirstLine, int32 LastLine, const FString& NewText, EFileSystemEditMode EditMode)
	{
		if (EditMode != EFileSystemEditMode::Replace && EditMode != EFileSystemEditMode::InsertBefore && EditMode != EFileSystemEditMode::InsertAfter)
		{
			RaiseFileSystemError(TEXT("EditMode is invalid."));
			return -1;
		}

		const int32 LineCount = CountLines(Contents);
		if (FirstLine < 1 || FirstLine > LineCount)
		{
			RaiseFileSystemError(FString::Printf(TEXT("FirstLine %d is out of range for a file of %d lines."), FirstLine, LineCount));
			return -1;
		}
		if (LastLine < FirstLine || LastLine > LineCount)
		{
			RaiseFileSystemError(FString::Printf(TEXT("LastLine %d is out of range for FirstLine %d in a file of %d lines."), LastLine, FirstLine, LineCount));
			return -1;
		}

		const TArray<int32> LineStarts = FindLineStarts(Contents);
		const int32 SelectionStartOffset = LineStarts[FirstLine - 1];
		const int32 SelectionEndOffset = LineStarts.IsValidIndex(LastLine) ? LineStarts[LastLine] : Contents.Len();
		const int32 StartOffset = EditMode == EFileSystemEditMode::InsertAfter ? SelectionEndOffset : SelectionStartOffset;
		const int32 EndOffset = EditMode == EFileSystemEditMode::Replace ? SelectionEndOffset : StartOffset;

		const TCHAR* LineEnding = DetectLineEnding(Contents);
		FString Replacement = ConvertLineEndings(NewText, LineEnding);
		const bool bAppendingAfterUnterminatedLine = EditMode == EFileSystemEditMode::InsertAfter && StartOffset == Contents.Len() && !Contents.EndsWith(TEXT("\n"), ESearchCase::CaseSensitive) && !Replacement.IsEmpty();
		if (bAppendingAfterUnterminatedLine)
		{
			Replacement = LineEnding + Replacement;
		}
		const bool bNeedsTrailingEnding = !Replacement.IsEmpty() && (EndOffset < Contents.Len() || Contents.EndsWith(TEXT("\n"), ESearchCase::CaseSensitive));
		if (bNeedsTrailingEnding && !Replacement.EndsWith(LineEnding, ESearchCase::CaseSensitive))
		{
			Replacement += LineEnding;
		}

		const FString Updated = Contents.Left(StartOffset) + Replacement + Contents.RightChop(EndOffset);
		return TryWriteEditedText(Path, Contents, Updated, Encoding) ? CountLines(Updated) : -1;
	}
}

UToolCallAsyncResultFileSystemTextRead* UFileSystemToolset::ReadTextFile(const FString& Path, int32 FirstLine, int32 MaximumLines)
{
	using namespace UE::AsyncFunctionResult;

	if (FirstLine < 1)
	{
		return MakeErrorResult<UToolCallAsyncResultFileSystemTextRead>(TEXT("FileSystemToolset: FirstLine must be at least 1."));
	}
	if (MaximumLines < 1 || MaximumLines > UE::FileSystemToolset::Private::MaximumReadLineCount)
	{
		return MakeErrorResult<UToolCallAsyncResultFileSystemTextRead>(FString::Printf(TEXT("FileSystemToolset: MaximumLines must be from 1 through %d."), UE::FileSystemToolset::Private::MaximumReadLineCount));
	}
	FString FullPath;
	if (!UE::FileSystemToolset::Private::TryResolvePath(Path, false, FullPath))
	{
		return MakeErrorResult<UToolCallAsyncResultFileSystemTextRead>(TEXT("FileSystemToolset: Path is invalid."));
	}
	TSharedPtr<UE::FileSystemToolset::Private::FTrackedAsyncWork, ESPMode::ThreadSafe> Work = UE::FileSystemToolset::Private::BeginTrackedAsyncWork();
	if (!Work.IsValid())
	{
		return MakeErrorResult<UToolCallAsyncResultFileSystemTextRead>(TEXT("FileSystemToolset: File system work is shutting down."));
	}
	UToolCallAsyncResultFileSystemTextRead* Result = NewObject<UToolCallAsyncResultFileSystemTextRead>();
	TSharedRef<TStrongObjectPtr<UToolCallAsyncResultFileSystemTextRead>, ESPMode::ThreadSafe> StrongResult = MakeShared<TStrongObjectPtr<UToolCallAsyncResultFileSystemTextRead>, ESPMode::ThreadSafe>(Result);
	Async(EAsyncExecution::ThreadPool, [FullPath = MoveTemp(FullPath), FirstLine, MaximumLines, StrongResult, Work = MoveTemp(Work)]()
	{
		FFileSystemTextReadResult TextRead;
		FString Error;
		const bool bSucceeded = UE::FileSystemToolset::Private::TryReadTextFileRange(FullPath, FirstLine, MaximumLines, [StrongResult, Work]() { return (*StrongResult)->IsCanceled() || Work->IsCancellationRequested(); }, TextRead, Error);
		AsyncTask(ENamedThreads::GameThread, [StrongResult, Work, TextRead = MoveTemp(TextRead), Error = MoveTemp(Error), bSucceeded]() mutable
		{
			if ((*StrongResult)->IsCanceled() || Work->IsCancellationRequested())
			{
				UE::FileSystemToolset::Private::SetAsyncError(**StrongResult, TEXT("Text read was canceled."));
			}
			else if (bSucceeded)
			{
				(*StrongResult)->SetValue(TextRead);
			}
			else
			{
				UE::FileSystemToolset::Private::SetAsyncError(**StrongResult, Error);
			}
		});
	});
	return Result;
}

bool UFileSystemToolset::WriteTextFile(const FString& Path, const FString& Contents, bool bOverwrite)
{
	return UE::FileSystemToolset::Private::TryWriteTextFile(Path, Contents, bOverwrite, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

int32 UFileSystemToolset::EditTextByAnchor(const FString& Path, const FString& AnchorText, const FString& NewText, EFileSystemEditMode EditMode)
{
	if (EditMode != EFileSystemEditMode::Replace && EditMode != EFileSystemEditMode::InsertBefore && EditMode != EFileSystemEditMode::InsertAfter)
	{
		UE::FileSystemToolset::Private::RaiseFileSystemError(TEXT("EditMode is invalid."));
		return -1;
	}
	if (AnchorText.IsEmpty())
	{
		UE::FileSystemToolset::Private::RaiseFileSystemError(TEXT("AnchorText must not be empty."));
		return -1;
	}

	FString Contents;
	FFileHelper::EEncodingOptions Encoding;
	if (!UE::FileSystemToolset::Private::TryReadEditableTextFile(Path, Contents, Encoding))
	{
		return -1;
	}
	const TCHAR* LineEnding = UE::FileSystemToolset::Private::DetectLineEnding(Contents);

	int32 FirstIndex = INDEX_NONE;
	FString Anchor = AnchorText;
	int32 Occurrences = UE::FileSystemToolset::Private::CountOccurrences(Contents, Anchor, FirstIndex);
	if (Occurrences == 0 && AnchorText.Contains(TEXT("\n"), ESearchCase::CaseSensitive))
	{
		const FString NormalizedAnchor = UE::FileSystemToolset::Private::ConvertLineEndings(AnchorText, LineEnding);
		if (NormalizedAnchor != AnchorText)
		{
			Anchor = NormalizedAnchor;
			Occurrences = UE::FileSystemToolset::Private::CountOccurrences(Contents, Anchor, FirstIndex);
		}
		if (Occurrences == 0)
		{
			const FString OppositeAnchor = UE::FileSystemToolset::Private::ConvertLineEndings(AnchorText, UE::FileSystemToolset::Private::OppositeLineEnding(LineEnding));
			if (OppositeAnchor != AnchorText && OppositeAnchor != NormalizedAnchor)
			{
				Anchor = OppositeAnchor;
				Occurrences = UE::FileSystemToolset::Private::CountOccurrences(Contents, Anchor, FirstIndex);
			}
		}
	}

	if (Occurrences == 0)
	{
		UE::FileSystemToolset::Private::RaiseFileSystemError(TEXT("AnchorText was not found."));
		return -1;
	}
	// Reject multiple matches because the caller did not select one.
	if (Occurrences > 1)
	{
		UE::FileSystemToolset::Private::RaiseFileSystemError(FString::Printf(TEXT("AnchorText matches %d places. Extend it until it is unique."), Occurrences));
		return -1;
	}

	if (EditMode == EFileSystemEditMode::Replace)
	{
		const FString Updated = Contents.Left(FirstIndex) + UE::FileSystemToolset::Private::ConvertLineEndings(NewText, LineEnding) + Contents.RightChop(FirstIndex + Anchor.Len());
		if (!UE::FileSystemToolset::Private::TryWriteEditedText(Path, Contents, Updated, Encoding))
		{
			return -1;
		}
		return UE::FileSystemToolset::Private::CountLines(Updated);
	}

	const TArray<int32> LineStarts = UE::FileSystemToolset::Private::FindLineStarts(Contents);
	if (EditMode == EFileSystemEditMode::InsertBefore)
	{
		const int32 AnchorLine = UE::FileSystemToolset::Private::LineForOffset(LineStarts, FirstIndex);
		return UE::FileSystemToolset::Private::EditLinesInSnapshot(Path, Contents, Encoding, AnchorLine, AnchorLine, NewText, EditMode);
	}
	const int32 AnchorLine = UE::FileSystemToolset::Private::LineForOffset(LineStarts, FirstIndex + Anchor.Len() - 1);
	return UE::FileSystemToolset::Private::EditLinesInSnapshot(Path, Contents, Encoding, AnchorLine, AnchorLine, NewText, EditMode);
}

int32 UFileSystemToolset::EditTextByLineRange(const FString& Path, int32 FirstLine, int32 LastLine, const FString& NewText, EFileSystemEditMode EditMode)
{
	FString Contents;
	FFileHelper::EEncodingOptions Encoding;
	if (!UE::FileSystemToolset::Private::TryReadEditableTextFile(Path, Contents, Encoding))
	{
		return -1;
	}
	return UE::FileSystemToolset::Private::EditLinesInSnapshot(Path, Contents, Encoding, FirstLine, LastLine, NewText, EditMode);
}

