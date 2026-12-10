// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestNetSerializerFixture.h"
#include "Iris/Serialization/NetBitStreamUtil.h"
#include "Iris/Serialization/NetErrorContext.h"
#include "Iris/Serialization/StringNetSerializers.h"
#include "Containers/StringConv.h"

namespace UE::Net::Private
{

static FTestMessage& PrintStringNetSerializerConfig(FTestMessage& Message, const FNetSerializerConfig& InConfig)
{
	return Message;
}

class FTestStringNetSerializer : public TTestNetSerializerFixture<PrintStringNetSerializerConfig, FString>
{
public:
	FTestStringNetSerializer() : Super(UE_NET_GET_SERIALIZER(FStringNetSerializer)) {}

	void TestValidate();
	void TestQuantize();
	void TestIsEqual();
	void TestSerialize();
	void TestCloneDynamicState();

	void TestIllFormedStringIsEqual();
	void TestIllFormedStringSerialize();

	void TestASCIIStringUsesSevenBitsPerCharacter();
	void TestNonASCIIStringIsSerializedAsWholeBytes();
	void TestAllASCIICharactersRoundTrip();
	void TestDeserializeRejectsTooLargeByteCount();

protected:
	typedef TTestNetSerializerFixture<PrintStringNetSerializerConfig, FString> Super;

	virtual void SetUp() override;

	// Set of valid strings
	static const char* UTF8Strings[];
	static const SIZE_T UTF8StringCount;
	// Valid and invalid strings. These are the ones to be tested.
	static TArray<FString> WellFormedTestStrings;
	static TArray<FString> IllFormedTestStrings;

	// Serializer
	static FStringNetSerializerConfig SerializerConfig;
};

// These are
const char* FTestStringNetSerializer::UTF8Strings[] = 
{
	// Empty string
	"",
	// Pure ASCII string
	"Just a regular ASCII string",
	// Smiling face with open mouth and tightly-closed eyes, four of circles, euro, copyright
	"\xf0\x9f\x98\x86\xf0\x9f\x80\x9c\xe2\x82\xac\xc2\xa9",
	// A long string consisting of 5000 characters. This is the last valid string to test.
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"
	"0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789",
};

const SIZE_T FTestStringNetSerializer::UTF8StringCount = sizeof(UTF8Strings)/sizeof(UTF8Strings[0]);

TArray<FString> FTestStringNetSerializer::WellFormedTestStrings;
TArray<FString> FTestStringNetSerializer::IllFormedTestStrings;

FStringNetSerializerConfig FTestStringNetSerializer::SerializerConfig;

UE_NET_TEST_FIXTURE(FTestStringNetSerializer, TestValidate)
{
	TestValidate();
}

UE_NET_TEST_FIXTURE(FTestStringNetSerializer, TestQuantize)
{
	TestQuantize();
}

UE_NET_TEST_FIXTURE(FTestStringNetSerializer, TestIsEqual)
{
	TestIsEqual();
}

UE_NET_TEST_FIXTURE(FTestStringNetSerializer, TestSerialize)
{
	TestSerialize();
}

UE_NET_TEST_FIXTURE(FTestStringNetSerializer, TestCloneDynamicState)
{
	TestCloneDynamicState();
}

UE_NET_TEST_FIXTURE(FTestStringNetSerializer, TestIllFormedStringIsEqual)
{
	TestIllFormedStringIsEqual();
}

UE_NET_TEST_FIXTURE(FTestStringNetSerializer, TestIllFormedStringSerialize)
{
	TestIllFormedStringSerialize();
}

UE_NET_TEST_FIXTURE(FTestStringNetSerializer, TestASCIIStringUsesSevenBitsPerCharacter)
{
	TestASCIIStringUsesSevenBitsPerCharacter();
}

UE_NET_TEST_FIXTURE(FTestStringNetSerializer, TestNonASCIIStringIsSerializedAsWholeBytes)
{
	TestNonASCIIStringIsSerializedAsWholeBytes();
}

UE_NET_TEST_FIXTURE(FTestStringNetSerializer, TestAllASCIICharactersRoundTrip)
{
	TestAllASCIICharactersRoundTrip();
}

UE_NET_TEST_FIXTURE(FTestStringNetSerializer, TestDeserializeRejectsTooLargeByteCount)
{
	TestDeserializeRejectsTooLargeByteCount();
}

void FTestStringNetSerializer::SetUp()
{
	TTestNetSerializerFixture<PrintStringNetSerializerConfig, FString>::SetUp();

	static bool bAreStringsInitialized = false;
	if (!bAreStringsInitialized)
	{
		bAreStringsInitialized = true;

		WellFormedTestStrings.Reserve(UTF8StringCount);
		for (const char* UTF8String : MakeArrayView(UTF8Strings, UTF8StringCount))
		{
			WellFormedTestStrings.Add(FString(FUTF8ToTCHAR(UTF8String).Get()));
		}

		{
			IllFormedTestStrings.Reserve(3);
			IllFormedTestStrings.Add(FString(TEXT("Single low surrogate: '\xD800'.")));
			IllFormedTestStrings.Add(FString(TEXT("Single high surrogate: '\xDC00'.")));
			IllFormedTestStrings.Add(FString(TEXT("Invalid character: '\xFFFF'.")));
		}
	}
}

void FTestStringNetSerializer::TestValidate()
{
	// Check valid strings
	{
		TArray<bool> ExpectedResults;
		ExpectedResults.Init(true, WellFormedTestStrings.Num());

		const bool bSuccess = Super::TestValidate(WellFormedTestStrings.GetData(), ExpectedResults.GetData(), WellFormedTestStrings.Num(), SerializerConfig);
		if (!bSuccess)
		{
			return;
		}
	}
}

void FTestStringNetSerializer::TestQuantize()
{
	const bool bSuccess = Super::TestQuantize(WellFormedTestStrings.GetData(), WellFormedTestStrings.Num(), SerializerConfig);
	if (!bSuccess)
	{
		return;
	}
}

void FTestStringNetSerializer::TestIsEqual()
{
	TArray<FString> CompareValues[2];
	TArray<bool> ExpectedResults[2];

	CompareValues[0] = WellFormedTestStrings;
	ExpectedResults[0].Init(true, WellFormedTestStrings.Num());

	CompareValues[1].Reserve(WellFormedTestStrings.Num());
	ExpectedResults[1].Reserve(WellFormedTestStrings.Num());
	for (int32 ValueIt = 0, ValueEndIt = WellFormedTestStrings.Num(); ValueIt != ValueEndIt; ++ValueIt)
	{
		CompareValues[1].Add(WellFormedTestStrings[(ValueIt + 1) % ValueEndIt]);
		ExpectedResults[1].Add(WellFormedTestStrings[ValueIt].Equals(WellFormedTestStrings[(ValueIt + 1) % ValueEndIt]));
	}

	// Do two rounds of testing per config, one where we compare each value with itself and one where we compare against a value in range.
	for (SIZE_T TestRoundIt : {0, 1})
	{
		// Do both quantized and regular compares
		for (SIZE_T CompareIt : {0, 1})
		{
			bool bQuantizedCompare = CompareIt == 0;
			const bool bSuccess = Super::TestIsEqual(WellFormedTestStrings.GetData(), CompareValues[TestRoundIt].GetData(), ExpectedResults[TestRoundIt].GetData(), WellFormedTestStrings.Num(), SerializerConfig, bQuantizedCompare);
			if (!bSuccess)
			{
				return;
			}
		}
	}
}

void FTestStringNetSerializer::TestSerialize()
{
	constexpr bool bQuantizedCompare = false;
	const bool bSuccess = Super::TestSerialize(WellFormedTestStrings.GetData(), WellFormedTestStrings.GetData(), WellFormedTestStrings.Num(), SerializerConfig, bQuantizedCompare);
	if (!bSuccess)
	{
		return;
	}
}

void FTestStringNetSerializer::TestCloneDynamicState()
{
	const bool bSuccess = Super::TestCloneDynamicState(WellFormedTestStrings.GetData(), WellFormedTestStrings.Num(), SerializerConfig);
	if (!bSuccess)
	{
		return;
	}
}

void FTestStringNetSerializer::TestIllFormedStringIsEqual()
{
	// Do both quantized and regular compares. We expect the strings to be equal to themselves.
	TArray<bool> ExpectedResults;
	ExpectedResults.Init(true, IllFormedTestStrings.Num());
	for (SIZE_T CompareIt : {0, 1})
	{
		const bool bQuantizedCompare = CompareIt == 0;
		const bool bSuccess = Super::TestIsEqual(IllFormedTestStrings.GetData(), IllFormedTestStrings.GetData(), ExpectedResults.GetData(), IllFormedTestStrings.Num(), SerializerConfig, bQuantizedCompare);
		if (!bSuccess)
		{
			return;
		}
	}
}

void FTestStringNetSerializer::TestIllFormedStringSerialize()
{
	// Just make sure nothing blows up when ill-formed strings are replicated.
	// N.B. This test will leak some memory if any of the tests fail.
	for (const FString& SourceString : IllFormedTestStrings)
	{
		alignas(16) uint8 QuantizedStateBuffer[2][128] = {};
		FString TargetString;

		// Quantize
		{
			FNetQuantizeArgs QuantizeArgs;
			QuantizeArgs.Version = SerializerVersionOverride;
			QuantizeArgs.NetSerializerConfig = &SerializerConfig;
			QuantizeArgs.Source = NetSerializerValuePointer(&SourceString);
			QuantizeArgs.Target = NetSerializerValuePointer(QuantizedStateBuffer[0]);
			Serializer.Quantize(Context, QuantizeArgs);
			UE_NET_ASSERT_FALSE_MSG(Context.HasError(), "Quantize failed.");
		}

		// Serialize
		{
			Writer.InitBytes(BitStreamBuffer, sizeof(BitStreamBuffer));
			FNetSerializeArgs SerializeArgs;
			SerializeArgs.Version = SerializerVersionOverride;
			SerializeArgs.NetSerializerConfig = &SerializerConfig;
			SerializeArgs.Source = NetSerializerValuePointer(QuantizedStateBuffer[0]);
			Serializer.Serialize(Context, SerializeArgs);
			Writer.CommitWrites();
			UE_NET_ASSERT_FALSE_MSG(Context.HasError(), "Serialize() reported an error.");
			UE_NET_ASSERT_FALSE_MSG(Writer.IsOverflown(), "FNetBitStreamWriter overflowed.");
		}

		// Deserialize
		{
			Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
			FNetDeserializeArgs DeserializeArgs;
			DeserializeArgs.Version = SerializerVersionOverride;
			DeserializeArgs.NetSerializerConfig = &SerializerConfig;
			DeserializeArgs.Target = NetSerializerValuePointer(QuantizedStateBuffer[1]);
			Serializer.Deserialize(Context, DeserializeArgs);
			Writer.CommitWrites();
			UE_NET_ASSERT_FALSE_MSG(Context.HasError(), "Deserialize() reported an error.");
			UE_NET_ASSERT_FALSE_MSG(Reader.IsOverflown(), "FNetBitStreamRead overflowed.");
		}

		// Dequantize
		{
			FNetDequantizeArgs DequantizeArgs;
			DequantizeArgs.Version = SerializerVersionOverride;
			DequantizeArgs.NetSerializerConfig = &SerializerConfig;
			DequantizeArgs.Source = NetSerializerValuePointer(QuantizedStateBuffer[1]);
			DequantizeArgs.Target = NetSerializerValuePointer(&TargetString);
			Serializer.Dequantize(Context, DequantizeArgs);
			// Depending on the size of wchar_t an error may be generated or not on certain ill-formed strings.
			//UE_NET_ASSERT_FALSE_MSG(Context.HasError(), "Dequantize() reported an error for string '" << SourceString << '\'');
		}

		// Free memory
		{
			FNetFreeDynamicStateArgs FreeArgs;
			FreeArgs.Version = SerializerVersionOverride;
			FreeArgs.NetSerializerConfig = &SerializerConfig;
			FreeArgs.Source = NetSerializerValuePointer(QuantizedStateBuffer[0]);
			Serializer.FreeDynamicState(Context, FreeArgs);
			FreeArgs.Source = NetSerializerValuePointer(QuantizedStateBuffer[1]);
			Serializer.FreeDynamicState(Context, FreeArgs);
		}
	}
}

void FTestStringNetSerializer::TestASCIIStringUsesSevenBitsPerCharacter()
{
	const FString ASCIIString(TEXT("Just a regular ASCII string"));

	const bool bSuccess = Super::Serialize(SerializerConfig, NetSerializerValuePointer(&ASCIIString));
	UE_NET_ASSERT_TRUE(bSuccess);

	// Read the header back instead of recomputing its size, so this stays independent of how the length is packed.
	Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
	UE_NET_ASSERT_FALSE(Reader.ReadBool());
	UE_NET_ASSERT_EQ(ReadPackedUint32(&Reader), static_cast<uint32>(ASCIIString.Len()));
	UE_NET_ASSERT_FALSE(Reader.IsOverflown());

	const uint32 PayloadBitCount = Writer.GetPosBits() - Reader.GetPosBits();
	UE_NET_ASSERT_EQ(PayloadBitCount, 7U * static_cast<uint32>(ASCIIString.Len()));
}

void FTestStringNetSerializer::TestNonASCIIStringIsSerializedAsWholeBytes()
{
	// Smiling face with open mouth and tightly-closed eyes, four of circles, euro, copyright
	const FString WideString(FUTF8ToTCHAR("\xf0\x9f\x98\x86\xf0\x9f\x80\x9c\xe2\x82\xac\xc2\xa9").Get());

	const bool bSuccess = Super::Serialize(SerializerConfig, NetSerializerValuePointer(&WideString));
	UE_NET_ASSERT_TRUE(bSuccess);

	// The encoded payload is a byte stream. Packing it 7 bits at a time would corrupt it.
	Reader.InitBits(BitStreamBuffer, Writer.GetPosBits());
	UE_NET_ASSERT_TRUE(Reader.ReadBool());
	const uint32 EncodedByteCount = ReadPackedUint32(&Reader);
	UE_NET_ASSERT_FALSE(Reader.IsOverflown());
	UE_NET_ASSERT_GT(EncodedByteCount, 0U);

	const uint32 PayloadBitCount = Writer.GetPosBits() - Reader.GetPosBits();
	UE_NET_ASSERT_EQ(PayloadBitCount, 8U * EncodedByteCount);
}

void FTestStringNetSerializer::TestAllASCIICharactersRoundTrip()
{
	// NUL is excluded. It can't appear in an FString without terminating it early.
	FString ASCIIString;
	for (TCHAR Char = 1; Char < 128; ++Char)
	{
		ASCIIString.AppendChar(Char);
	}

	constexpr bool bQuantizedCompare = false;
	const bool bSuccess = Super::TestSerialize(&ASCIIString, &ASCIIString, 1, SerializerConfig, bQuantizedCompare);
	UE_NET_ASSERT_TRUE(bSuccess);
}

void FTestStringNetSerializer::TestDeserializeRejectsTooLargeByteCount()
{
	// 65535 is rejected as well, since adding the terminator overflows the uint16 element count.
	for (const uint32 ByteCount : {65535U, 65536U})
	{
		Writer.InitBytes(BitStreamBuffer, sizeof(BitStreamBuffer));
		Writer.WriteBits(0U, 1U);
		WritePackedUint32(&Writer, ByteCount);
		Writer.CommitWrites();
		UE_NET_ASSERT_FALSE(Writer.IsOverflown());

		// A reader per case: InitBits() doesn't clear the overflow that raising the error sets.
		FNetBitStreamReader CaseReader;
		CaseReader.InitBits(BitStreamBuffer, Writer.GetPosBits());
		FNetSerializationContext CaseContext(&CaseReader, &Writer);

		// The length is rejected before any of the payload is read, so there's no need to write one.
		FNetDeserializeArgs DeserializeArgs;
		DeserializeArgs.Version = SerializerVersionOverride;
		DeserializeArgs.NetSerializerConfig = &SerializerConfig;
		DeserializeArgs.Target = NetSerializerValuePointer(QuantizedBuffer[1]);
		Serializer.Deserialize(CaseContext, DeserializeArgs);

		UE_NET_ASSERT_TRUE_MSG(CaseContext.GetError() == GNetError_ArraySizeTooLarge, FString::Printf(TEXT("Expected a byte count of %u to be rejected."), ByteCount));
	}
}

}
