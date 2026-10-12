// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CQTest.h"

#include "Containers/StringConv.h"
#include "Encoder/TmvMediaEncoderOptions.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "StructUtils/InstancedStruct.h"
#include "Transcoder/TmvMediaTranscodeJob.h"
#include "Transcoder/TmvMediaTranscodeList.h"
#include "Transcoder/TmvMediaTranscodeSerialization.h"
#include "UObject/Package.h"
#include "Utils/TmvMediaSerializationUtils.h"

namespace UE::TmvMedia::Tests
{
	struct FTextEncoding
	{
		const TCHAR* Name;
		/** 1: UTF-8, 2: UTF-16. */
		int32 CodeUnitSize;
		bool bBigEndian;
		bool bByteOrderMark;
	};

	static const FTextEncoding TextEncodings[] =
	{
		{ TEXT("UTF-8"), 1, false, false },
		{ TEXT("UTF-8 with BOM"), 1, false, true },
		{ TEXT("UTF-16LE"), 2, false, false },
		{ TEXT("UTF-16LE with BOM"), 2, false, true },
		{ TEXT("UTF-16BE with BOM"), 2, true, true },
	};

	/** Non-ASCII, with a character outside the Basic Multilingual Plane, to check the decoding and not only the detection. */
	static const TCHAR* const NonAsciiName = TEXT("Pr\u00FCfung_\U0001F3AC");

	static TArray<uint8> EncodeText(const FString& InText, const FTextEncoding& InEncoding)
	{
		// U+FEFF at the start of the text encodes as the byte order mark of every encoding.
		const FString Text = InEncoding.bByteOrderMark ? FString(TEXT("\uFEFF")) + InText : InText;

		TArray<uint8> Bytes;
		if (InEncoding.CodeUnitSize == 1)
		{
			const auto Utf8 = StringCast<UTF8CHAR>(*Text, Text.Len());
			Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
			return Bytes;
		}

		const auto Utf16 = StringCast<UTF16CHAR>(*Text, Text.Len());
		for (int32 Index = 0; Index < Utf16.Length(); ++Index)
		{
			const uint16 CodeUnit = Utf16.Get()[Index];
			const uint8 HighByte = static_cast<uint8>(CodeUnit >> 8);
			const uint8 LowByte = static_cast<uint8>(CodeUnit);
			Bytes.Add(InEncoding.bBigEndian ? HighByte : LowByte);
			Bytes.Add(InEncoding.bBigEndian ? LowByte : HighByte);
		}
		return Bytes;
	}

	static FString Utf8Text(const TArray<uint8>& InBytes)
	{
		return FString::ConstructFromPtrSize(reinterpret_cast<const UTF8CHAR*>(InBytes.GetData()), InBytes.Num());
	}

	static FString TCHARText(const TArray<uint8>& InBytes)
	{
		return FString::ConstructFromPtrSize(reinterpret_cast<const TCHAR*>(InBytes.GetData()), InBytes.Num() / sizeof(TCHAR));
	}

	static TArray<uint8> SerializeJobSettings(const FString& InOutputBaseName = NonAsciiName)
	{
		FTmvMediaTranscodeJobSettings Settings;
		Settings.OutputBaseName = InOutputBaseName;
		TInstancedStruct<FTmvMediaEncoderOptions> EncoderOptions;
		EncoderOptions.InitializeAsScriptStruct(FTmvMediaEncoderOptions::StaticStruct());

		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		if (!TranscodeSerialization::SerializeTranscodeJobSettingsToJson(Writer, &Settings, EncoderOptions))
		{
			Bytes.Reset();
		}
		return Bytes;
	}

	static bool LoadsJobSettings(const TArray<uint8>& InBytes, FString& OutOutputBaseName)
	{
		FMemoryReader Reader(InBytes);
		FTmvMediaTranscodeJobSettings LoadedSettings;
		TInstancedStruct<FTmvMediaEncoderOptions> LoadedEncoderOptions;
		if (!TranscodeSerialization::DeserializeTranscodeJobSettingsFromJson(Reader, &LoadedSettings, LoadedEncoderOptions)
			|| LoadedEncoderOptions.GetScriptStruct() != FTmvMediaEncoderOptions::StaticStruct())
		{
			return false;
		}
		OutOutputBaseName = LoadedSettings.OutputBaseName;
		return true;
	}
}

TEST_CLASS(FTmvMediaTranscodeSerializationTests, "System.Plugins.TmvMedia.TranscodeSerialization")
{
	TEST_METHOD(JobSettingsAreSavedAsUtf8AndLoadInEveryTextEncoding)
	{
		using namespace UE::TmvMedia::Tests;

		const TArray<uint8> WrittenBytes = SerializeJobSettings();
		ASSERT_THAT(IsTrue(WrittenBytes.Num() > 0));
		ASSERT_THAT(IsTrue(WrittenBytes[0] == '{', TEXT("Saved as UTF-8 with no byte order mark")));
		ASSERT_THAT(IsFalse(WrittenBytes.Contains(0), TEXT("Saved as UTF-8")));

		FString OutputBaseName;
		ASSERT_THAT(IsTrue(LoadsJobSettings(WrittenBytes, OutputBaseName), TEXT("As saved")));
		ASSERT_THAT(AreEqual(FString(NonAsciiName), OutputBaseName, TEXT("As saved")));

		const FString Text = Utf8Text(WrittenBytes);
		for (const FTextEncoding& Encoding : TextEncodings)
		{
			ASSERT_THAT(IsTrue(LoadsJobSettings(EncodeText(Text, Encoding), OutputBaseName), Encoding.Name));
			ASSERT_THAT(AreEqual(FString(NonAsciiName), OutputBaseName, Encoding.Name));
		}
	}

	TEST_METHOD(LongTextKeepsItsSupplementaryCharacters)
	{
		using namespace UE::TmvMedia::Tests;

		// The json writer outputs long strings in runs of 2048 characters; this surrogate pair straddles the first boundary.
		const FString LongName = FString::ChrN(2047, TEXT('a')) + TEXT("\U0001F3AC");

		FString OutputBaseName;
		ASSERT_THAT(IsTrue(LoadsJobSettings(SerializeJobSettings(LongName), OutputBaseName)));
		ASSERT_THAT(AreEqual(LongName, OutputBaseName));
	}

	TEST_METHOD(TranscodeListIsSavedAsUtf8AndLoadsInEveryTextEncoding)
	{
		using namespace UE::TmvMedia::Tests;
		using namespace UE::TmvMedia::TranscodeSerialization;

		UTmvMediaTranscodeList* List = NewObject<UTmvMediaTranscodeList>(GetTransientPackage());
		List->InsertItemAt(0);
		List->GetItemMutable(0)->Name = NonAsciiName;

		TArray<uint8> WrittenBytes;
		FMemoryWriter Writer(WrittenBytes);
		ASSERT_THAT(IsTrue(SerializeTranscodeListToJson(Writer, *List)));
		ASSERT_THAT(IsFalse(WrittenBytes.Contains(0), TEXT("Saved as UTF-8")));

		const FString Text = Utf8Text(WrittenBytes);
		for (const FTextEncoding& Encoding : TextEncodings)
		{
			const TArray<uint8> Bytes = EncodeText(Text, Encoding);
			FMemoryReader Reader(Bytes);
			UTmvMediaTranscodeList* LoadedList = NewObject<UTmvMediaTranscodeList>(GetTransientPackage());
			ASSERT_THAT(IsTrue(DeserializeTranscodeListFromJson(Reader, *LoadedList), Encoding.Name));
			ASSERT_THAT(AreEqual(1, LoadedList->GetNumItems(), Encoding.Name));
			ASSERT_THAT(AreEqual(FString(NonAsciiName), LoadedList->GetItem(0).Name, Encoding.Name));
		}
	}

	TEST_METHOD(PastedItemsStillLoad)
	{
		using namespace UE::TmvMedia::Tests;
		using namespace UE::TmvMedia::TranscodeSerialization;

		FTmvMediaTranscodeListItem Item;
		Item.Name = NonAsciiName;
		Item.EncoderOptions.InitializeAsScriptStruct(FTmvMediaEncoderOptions::StaticStruct());

		TArray<uint8> WrittenBytes;
		FMemoryWriter Writer(WrittenBytes);
		ASSERT_THAT(IsTrue(SerializeTranscodeListItemsToJson(Writer, { Item })));

		// The TMV Transcoder panel copies and pastes the items as the string's TCHARs.
		const FString PastedText = TCHARText(WrittenBytes);
		FMemoryReaderView Reader(UE::TmvMedia::SerializationUtils::ValueToConstBytesView(PastedText));
		TArray<FTmvMediaTranscodeListItem> LoadedItems;
		ASSERT_THAT(IsTrue(DeserializeTranscodeListItemsFromJson(Reader, LoadedItems)));
		ASSERT_THAT(AreEqual(1, LoadedItems.Num()));
		ASSERT_THAT(AreEqual(FString(NonAsciiName), LoadedItems[0].Name));
	}

	TEST_METHOD(TextThatIsNotJsonFails)
	{
		using namespace UE::TmvMedia::Tests;
		using namespace UE::TmvMedia::TranscodeSerialization;

		TestRunner->AddExpectedErrorPlain(TEXT("Couldn't parse json data."), EAutomationExpectedErrorFlags::Contains, 2);

		const TArray<uint8> Utf16Bytes = EncodeText(TEXT("not json"), TextEncodings[2]);
		FMemoryReader Utf16Reader(Utf16Bytes);
		FTmvMediaTranscodeJobSettings LoadedSettings;
		TInstancedStruct<FTmvMediaEncoderOptions> LoadedEncoderOptions;
		ASSERT_THAT(IsFalse(DeserializeTranscodeJobSettingsFromJson(Utf16Reader, &LoadedSettings, LoadedEncoderOptions)));

		TArray<uint8> EmptyBytes;
		FMemoryReader EmptyReader(EmptyBytes);
		ASSERT_THAT(IsFalse(DeserializeTranscodeJobSettingsFromJson(EmptyReader, &LoadedSettings, LoadedEncoderOptions)));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
