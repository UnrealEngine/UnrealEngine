// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"
#include "SimModule/ModuleInput.h"

namespace UE::ChaosVehicles::ModuleInputSerializationTests
{
	static constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter;

	static constexpr EModuleInputQuantizationType Quantization = EModuleInputQuantizationType::Default_16Bits;

	/** Reads a container from the bits of a writer */
	static bool ReadContainer(FBitWriter& Writer, FModuleInputContainer& OutContainer)
	{
		FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
		bool bSuccess = true;
		OutContainer.Serialize(Reader, nullptr, bSuccess, Quantization);
		return bSuccess && !Reader.IsError();
	}

	/** Writes one value header as FModuleInputValue::Serialize lays it out, with a non-zero value of ValueType */
	static void WriteValueHeader(FBitWriter& Writer, const uint8 ValueType)
	{
		bool bIsNonZero = true;
		Writer.SerializeBits(&bIsNonZero, 1);
		uint8 Type = ValueType;
		Writer.SerializeBits(&Type, 3);
		bool bFlag = false;
		for (int32 Index = 0; Index < 4; ++Index)
		{
			Writer.SerializeBits(&bFlag, 1);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FModuleInputSerializationRoundTripTest, "System.Physics.ModularVehicle.InputSerialization.RoundTrip",
	UE::ChaosVehicles::ModuleInputSerializationTests::TestFlags)

bool FModuleInputSerializationRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVehicles::ModuleInputSerializationTests;

	FModuleInputContainer Source;
	Source.AddInput(EModuleInputValueType::MBoolean);
	Source.AddInput(EModuleInputValueType::MAxis1D);
	Source.AddInput(EModuleInputValueType::MInteger);
	Source.AccessInputValues()[0] = FModuleInputValue(true);
	Source.AccessInputValues()[1] = FModuleInputValue(FModuleInputValue::MAxis1D(-1.0));
	Source.AccessInputValues()[2] = FModuleInputValue(FModuleInputValue::MInteger(7));

	FBitWriter Writer(0, /*bAllowResize*/ true);
	bool bSuccess = true;
	Source.Serialize(Writer, nullptr, bSuccess, Quantization);
	FModuleInputContainer Read;
	if (!TestTrue(TEXT("The read succeeds"), ReadContainer(Writer, Read)) || !TestEqual(TEXT("Input count"), Read.GetNumInputs(), 3))
	{
		return false;
	}
	TestTrue(TEXT("Bool"), Read.AccessInputValues()[0].Get<bool>());
	TestEqual(TEXT("Axis"), Read.AccessInputValues()[1].Get<FModuleInputValue::MAxis1D>(), -1.0);
	TestEqual(TEXT("Integer"), Read.AccessInputValues()[2].Get<FModuleInputValue::MInteger>(), 7);

	// The largest count that the reader accepts
	FModuleInputContainer Large;
	for (int32 Index = 0; Index < 256; ++Index)
	{
		Large.AddInput(EModuleInputValueType::MBoolean);
	}
	FBitWriter LargeWriter(0, /*bAllowResize*/ true);
	Large.Serialize(LargeWriter, nullptr, bSuccess, Quantization);
	FModuleInputContainer LargeRead;
	TestTrue(TEXT("256 inputs read"), ReadContainer(LargeWriter, LargeRead));
	TestEqual(TEXT("256 inputs"), LargeRead.GetNumInputs(), 256);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FModuleInputSerializationOversizedCountTest, "System.Physics.ModularVehicle.InputSerialization.OversizedCount",
	UE::ChaosVehicles::ModuleInputSerializationTests::TestFlags)

bool FModuleInputSerializationOversizedCountTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVehicles::ModuleInputSerializationTests;

	for (uint32 Count : { 257U, 0x7FFFFFFFU })
	{
		FBitWriter Writer(0, /*bAllowResize*/ true);
		Writer.SerializeIntPacked(Count);
		FModuleInputContainer Read;
		TestFalse(FString::Printf(TEXT("A count of %u fails the read"), Count), ReadContainer(Writer, Read));
		TestEqual(FString::Printf(TEXT("A count of %u allocates no inputs"), Count), Read.GetNumInputs(), 0);
	}

	// The writer refuses the same count, and logs it
	AddExpectedErrorPlain(TEXT("inputs exceed the serialization limit"), EAutomationExpectedErrorFlags::Contains, 1);
	FModuleInputContainer Oversized;
	for (int32 Index = 0; Index < 257; ++Index)
	{
		Oversized.AddInput(EModuleInputValueType::MBoolean);
	}
	FBitWriter Writer(0, /*bAllowResize*/ true);
	bool bSuccess = true;
	Oversized.Serialize(Writer, nullptr, bSuccess, Quantization);
	TestFalse(TEXT("Writing 257 inputs fails"), bSuccess && !Writer.IsError());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FModuleInputSerializationInvalidTypeTest, "System.Physics.ModularVehicle.InputSerialization.InvalidTypeSerialize",
	UE::ChaosVehicles::ModuleInputSerializationTests::TestFlags)

bool FModuleInputSerializationInvalidTypeTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVehicles::ModuleInputSerializationTests;

	// Types 5 to 7 fit in the 3 serialized bits, and a non-zero value of such a type has no case in the value switch
	for (uint8 Type : { uint8(5), uint8(7) })
	{
		FBitWriter Writer(0, /*bAllowResize*/ true);
		uint32 Count = 1;
		Writer.SerializeIntPacked(Count);
		WriteValueHeader(Writer, Type);
		uint32 Payload = 0xFFFFFFFF;
		Writer.SerializeBits(&Payload, 32);
		FModuleInputContainer Read;
		TestFalse(FString::Printf(TEXT("Type %u fails the read"), Type), ReadContainer(Writer, Read));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FModuleInputNetSerializeInvalidTypeTest, "System.Physics.ModularVehicle.InputSerialization.InvalidTypeNetSerialize",
	UE::ChaosVehicles::ModuleInputSerializationTests::TestFlags)

bool FModuleInputNetSerializeInvalidTypeTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVehicles::ModuleInputSerializationTests;

	// NetSerialize writes the non-zero bit and the presence bit, then the type when p.ModularVehicle.EnableInputSendingTypeInfo is on (the default)
	FBitWriter Writer(0, /*bAllowResize*/ true);
	bool bIsNonZero = true;
	Writer.SerializeBits(&bIsNonZero, 1);
	bool bHasValue = true;
	Writer.SerializeBits(&bHasValue, 1);
	uint8 Type = 7;
	Writer.SerializeBits(&Type, 3);
	bool bFlag = false;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Writer.SerializeBits(&bFlag, 1);
	}
	uint32 Payload = 0xFFFFFFFF;
	Writer.SerializeBits(&Payload, 32);

	FBitReader Reader(Writer.GetData(), Writer.GetNumBits());
	FModuleInputValue Value;
	bool bSuccess = true;
	Value.NetSerialize(Reader, nullptr, bSuccess, Quantization);
	TestFalse(TEXT("Type 7 fails the read"), bSuccess && !Reader.IsError());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
