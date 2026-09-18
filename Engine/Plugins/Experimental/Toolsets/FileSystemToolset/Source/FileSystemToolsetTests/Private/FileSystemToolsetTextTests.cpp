// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "FileSystemToolset.h"
#include "FileSystemToolsetUtils.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"

#if PLATFORM_UNIX || PLATFORM_MAC
#include <sys/stat.h>
#endif

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::FileSystemToolset::Tests::Text
{
	const auto TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter | EAutomationTestFlags::CriticalPriority;

	static bool WaitForAsyncCompletion(FAutomationTestBase& Test, UAsyncFunctionResult* Result)
	{
		if (!Test.TestNotNull(TEXT("Async result"), Result))
		{
			return false;
		}
		const double Deadline = FPlatformTime::Seconds() + 10.0;
		while (!Result->bIsComplete && FPlatformTime::Seconds() < Deadline)
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FPlatformProcess::SleepNoStats(0.001f);
		}
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		return Test.TestTrue(TEXT("Async result completed"), Result->bIsComplete);
	}

	static FFileSystemTextReadResult ReadTextFile(FAutomationTestBase& Test, const FString& Path, int32 FirstLine = 1, int32 MaximumLines = UE::FileSystemToolset::Private::DefaultReadLineCount)
	{
		TStrongObjectPtr<UToolCallAsyncResultFileSystemTextRead> Result(UFileSystemToolset::ReadTextFile(Path, FirstLine, MaximumLines));
		return WaitForAsyncCompletion(Test, Result.Get()) ? Result->Value : FFileSystemTextReadResult();
	}

	static FString ReadTextFileContents(FAutomationTestBase& Test, const FString& Path)
	{
		return ReadTextFile(Test, Path).Contents;
	}
}

BEGIN_DEFINE_SPEC(FFileSystemToolsetTextSpec, "AIAssistant.Toolsets.FileSystemToolset.Text", UE::FileSystemToolset::Tests::Text::TestFlags)
	FString TemporaryDirectory;
END_DEFINE_SPEC(FFileSystemToolsetTextSpec)

void FFileSystemToolsetTextSpec::Define()
{
	BeforeEach([this]()
	{
		TemporaryDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Temp"), FGuid::NewGuid().ToString()));
		TestTrue(TEXT("Temporary directory created"), IFileManager::Get().MakeDirectory(*TemporaryDirectory, true));
	});
	AfterEach([this]()
	{
		IFileManager::Get().DeleteDirectory(*TemporaryDirectory, false, true);
		TemporaryDirectory.Reset();
	});

	Describe(TEXT("ReadTextFile"), [this]()
	{
		It("Writes and reads text files.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Nested"), TEXT("Example.txt"));
			TestTrue(TEXT("File written"), UFileSystemToolset::WriteTextFile(FilePath, TEXT("alpha beta"), false));
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("alpha beta")));
			FString RelativeFilePath = FilePath;
			TestTrue(TEXT("Relative path created"), FPaths::MakePathRelativeTo(RelativeFilePath, *FPaths::ConvertRelativePathToFull(FPaths::ProjectDir())));
			TestEqual(TEXT("Default working directory contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, RelativeFilePath), FString(TEXT("alpha beta")));
		});

		It("Reads a selected line range.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("RangeRead.txt"));
			TestTrue(TEXT("File written"), UFileSystemToolset::WriteTextFile(FilePath, TEXT("one\r\ntwo\r\nthree\r\nfour"), false));
			const FFileSystemTextReadResult Result = UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath, 2, 2);
			TestEqual(TEXT("Contents"), Result.Contents, FString(TEXT("two\r\nthree\r\n")));
			TestEqual(TEXT("First line"), Result.FirstLine, 2);
			TestEqual(TEXT("Last line"), Result.LastLine, 3);
			TestTrue(TEXT("More lines remain"), Result.bTruncated);
		});

		It("Returns an empty range after the final line.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("PastEnd.txt"));
			TestTrue(TEXT("File written"), UFileSystemToolset::WriteTextFile(FilePath, TEXT("one\ntwo\n"), false));
			const FFileSystemTextReadResult Result = UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath, 3, 1);
			TestTrue(TEXT("Contents are empty"), Result.Contents.IsEmpty());
			TestEqual(TEXT("First line"), Result.FirstLine, 0);
			TestEqual(TEXT("Last line"), Result.LastLine, 0);
			TestFalse(TEXT("Result is not truncated"), Result.bTruncated);
		});

		It("Reads across the stream buffer boundary.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("BufferBoundary.txt"));
			const FString Contents = FString::ChrN(UE::FileSystemToolset::Private::FileReadBufferBytes - 1, TEXT('a')) + TEXT("\u00e9\nsecond");
			TestTrue(TEXT("File written"), UFileSystemToolset::WriteTextFile(FilePath, Contents, false));
			const FFileSystemTextReadResult Result = UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath, 1, 2);
			TestEqual(TEXT("Contents"), Result.Contents, Contents);
			TestEqual(TEXT("Last line"), Result.LastLine, 2);
			TestFalse(TEXT("Result is not truncated"), Result.bTruncated);
		});

		It("Decodes only the selected no-BOM line.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("ConsistentEncoding.txt"));
			const TArray<uint8> Bytes = { 'c', 'a', 'f', 0xc3, 0xa9, '\n', 'l', 'e', 'g', 'a', 'c', 'y', 0xe9, '\n' };
			TestTrue(TEXT("File written"), FFileHelper::SaveArrayToFile(Bytes, *FilePath));
			const FFileSystemTextReadResult Result = UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath, 1, 1);
			TestEqual(TEXT("Selected UTF-8 line"), Result.Contents, FString(TEXT("caf\u00e9\n")));
			TestTrue(TEXT("More lines remain"), Result.bTruncated);
		});

		It("Uses the same no-BOM encoding across read ranges.", [this]()
		{
			const FString FilePath = FPaths::Combine(TemporaryDirectory, TEXT("RangeEncoding.txt"));
			const TArray<uint8> Bytes = { 0xe9, '\n', 0xc3, 0xa9, '\n' };
			TestTrue(TEXT("File written"), FFileHelper::SaveArrayToFile(Bytes, *FilePath));
			const FFileSystemTextReadResult Combined = UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath, 1, 2);
			const FFileSystemTextReadResult SecondLine = UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath, 2, 1);
#if PLATFORM_TCHAR_IS_UTF8CHAR
			TestTrue(TEXT("Legacy combined read rejected"), Combined.Contents.IsEmpty());
			TestTrue(TEXT("Legacy range read rejected"), SecondLine.Contents.IsEmpty());
#else
			TestEqual(TEXT("Legacy interpretation retained"), SecondLine.Contents, FString(TEXT("\u00c3\u00a9\n")));
			TestEqual(TEXT("Range matches combined read"), SecondLine.Contents, Combined.Contents.Mid(2));
#endif
		});

		It("Rejects mixed no-BOM encodings within one range.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("MixedEncoding.txt"));
			const TArray<uint8> Bytes = { 'c', 'a', 'f', 0xc3, 0xa9, '\n', 'l', 'e', 'g', 'a', 'c', 'y', 0xe9, '\n' };
			TestTrue(TEXT("File written"), FFileHelper::SaveArrayToFile(Bytes, *FilePath));
			const FFileSystemTextReadResult Result = UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath, 1, 2);
			TestTrue(TEXT("Contents are empty"), Result.Contents.IsEmpty());
			TestEqual(TEXT("First line"), Result.FirstLine, 0);
			TestEqual(TEXT("Last line"), Result.LastLine, 0);
			TestFalse(TEXT("Result is not truncated"), Result.bTruncated);
		});

		It("Clears a range after a later decode failure.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("LateDecodeFailure.txt"));
			const TArray<uint8> Bytes = { 0xef, 0xbb, 0xbf, 'f', 'i', 'r', 's', 't', '\n', 's', 'e', 'c', 'o', 'n', 'd', 0xff, '\n' };
			TestTrue(TEXT("File written"), FFileHelper::SaveArrayToFile(Bytes, *FilePath));
			const FFileSystemTextReadResult Result = UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath, 1, 2);
			TestTrue(TEXT("Contents are empty"), Result.Contents.IsEmpty());
			TestEqual(TEXT("First line"), Result.FirstLine, 0);
			TestEqual(TEXT("Last line"), Result.LastLine, 0);
			TestFalse(TEXT("Result is not truncated"), Result.bTruncated);
		});

		It("Rejects unpaired UTF-16 surrogates.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("InvalidUtf16.txt"));
			const TArray<uint8> Bytes = { 0xff, 0xfe, 0x00, 0xd8 };
			TestTrue(TEXT("File written"), FFileHelper::SaveArrayToFile(Bytes, *FilePath));
			const FFileSystemTextReadResult Result = UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath);
			TestTrue(TEXT("Contents are empty"), Result.Contents.IsEmpty());
			TestEqual(TEXT("First line"), Result.FirstLine, 0);
			TestEqual(TEXT("Last line"), Result.LastLine, 0);
			TestFalse(TEXT("Result is not truncated"), Result.bTruncated);
		});

	#if PLATFORM_TCHAR_IS_UTF8CHAR
		It("Rejects legacy single-byte text on UTF-8 TCHAR platforms.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("LegacySingleByte.txt"));
			const TArray<uint8> OriginalBytes = { 'c', 'a', 'f', 0xe9 };
			TestTrue(TEXT("Legacy single-byte file written"), FFileHelper::SaveArrayToFile(OriginalBytes, *FilePath));
			TestTrue(TEXT("Legacy single-byte file rejected"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath).IsEmpty());
		});
	#endif

		It("Reads a range from little-endian UTF-16 text.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Utf16Range.txt"));
			TestTrue(TEXT("File written"), FFileHelper::SaveStringToFile(TEXT("one\r\ntwo\r\nthree"), *FilePath, FFileHelper::EEncodingOptions::ForceUnicode));
			const FFileSystemTextReadResult Result = UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath, 2, 1);
			TestEqual(TEXT("Contents"), Result.Contents, FString(TEXT("two\r\n")));
			TestEqual(TEXT("First line"), Result.FirstLine, 2);
			TestEqual(TEXT("Last line"), Result.LastLine, 2);
			TestTrue(TEXT("More lines remain"), Result.bTruncated);
		});

		It("Reads a range from big-endian UTF-16 text.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Utf16BigEndianRange.txt"));
			TestTrue(TEXT("File written"), FFileHelper::SaveStringToFile(TEXT("one\ntwo\nthree"), *FilePath, FFileHelper::EEncodingOptions::ForceUnicode));
			TArray<uint8> Bytes;
			TestTrue(TEXT("File loaded"), FFileHelper::LoadFileToArray(Bytes, *FilePath));
			for (int32 ByteIndex = 0; ByteIndex + 1 < Bytes.Num(); ByteIndex += sizeof(UTF16CHAR))
			{
				Swap(Bytes[ByteIndex], Bytes[ByteIndex + 1]);
			}
			TestTrue(TEXT("Big-endian file written"), FFileHelper::SaveArrayToFile(Bytes, *FilePath));
			const FFileSystemTextReadResult Result = UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath, 2, 1);
			TestEqual(TEXT("Contents"), Result.Contents, FString(TEXT("two\n")));
			TestEqual(TEXT("First line"), Result.FirstLine, 2);
			TestEqual(TEXT("Last line"), Result.LastLine, 2);
			TestTrue(TEXT("More lines remain"), Result.bTruncated);
		});

		It("Skips a large unselected line.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("LargeSkippedLine.txt"));
			const FString Contents = FString::ChrN(UE::FileSystemToolset::Private::MaximumTextReadResultBytes + 1, TEXT('x')) + TEXT("\nselected");
			TestTrue(TEXT("File written"), UFileSystemToolset::WriteTextFile(FilePath, Contents, false));
			const FFileSystemTextReadResult Result = UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath, 2, 1);
			TestEqual(TEXT("Contents"), Result.Contents, FString(TEXT("selected")));
			TestEqual(TEXT("First line"), Result.FirstLine, 2);
			TestEqual(TEXT("Last line"), Result.LastLine, 2);
			TestFalse(TEXT("Result is not truncated"), Result.bTruncated);
		});

		It("Limits the default result line count.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("DefaultLineLimit.txt"));
			FString Contents;
			for (int32 LineIndex = 0; LineIndex <= UE::FileSystemToolset::Private::DefaultReadLineCount; ++LineIndex)
			{
				Contents += TEXT("line\n");
			}
			TestTrue(TEXT("File written"), UFileSystemToolset::WriteTextFile(FilePath, Contents, false));
			const FFileSystemTextReadResult Result = UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath);
			TestEqual(TEXT("First line"), Result.FirstLine, 1);
			TestEqual(TEXT("Last line"), Result.LastLine, UE::FileSystemToolset::Private::DefaultReadLineCount);
			TestTrue(TEXT("More lines remain"), Result.bTruncated);
		});

		It("Stops before the UTF-8 result limit splits a line.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("ResultByteLimit.txt"));
			const FString FirstLine = FString::ChrN(UE::FileSystemToolset::Private::MaximumTextReadResultBytes / 2, TEXT('a')) + TEXT("\n");
			const FString SecondLine = FString::ChrN(UE::FileSystemToolset::Private::MaximumTextReadResultBytes / 2, TEXT('b'));
			TestTrue(TEXT("File written"), UFileSystemToolset::WriteTextFile(FilePath, FirstLine + SecondLine, false));
			const FFileSystemTextReadResult Result = UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath, 1, 2);
			TestEqual(TEXT("Contents"), Result.Contents, FirstLine);
			TestEqual(TEXT("Last line"), Result.LastLine, 1);
			TestTrue(TEXT("More text remains"), Result.bTruncated);
		});

		It("Rejects invalid read ranges.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("InvalidReadRange.txt"));
			TestTrue(TEXT("File written"), UFileSystemToolset::WriteTextFile(FilePath, TEXT("line"), false));
			TestTrue(TEXT("Zero first line rejected"), UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath, 0, 1).Contents.IsEmpty());
			TestTrue(TEXT("Zero maximum rejected"), UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath, 1, 0).Contents.IsEmpty());
			TestTrue(TEXT("Maximum above limit rejected"), UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath, 1, UE::FileSystemToolset::Private::MaximumReadLineCount + 1).Contents.IsEmpty());
		});

		It("Rejects a selected line above 1 MiB.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Large.txt"));
			const int32 FileLength = static_cast<int32>(UE::FileSystemToolset::Private::MaximumTextReadResultBytes + 1);
			UFileSystemToolset::WriteTextFile(FilePath, FString::ChrN(FileLength, TEXT('x')), false);
			TestTrue(TEXT("Large file exists"), IFileManager::Get().FileExists(*FilePath));
			TestEqual(TEXT("Large file size"), IFileManager::Get().FileSize(*FilePath), int64(FileLength));
			TestTrue(TEXT("Contents are empty"), UE::FileSystemToolset::Tests::Text::ReadTextFile(*this, FilePath).Contents.IsEmpty());
		});

		It("Rejects an empty text path.", [this]()
		{
			TestTrue(TEXT("Contents are empty"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, TEXT("")).IsEmpty());
		});
	});

	Describe(TEXT("WriteTextFile"), [this]()
	{
		It("Writes new files as UTF-8 without a byte order mark.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Utf8Write.txt"));
			TestTrue(TEXT("File written"), UFileSystemToolset::WriteTextFile(FilePath, TEXT("caf\u00e9"), false));
			TArray<uint8> Bytes;
			TestTrue(TEXT("File read"), FFileHelper::LoadFileToArray(Bytes, *FilePath));
			const TArray<uint8> ExpectedBytes = { 'c', 'a', 'f', 0xc3, 0xa9 };
			TestTrue(TEXT("UTF-8 bytes"), Bytes == ExpectedBytes);
		});

		It("Requires approval before replacing a file.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Overwrite.txt"));
			TestTrue(TEXT("Original file written"), UFileSystemToolset::WriteTextFile(FilePath, TEXT("original"), false));
			TestFalse(TEXT("Replacement rejected"), UFileSystemToolset::WriteTextFile(FilePath, TEXT("rejected"), false));
			TestEqual(TEXT("Original contents preserved"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("original")));
			TestTrue(TEXT("Replacement approved"), UFileSystemToolset::WriteTextFile(FilePath, TEXT("replacement"), true));
			TestEqual(TEXT("Replacement contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("replacement")));
		});

		It("Reports a direct write failure.", [this]()
		{
			TestFalse(TEXT("Empty path rejected"), UFileSystemToolset::WriteTextFile(TEXT(""), TEXT("contents"), false));
		});
	});

	Describe(TEXT("EditTextByAnchor"), [this]()
	{
		It("Replaces the anchor, including part of a line.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Replace.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("alpha beta gamma\n"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("beta"), TEXT("BETA"), EFileSystemEditMode::Replace), 1);
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("alpha BETA gamma\n")));
		});

		It("Deletes the anchor when the text is empty.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("DeleteAnchor.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("alpha beta gamma\n"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("beta "), TEXT(""), EFileSystemEditMode::Replace), 1);
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("alpha gamma\n")));
		});

		It("Matches a multi-line anchor against a file that uses CRLF.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Crlf.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("alpha\r\nbeta\r\ngamma\r\n"), false);
			// The caller writes LF and the file holds CRLF. A verbatim match would find nothing.
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("alpha\nbeta"), TEXT("one\ntwo"), EFileSystemEditMode::Replace), 3);
			TestEqual(TEXT("Untouched lines keep CRLF"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("one\r\ntwo\r\ngamma\r\n")));
		});

		It("Matches a multi-line anchor against a file that uses LF.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Lf.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("alpha\nbeta\ngamma\n"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("alpha\r\nbeta"), TEXT("one\r\ntwo"), EFileSystemEditMode::Replace), 3);
			TestEqual(TEXT("Untouched lines keep LF"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("one\ntwo\ngamma\n")));
		});

		It("Matches an exact anchor with mixed line endings.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("MixedAnchor.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("alpha\r\nbeta\ngamma\r\n"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("alpha\r\nbeta\ngamma"), TEXT("updated"), EFileSystemEditMode::Replace), 1);
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("updated\r\n")));
		});

		It("Inserts above the line holding the anchor.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Above.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("alpha\nbeta\ngamma\n"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("beta"), TEXT("inserted"), EFileSystemEditMode::InsertBefore), 4);
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("alpha\ninserted\nbeta\ngamma\n")));
		});

		It("Inserts below the line holding the anchor.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Below.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("alpha\nbeta\ngamma\n"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("beta"), TEXT("inserted"), EFileSystemEditMode::InsertAfter), 4);
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("alpha\nbeta\ninserted\ngamma\n")));
		});

		It("Inserts below an anchor that spans several lines.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Spanning.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("alpha\nbeta\ngamma\n"), false);
			// The anchor ends on the beta line, so the text lands after beta rather than after alpha.
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("alpha\nbeta"), TEXT("inserted"), EFileSystemEditMode::InsertAfter), 4);
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("alpha\nbeta\ninserted\ngamma\n")));
		});

		It("Inserts below the last line.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Last.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("alpha\nbeta\n"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("beta"), TEXT("gamma"), EFileSystemEditMode::InsertAfter), 3);
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("alpha\nbeta\ngamma\n")));
		});

		It("Inserts below a last line without an ending.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("InsertAfterWithoutEnding.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("one\ntwo"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("two"), TEXT("three"), EFileSystemEditMode::InsertAfter), 3);
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("one\ntwo\nthree")));
		});

		It("Rejects a repeated anchor in every mode.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Ambiguous.txt"));
			const FString Original = TEXT("beta\nalpha\nbeta\n");
			UFileSystemToolset::WriteTextFile(FilePath, Original, false);
			// Direct C++ calls return -1 because RaiseScriptError has no script stack frame.
			TestEqual(TEXT("Replace rejected"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("beta"), TEXT("x"), EFileSystemEditMode::Replace), -1);
			TestEqual(TEXT("InsertBefore rejected"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("beta"), TEXT("x"), EFileSystemEditMode::InsertBefore), -1);
			TestEqual(TEXT("InsertAfter rejected"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("beta"), TEXT("x"), EFileSystemEditMode::InsertAfter), -1);
			TestEqual(TEXT("File untouched"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), Original);
		});

		It("Rejects overlapping anchor matches.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Overlapping.txt"));
			const FString Original = TEXT("aaa");
			UFileSystemToolset::WriteTextFile(FilePath, Original, false);
			TestEqual(TEXT("Overlapping anchor rejected"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("aa"), TEXT("x"), EFileSystemEditMode::Replace), -1);
			TestEqual(TEXT("File untouched"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), Original);
		});

		It("Rejects an anchor that is absent or empty.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Absent.txt"));
			const FString Original = TEXT("alpha\nbeta\n");
			UFileSystemToolset::WriteTextFile(FilePath, Original, false);
			TestEqual(TEXT("Absent anchor"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("delta"), TEXT("x"), EFileSystemEditMode::InsertAfter), -1);
			TestEqual(TEXT("Empty anchor"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT(""), TEXT("x"), EFileSystemEditMode::InsertAfter), -1);
			TestEqual(TEXT("File untouched"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), Original);
		});

		It("Rejects an invalid edit mode.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("InvalidMode.txt"));
			const FString Original = TEXT("alpha beta\n");
			TestTrue(TEXT("File written"), UFileSystemToolset::WriteTextFile(FilePath, Original, false));
			TestEqual(TEXT("Invalid mode rejected"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("beta"), TEXT("BETA"), static_cast<EFileSystemEditMode>(255)), -1);
			TestEqual(TEXT("File unchanged"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), Original);
		});

		It("Refuses to edit a file that does not exist.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Absent"), TEXT("NoSuchFile.txt"));
			TestEqual(TEXT("Edit refused"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("anchor"), TEXT("x"), EFileSystemEditMode::Replace), -1);
			TestFalse(TEXT("Nothing was created"), IFileManager::Get().FileExists(*FilePath));
		});

		It("Refuses an edit result above 1 MiB.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("LargeResult.txt"));
			TestTrue(TEXT("Original file written"), UFileSystemToolset::WriteTextFile(FilePath, TEXT("anchor"), false));
			TestEqual(TEXT("Edit refused"), UFileSystemToolset::EditTextByAnchor(FilePath, TEXT("anchor"), FString::ChrN(UE::FileSystemToolset::Private::MaximumEditableTextFileBytes + 1, TEXT('x')), EFileSystemEditMode::Replace), -1);
			TestEqual(TEXT("Original contents preserved"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("anchor")));
		});
	});

	Describe(TEXT("EditTextByLineRange"), [this]()
	{
		It("Replaces a range of lines.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Lines.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("one\ntwo\nthree\nfour\n"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByLineRange(FilePath, 2, 3, TEXT("TWO\nTHREE\nEXTRA"), EFileSystemEditMode::Replace), 5);
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("one\nTWO\nTHREE\nEXTRA\nfour\n")));
		});

		It("Inserts before a line range.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Insert.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("one\ntwo\n"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByLineRange(FilePath, 2, 2, TEXT("inserted"), EFileSystemEditMode::InsertBefore), 3);
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("one\ninserted\ntwo\n")));
		});

		It("Inserts after the last line.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Append.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("one\ntwo\n"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByLineRange(FilePath, 2, 2, TEXT("three"), EFileSystemEditMode::InsertAfter), 3);
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("one\ntwo\nthree\n")));
		});

		It("Appends after a last line without an ending.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("AppendWithoutEnding.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("one\ntwo"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByLineRange(FilePath, 2, 2, TEXT("three"), EFileSystemEditMode::InsertAfter), 3);
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("one\ntwo\nthree")));
		});

		It("Deletes a range when the text is empty.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("DeleteRange.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("one\ntwo\nthree\n"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByLineRange(FilePath, 2, 2, TEXT(""), EFileSystemEditMode::Replace), 2);
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("one\nthree\n")));
		});

		It("Reports zero lines after successfully emptying a file.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Empty.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("one"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByLineRange(FilePath, 1, 1, TEXT(""), EFileSystemEditMode::Replace), 0);
			TestTrue(TEXT("File is empty"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath).IsEmpty());
		});

		It("Rejects an edit that does not change the file.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Unchanged.txt"));
			TestTrue(TEXT("File written"), FFileHelper::SaveStringToFile(TEXT("one\ntwo\n"), *FilePath));
			TestEqual(TEXT("Edit rejected"), UFileSystemToolset::EditTextByLineRange(FilePath, 2, 2, TEXT("two"), EFileSystemEditMode::Replace), -1);
			TestEqual(TEXT("Contents unchanged"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("one\ntwo\n")));
		});

	#if PLATFORM_UNIX || PLATFORM_MAC
		It("Preserves file permissions while editing.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Permissions.txt"));
			TestTrue(TEXT("File written"), FFileHelper::SaveStringToFile(TEXT("one\ntwo\n"), *FilePath));
			TestEqual(TEXT("Permissions set"), chmod(TCHAR_TO_UTF8(*FilePath), 0640), 0);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByLineRange(FilePath, 2, 2, TEXT("changed"), EFileSystemEditMode::Replace), 2);
			struct stat FileInfo;
			TestEqual(TEXT("File status read"), stat(TCHAR_TO_UTF8(*FilePath), &FileInfo), 0);
			TestEqual(TEXT("Permissions preserved"), FileInfo.st_mode & 07777, static_cast<mode_t>(0640));
		});
	#endif

		It("Preserves UTF-8 without a byte order mark while editing.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Utf8.txt"));
			TestTrue(TEXT("UTF-8 file written"), FFileHelper::SaveStringToFile(TEXT("caf\u00e9\nsecond\n"), *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByLineRange(FilePath, 2, 2, TEXT("changed"), EFileSystemEditMode::Replace), 2);
			TArray<uint8> Bytes;
			TestTrue(TEXT("Edited bytes read"), FFileHelper::LoadFileToArray(Bytes, *FilePath));
			TestTrue(TEXT("No UTF-16 byte order mark"), Bytes.Num() < 2 || Bytes[0] != 0xff || Bytes[1] != 0xfe);
			TestTrue(TEXT("No UTF-8 byte order mark"), Bytes.Num() < 3 || Bytes[0] != 0xef || Bytes[1] != 0xbb || Bytes[2] != 0xbf);
		});

		It("Preserves an empty UTF-8 byte order mark while editing.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("EmptyUtf8Bom.txt"));
			TestTrue(TEXT("UTF-8 file written"), FFileHelper::SaveStringToFile(TEXT("x"), *FilePath, FFileHelper::EEncodingOptions::ForceUTF8));
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByLineRange(FilePath, 1, 1, TEXT(""), EFileSystemEditMode::Replace), 0);
			TArray<uint8> Bytes;
			TestTrue(TEXT("Edited bytes read"), FFileHelper::LoadFileToArray(Bytes, *FilePath));
			const TArray<uint8> ExpectedBytes = { 0xef, 0xbb, 0xbf };
			TestTrue(TEXT("UTF-8 byte order mark preserved"), Bytes == ExpectedBytes);
		});

		It("Preserves an empty UTF-16 byte order mark while editing.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("EmptyUtf16Bom.txt"));
			TestTrue(TEXT("UTF-16 file written"), FFileHelper::SaveStringToFile(TEXT("x"), *FilePath, FFileHelper::EEncodingOptions::ForceUnicode));
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByLineRange(FilePath, 1, 1, TEXT(""), EFileSystemEditMode::Replace), 0);
			TArray<uint8> Bytes;
			TestTrue(TEXT("Edited bytes read"), FFileHelper::LoadFileToArray(Bytes, *FilePath));
			const TArray<uint8> ExpectedBytes = { 0xff, 0xfe };
			TestTrue(TEXT("UTF-16 byte order mark preserved"), Bytes == ExpectedBytes);
		});

		It("Rejects invalid UTF-8 with a byte order mark while editing.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("InvalidUtf8Bom.txt"));
			const TArray<uint8> OriginalBytes = { 0xef, 0xbb, 0xbf, 'x', 0xff };
			TestTrue(TEXT("Invalid UTF-8 file written"), FFileHelper::SaveArrayToFile(OriginalBytes, *FilePath));
			TestEqual(TEXT("Edit rejected"), UFileSystemToolset::EditTextByLineRange(FilePath, 1, 1, TEXT("changed"), EFileSystemEditMode::Replace), -1);
			TArray<uint8> Bytes;
			TestTrue(TEXT("Original bytes read"), FFileHelper::LoadFileToArray(Bytes, *FilePath));
			TestTrue(TEXT("Original bytes preserved"), Bytes == OriginalBytes);
		});

		It("Rejects incomplete UTF-16 while editing.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("IncompleteUtf16.txt"));
			const TArray<uint8> OriginalBytes = { 0xff, 0xfe, 'x' };
			TestTrue(TEXT("Incomplete UTF-16 file written"), FFileHelper::SaveArrayToFile(OriginalBytes, *FilePath));
			TestEqual(TEXT("Edit rejected"), UFileSystemToolset::EditTextByLineRange(FilePath, 1, 1, TEXT("changed"), EFileSystemEditMode::Replace), -1);
			TArray<uint8> Bytes;
			TestTrue(TEXT("Original bytes read"), FFileHelper::LoadFileToArray(Bytes, *FilePath));
			TestTrue(TEXT("Original bytes preserved"), Bytes == OriginalBytes);
		});

	#if !PLATFORM_TCHAR_IS_UTF8CHAR
		It("Preserves legacy single-byte text while editing.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("LegacySingleByte.txt"));
			const TArray<uint8> OriginalBytes = { 'c', 'a', 'f', 0xe9, '\n', 's', 'e', 'c', 'o', 'n', 'd', '\n' };
			TestTrue(TEXT("Legacy single-byte file written"), FFileHelper::SaveArrayToFile(OriginalBytes, *FilePath));
			TestEqual(TEXT("Legacy single-byte contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("caf\u00e9\nsecond\n")));
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByLineRange(FilePath, 2, 2, TEXT("changed"), EFileSystemEditMode::Replace), 2);
			TArray<uint8> EditedBytes;
			TestTrue(TEXT("Edited bytes read"), FFileHelper::LoadFileToArray(EditedBytes, *FilePath));
			const TArray<uint8> ExpectedBytes = { 'c', 'a', 'f', 0xe9, '\n', 'c', 'h', 'a', 'n', 'g', 'e', 'd', '\n' };
			TestTrue(TEXT("Legacy single-byte bytes preserved"), EditedBytes == ExpectedBytes);
		});
	#endif

		It("Keeps a file without a trailing line ending from gaining one.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("NoTrailing.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("one\ntwo"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByLineRange(FilePath, 2, 2, TEXT("TWO"), EFileSystemEditMode::Replace), 2);
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("one\nTWO")));
		});

		It("Writes replacement lines with the ending the file already uses.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("CrlfLines.txt"));
			UFileSystemToolset::WriteTextFile(FilePath, TEXT("one\r\ntwo\r\nthree\r\n"), false);
			TestEqual(TEXT("Line count"), UFileSystemToolset::EditTextByLineRange(FilePath, 2, 2, TEXT("TWO\nTWOB"), EFileSystemEditMode::Replace), 4);
			TestEqual(TEXT("Contents"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), FString(TEXT("one\r\nTWO\r\nTWOB\r\nthree\r\n")));
		});

		It("Rejects a line range outside the file.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Range.txt"));
			const FString Original = TEXT("one\ntwo\n");
			UFileSystemToolset::WriteTextFile(FilePath, Original, false);
			TestEqual(TEXT("Rejected start"), UFileSystemToolset::EditTextByLineRange(FilePath, 4, 4, TEXT("x"), EFileSystemEditMode::Replace), -1);
			TestEqual(TEXT("Rejected end"), UFileSystemToolset::EditTextByLineRange(FilePath, 1, 5, TEXT("x"), EFileSystemEditMode::Replace), -1);
			TestEqual(TEXT("File untouched"), UE::FileSystemToolset::Tests::Text::ReadTextFileContents(*this, FilePath), Original);
		});

		It("Refuses to edit a file that does not exist.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("Absent"), TEXT("NoSuchFile.txt"));
			TestEqual(TEXT("Edit refused"), UFileSystemToolset::EditTextByLineRange(FilePath, 1, 1, TEXT("text"), EFileSystemEditMode::InsertBefore), -1);
			TestFalse(TEXT("Nothing was created"), IFileManager::Get().FileExists(*FilePath));
		});

		It("Refuses to edit a file above 1 MiB rather than truncating it.", [this]()
		{
			const FString FilePath = FPaths::Combine(*TemporaryDirectory, TEXT("TooLarge.txt"));
			const int32 OriginalLength = static_cast<int32>(UE::FileSystemToolset::Private::MaximumEditableTextFileBytes + 1);
			UFileSystemToolset::WriteTextFile(FilePath, FString::ChrN(OriginalLength, TEXT('x')), false);
			// A failed read must not truncate the file.
			TestEqual(TEXT("Refused"), UFileSystemToolset::EditTextByLineRange(FilePath, 1, 1, TEXT("tiny"), EFileSystemEditMode::InsertBefore), -1);
			TestEqual(TEXT("File left intact"), IFileManager::Get().FileSize(*FilePath), int64(OriginalLength));
		});

	});
}

#endif
