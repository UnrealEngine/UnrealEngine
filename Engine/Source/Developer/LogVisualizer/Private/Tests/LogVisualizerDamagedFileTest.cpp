// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LogVisualizerStore.h"

#if WITH_DEV_AUTOMATION_TESTS && UE_DEBUG_VISUALIZER_TOOL_ENABLED && UE_DEBUG_RECORDING_ENABLED

#include "Containers/StringConv.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "VisualLogger/VisualLoggerTypes.h"

namespace UE::LogVisualizer::Tests::DamagedFile
{
	const TCHAR* const OwnerPlaceholder = TEXT("DamagedFileTestOwnerPlaceholder");
	const TCHAR* const CategoryPlaceholder = TEXT("DamagedFileTestCategoryPlaceholder");

	// One frame with one entry whose owner name and log line category are the placeholders.
	TArray<uint8> SaveOneEntry()
	{
		FVisualLogEntry Entry;
		Entry.TimeStamp = 1.0;
		Entry.AddText(TEXT("line"), FName(CategoryPlaceholder), ELogVerbosity::Log);
		TArray<FVisualLogDevice::FVisualLogEntryItem> Items;
		Items.Emplace(FName(OwnerPlaceholder), FName(TEXT("DamagedFileTestDisplay")), FName(TEXT("DamagedFileTestClass")), Entry);

		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes, /*bIsPersistent*/ true);
		FVisualLoggerHelpers::Serialize(Writer, Items);
		return Bytes;
	}

	/**
	 * Bytes with the ANSI string Placeholder (length field, characters and terminator) replaced by a length field of SavedLength followed by Chars.
	 * @return Empty when Placeholder is not saved in Bytes as an ANSI string.
	 */
	TArray<uint8> ReplaceString(const TArray<uint8>& Bytes, const TCHAR* Placeholder, const int32 SavedLength, TConstArrayView<uint8> Chars)
	{
		constexpr int32 LengthBytes = static_cast<int32>(sizeof(int32));
		const FTCHARToUTF8 Ansi(Placeholder);
		const int32 PlaceholderBytes = Ansi.Length() + 1;
		for (int32 Index = LengthBytes; Index + PlaceholderBytes <= Bytes.Num(); ++Index)
		{
			int32 Length = 0;
			FMemory::Memcpy(&Length, Bytes.GetData() + Index - LengthBytes, LengthBytes);
			if (Length == PlaceholderBytes && FMemory::Memcmp(Bytes.GetData() + Index, Ansi.Get(), PlaceholderBytes) == 0)
			{
				TArray<uint8> Result(Bytes.GetData(), Index - LengthBytes);
				Result.Append(reinterpret_cast<const uint8*>(&SavedLength), LengthBytes);
				Result.Append(Chars.GetData(), Chars.Num());
				Result.Append(Bytes.GetData() + Index + PlaceholderBytes, Bytes.Num() - Index - PlaceholderBytes);
				return Result;
			}
		}
		return TArray<uint8>();
	}

	// A terminated ANSI string one character too long for an FName.
	TArray<uint8> TooLongForName()
	{
		TArray<uint8> Chars;
		Chars.Init('a', NAME_SIZE);
		Chars.Add(0);
		return Chars;
	}

	TArray<FVisualLogDevice::FVisualLogEntryItem> LoadFromMemory(const TArray<uint8>& Bytes, bool& bOutError)
	{
		TArray<FVisualLogDevice::FVisualLogEntryItem> Items;
		FMemoryReader Reader(Bytes, /*bIsPersistent*/ true);
		FVisualLoggerHelpers::Serialize(Reader, Items);
		bOutError = Reader.IsError();
		return Items;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLogVisualizerDamagedFileTest, "System.AI.VisualLogger.LoadDamagedFile"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLogVisualizerDamagedFileTest::RunTest(const FString& Parameters)
{
	using namespace UE::LogVisualizer::Tests::DamagedFile;

	const TArray<uint8> Whole = SaveOneEntry();
	{
		bool bError = true;
		const TArray<FVisualLogDevice::FVisualLogEntryItem> Items = LoadFromMemory(Whole, bError);
		TestFalse(TEXT("the undamaged frame reads cleanly"), bError);
		if (!TestEqual(TEXT("the undamaged frame holds its entry"), Items.Num(), 1))
		{
			return false;
		}
		TestEqual(TEXT("owner name read back"), Items[0].OwnerName, FName(OwnerPlaceholder));
		if (TestEqual(TEXT("log line read back"), Items[0].Entry.LogLines.Num(), 1))
		{
			TestEqual(TEXT("category read back"), Items[0].Entry.LogLines[0].Category, FName(CategoryPlaceholder));
		}
	}

	const TArray<uint8> LongName = TooLongForName();
	const struct
	{
		const TCHAR* What;
		const TCHAR* Placeholder;
	} NameCases[] = {
		{ TEXT("owner name (FVisualLoggerHelpers::Serialize)"), OwnerPlaceholder },
		{ TEXT("log line category (the entry's name cache)"), CategoryPlaceholder },
	};
	for (const auto& Case : NameCases)
	{
		const TArray<uint8> Damaged = ReplaceString(Whole, Case.Placeholder, LongName.Num(), LongName);
		if (!TestFalse(*FString::Printf(TEXT("%s placeholder found"), Case.What), Damaged.IsEmpty()))
		{
			continue;
		}
		bool bError = false;
		const TArray<FVisualLogDevice::FVisualLogEntryItem> Items = LoadFromMemory(Damaged, bError);
		TestTrue(*FString::Printf(TEXT("a %s too long for an FName is an archive error"), Case.What), bError);
		TestEqual(*FString::Printf(TEXT("a %s too long for an FName drops the frame"), Case.What), Items.Num(), 0);
	}

	// a length far past the end of the file, from the repro of a damaged file
	const TArray<uint8> StaleLength = ReplaceString(Whole, OwnerPlaceholder, 1702130752, TConstArrayView<uint8>());
	if (!TestFalse(TEXT("owner placeholder found for the stale length"), StaleLength.IsEmpty()))
	{
		return false;
	}
	const FString Directory = FPaths::AutomationTransientDir() / TEXT("LogVisualizerDamagedFile");
	const FString Path = Directory / TEXT("stalelength.bvlog");
	IFileManager::Get().MakeDirectory(*Directory, /*Tree*/ true);
	if (!TestTrue(TEXT("damaged file written"), FFileHelper::SaveArrayToFile(StaleLength, *Path)))
	{
		return false;
	}
	// the file size bounds the string read, which refuses the length instead of allocating it
	AddExpectedError(TEXT("String is too large"), EAutomationExpectedErrorFlags::Contains, 1);
	const TValueOrError<UE::LogVisualizer::Private::FLogVisualizerLoadOutcome, FString> Outcome
		= UE::LogVisualizer::Private::FLogVisualizerStore::Get().LoadFromFile(Path);
	TestTrue(TEXT("a first frame cut short by the stale length holds no entries")
		, Outcome.HasError() && Outcome.GetError().Contains(TEXT("holds no entries")));
	IFileManager::Get().DeleteDirectory(*Directory, /*RequireExists*/ false, /*Tree*/ true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && UE_DEBUG_VISUALIZER_TOOL_ENABLED && UE_DEBUG_RECORDING_ENABLED
