// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ChaosModularVehicle/ChaosSimModuleManagerAsyncCallback.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "Physics/NetworkPhysicsSnapshot.h"
#include "SimModule/ModuleFactoryRegister.h"
#include "SimModule/ModuleInput.h"
#include "SimModule/SimulationModuleBase.h"
#include "UObject/CoreNet.h"

/**
 * Round trips of the network physics snapshot through its writer and reader, with the modular vehicle data types.
 * The input-only type and the test module type are registered only while a test runs.
 */
namespace UE::NetworkPhysics::SnapshotTests
{
	static constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::ServerContext | EAutomationTestFlags::EngineFilter;

	using FInputsHelper = TNetworkPhysicsDataHelper<FNetworkModularVehicleInputs, /*bLegacyData*/ true>;
	using FStatesHelper = TNetworkPhysicsDataHelper<FNetworkModularVehicleStates, /*bLegacyData*/ true>;

	static const TCHAR* StatesTypeName = TEXT("NetworkModularVehicleStates");
	static const TCHAR* InputsTypeName = TEXT("NetworkModularVehicleInputs");

	/** The type that ChaosModularVehicleEnginePlugin registers at startup */
	static uint32 GetVehicleTypeId()
	{
		return GetSnapshotTypeId(StatesTypeName, InputsTypeName);
	}

	static uint32 GetInputOnlyTypeId()
	{
		return GetSnapshotTypeId(FString(), InputsTypeName);
	}

	/** Registers the vehicle inputs as an input-only type. With bWithStateHelper the same ID also decodes states. */
	struct FScopedInputOnlyType
	{
		explicit FScopedInputOnlyType(const bool bWithStateHelper = false)
		{
			TUniquePtr<FNetworkPhysicsDataHelper> StateHelper;
			if (bWithStateHelper)
			{
				StateHelper = MakeUnique<FStatesHelper>();
			}
			RegisterSnapshotDataType(FString(), InputsTypeName, MoveTemp(StateHelper), MakeUnique<FInputsHelper>(), nullptr, /*bReplicateMovement*/ false);
		}

		~FScopedInputOnlyType()
		{
			UnregisterSnapshotDataType(FString(), InputsTypeName);
		}
	};

	/** Gives the test module data its type name */
	struct FSnapshotTestSimModule
	{
		DEFINE_CHAOSSIMTYPENAME(FSnapshotTestSimModule);
	};

	/** Module data that supports reuse, which the snapshot needs for its unchanged bit */
	struct FSnapshotTestModuleData
		: public Chaos::FModuleNetData
		, public Chaos::TSimulationModuleTypeable<FSnapshotTestSimModule, FSnapshotTestModuleData>
	{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
		FSnapshotTestModuleData(const int32 InSimArrayIndex, const FString& InDebugString)
			: Chaos::FModuleNetData(InSimArrayIndex, InDebugString)
		{
		}
#else
		explicit FSnapshotTestModuleData(const int32 InSimArrayIndex)
			: Chaos::FModuleNetData(InSimArrayIndex)
		{
		}
#endif

		virtual void Serialize(FArchive& Ar) override
		{
			// Mode is the first write and only its low 3 bits are sent, so the bits above them are not part of the value
			Ar.SerializeBits(&Mode, 3);
			Ar.SerializeBits(&bFlag, 1);
			Ar << Value;
		}

		virtual void FillNetState(const Chaos::ISimulationModuleBase* SimModule) override
		{
		}

		virtual void FillSimState(Chaos::ISimulationModuleBase* SimModule) override
		{
		}

		virtual void Lerp(const float LerpFactor, const Chaos::FModuleNetData& Min, const Chaos::FModuleNetData& Max) override
		{
		}

		virtual bool SupportsReuse() const override
		{
			return true;
		}

		virtual void CopyFrom(const Chaos::FModuleNetData& Source) override
		{
			*this = static_cast<const FSnapshotTestModuleData&>(Source);
		}

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
		virtual FString ToString() const override
		{
			return FString::Printf(TEXT("Mode=%u Flag=%d Value=%d"), Mode & 7, bFlag, Value);
		}
#endif

		uint8 Mode = 0;
		bool bFlag = false;
		int32 Value = 0;
	};

	class FSnapshotTestFactory
		: public Chaos::FSimFactoryModule<FSnapshotTestModuleData>
		, public Chaos::TSimulationModuleTypeable<FSnapshotTestSimModule, FSnapshotTestFactory>
	{
	public:
		FSnapshotTestFactory()
			: FSimFactoryModule(TEXT("FSnapshotTestFactory"))
		{
		}
	};

	static uint32 GetTestModuleHash()
	{
		return Chaos::FModuleFactoryRegister::GetModuleHash(FSnapshotTestSimModule::_CHAOSTYPENAMERETRIVAL_());
	}

	/** The reader generates module data through the factory register */
	struct FScopedTestModuleFactory
	{
		TSharedPtr<FSnapshotTestFactory> Factory = MakeShared<FSnapshotTestFactory>();

		FScopedTestModuleFactory()
		{
			Chaos::FModuleFactoryRegister::Get().RegisterFactory(GetTestModuleHash(), Factory);
		}

		~FScopedTestModuleFactory()
		{
			Chaos::FModuleFactoryRegister::Get().RemoveFactory(Factory);
		}
	};

	static TSharedPtr<Chaos::FModuleNetData> MakeModule(const uint8 Mode, const bool bFlag, const int32 Value)
	{
		TSharedPtr<Chaos::FModuleNetData> Data = Chaos::FModuleFactoryRegister::Get().GenerateNetData(GetTestModuleHash(), 0);
		if (FSnapshotTestModuleData* TestData = Data ? Data->Cast<FSnapshotTestModuleData>() : nullptr)
		{
			TestData->Mode = Mode;
			TestData->bFlag = bFlag;
			TestData->Value = Value;
		}
		return Data;
	}

	/** A one-entry state history. The history shares the module objects. */
	static TUniquePtr<Chaos::FBaseRewindHistory> MakeStateHistory(const int32 Frame, const Chaos::FModuleNetDataArray& Modules)
	{
		FNetworkModularVehicleStates States;
		States.ServerFrame = Frame;
		States.LocalFrame = Frame;
		States.ModuleData = Modules;
		TUniquePtr<Chaos::FBaseRewindHistory> History = FStatesHelper().CreateUniqueRewindHistory(1);
		History->RecordData(Frame, &States);
		return History;
	}

	static FNetworkModularVehicleInputs MakeInputs(const int32 Frame, const double Throttle, const bool bBrake, const bool bThrottleDecay = true, const bool bBrakeFlags = false)
	{
		FNetworkModularVehicleInputs Inputs;
		Inputs.ServerFrame = Frame;
		Inputs.LocalFrame = Frame;
		Inputs.VehicleInputs.Reverse = bBrake;
		FModuleInputContainer& Container = Inputs.VehicleInputs.Container;
		Container.AddInput(EModuleInputValueType::MAxis1D);
		Container.AddInput(EModuleInputValueType::MBoolean);
		Container.AccessInputValues()[0] = FModuleInputValue(Throttle);
		Container.AccessInputValues()[0].SetApplyInputDecay(bThrottleDecay);
		Container.AccessInputValues()[1] = FModuleInputValue(bBrake);
		Container.AccessInputValues()[1].SetInverseInputDecay(bBrakeFlags);
		Container.AccessInputValues()[1].SetClearAfterConsumed(bBrakeFlags);
		return Inputs;
	}

	/** One entry per throttle value, on consecutive frames from FirstFrame */
	static TUniquePtr<Chaos::FBaseRewindHistory> MakeInputHistory(const int32 FirstFrame, const TArray<double>& Throttles)
	{
		TUniquePtr<Chaos::FBaseRewindHistory> History = FInputsHelper().CreateUniqueRewindHistory(Throttles.Num());
		for (int32 Index = 0; Index < Throttles.Num(); ++Index)
		{
			FNetworkModularVehicleInputs Inputs = MakeInputs(FirstFrame + Index, Throttles[Index], Index % 2 == 0);
			History->RecordData(FirstFrame + Index, &Inputs);
		}
		return History;
	}

	static FSnapshotRecord& AddRecord(FSnapshotPayload& Payload, const uint32 SlotIndex, const uint32 TypeId)
	{
		FSnapshotRecord& Record = Payload.Records.AddDefaulted_GetRef();
		Record.SlotIndex = SlotIndex;
		Record.TypeId = TypeId;
		return Record;
	}

	/** The bits that one connection receives */
	struct FWire
	{
		TArray<uint8> Bytes;
		int64 NumBits = 0;
	};

	static bool WriteSnapshot(FSnapshotPayload& Payload, FSnapshotPayload* Base, const uint32 ConnectionId, FWire& OutWire)
	{
		FNetBitWriter Writer(0);
		const bool bSuccess = Private::SerializeSnapshotForTest(Writer, Payload, Base, ConnectionId) && !Writer.IsError();
		OutWire.NumBits = Writer.GetNumBits();
		OutWire.Bytes = TArray<uint8>(Writer.GetData(), static_cast<int32>(Writer.GetNumBytes()));
		return bSuccess;
	}

	/** Returns null when the read fails. Base is the payload of the previous read. */
	static TRefCountPtr<FSnapshotPayload> ReadSnapshot(const FWire& Wire, FSnapshotPayload* Base)
	{
		TRefCountPtr<FSnapshotPayload> Payload = new FSnapshotPayload();
		FNetBitReader Reader(nullptr, Wire.Bytes.GetData(), Wire.NumBits);
		if (!Private::SerializeSnapshotForTest(Reader, *Payload, Base, 0) || Reader.IsError())
		{
			return nullptr;
		}
		return Payload;
	}

	/** The values as a reader decodes them: a full write and read with the 16-bit quantization that the tests use */
	static TArray<FModuleInputValue> QuantizeLikeTheWire(FModuleInputContainer& Container)
	{
		bool bSuccess = true;
		FNetBitWriter Writer(0);
		Container.Serialize(Writer, nullptr, bSuccess, EModuleInputQuantizationType::Default_16Bits);
		FNetBitReader Reader(nullptr, Writer.GetData(), Writer.GetNumBits());
		FModuleInputContainer Quantized;
		Quantized.Serialize(Reader, nullptr, bSuccess, EModuleInputQuantizationType::Default_16Bits);
		return Quantized.AccessInputValues();
	}

	/** The exact value of the input types that MakeInputs uses */
	static double GetExactValue(const FModuleInputValue& Value)
	{
		if (Value.GetValueType() == EModuleInputValueType::MBoolean)
		{
			return Value.Get<bool>() ? 1.0 : 0.0;
		}
		return Value.Get<FModuleInputValue::MAxis1D>();
	}

	/** Compares the frames FirstFrame to FirstFrame + NumFrames - 1, as the reader sees the values */
	static void TestInputsEqual(FAutomationTestBase& Test, const FString& What, Chaos::FBaseRewindHistory* Expected, Chaos::FBaseRewindHistory* Actual, const int32 FirstFrame, const int32 NumFrames)
	{
		if (!Test.TestNotNull(What + TEXT(" has inputs"), Actual))
		{
			return;
		}
		for (int32 Frame = FirstFrame; Frame < FirstFrame + NumFrames; ++Frame)
		{
			FNetworkModularVehicleInputs ExpectedInputs;
			FNetworkModularVehicleInputs ActualInputs;
			const bool bHasExpected = Expected->ExtractData(Frame, /*bResetSolver*/ false, &ExpectedInputs, /*bExactFrame*/ true);
			const bool bHasActual = Actual->ExtractData(Frame, /*bResetSolver*/ false, &ActualInputs, /*bExactFrame*/ true);
			const FString FrameWhat = FString::Printf(TEXT("%s frame %d"), *What, Frame);
			if (!Test.TestTrue(FrameWhat + TEXT(" is in both histories"), bHasExpected && bHasActual))
			{
				continue;
			}
			Test.TestEqual(FrameWhat + TEXT(" reverse"), ActualInputs.VehicleInputs.Reverse, ExpectedInputs.VehicleInputs.Reverse);
			Test.TestEqual(FrameWhat + TEXT(" keep awake"), ActualInputs.VehicleInputs.KeepAwake, ExpectedInputs.VehicleInputs.KeepAwake);
			TArray<FModuleInputValue>& ExpectedValues = ExpectedInputs.VehicleInputs.Container.AccessInputValues();
			TArray<FModuleInputValue>& ActualValues = ActualInputs.VehicleInputs.Container.AccessInputValues();
			const TArray<FModuleInputValue> QuantizedValues = QuantizeLikeTheWire(ExpectedInputs.VehicleInputs.Container);
			if (!Test.TestEqual(FrameWhat + TEXT(" input count"), ActualValues.Num(), ExpectedValues.Num())
				|| !Test.TestEqual(FrameWhat + TEXT(" quantized input count"), QuantizedValues.Num(), ExpectedValues.Num()))
			{
				continue;
			}
			for (int32 Index = 0; Index < ExpectedValues.Num(); ++Index)
			{
				const FString ValueWhat = FString::Printf(TEXT("%s input %d"), *FrameWhat, Index);
				Test.TestEqual(ValueWhat + TEXT(" type"), static_cast<int32>(ActualValues[Index].GetValueType()), static_cast<int32>(ExpectedValues[Index].GetValueType()));
				Test.TestEqual(ValueWhat + TEXT(" decay"), ActualValues[Index].ShouldApplyInputDecay(), ExpectedValues[Index].ShouldApplyInputDecay());
				Test.TestEqual(ValueWhat + TEXT(" inverse decay"), ActualValues[Index].ShouldInverseInputDecay(), ExpectedValues[Index].ShouldInverseInputDecay());
				Test.TestEqual(ValueWhat + TEXT(" clear after consumed"), ActualValues[Index].ShouldClearAfterConsumed(), ExpectedValues[Index].ShouldClearAfterConsumed());
				Test.TestEqual(ValueWhat + TEXT(" value"), GetExactValue(ActualValues[Index]), GetExactValue(QuantizedValues[Index]), /*Tolerance*/ 0.0);
			}
		}
	}

	/** The first test module of the latest state entry, or null */
	static const FSnapshotTestModuleData* GetTestModule(Chaos::FBaseRewindHistory* History, FNetworkModularVehicleStates& OutStates)
	{
		if (!History || !History->ExtractData(History->GetLatestFrame(), /*bResetSolver*/ false, &OutStates, /*bExactFrame*/ true) || OutStates.ModuleData.IsEmpty() || !OutStates.ModuleData[0])
		{
			return nullptr;
		}
		return OutStates.ModuleData[0]->Cast<FSnapshotTestModuleData>();
	}

	static void TestModuleEqual(FAutomationTestBase& Test, const FString& What, const FSnapshotTestModuleData* Actual, const uint8 Mode, const bool bFlag, const int32 Value)
	{
		if (!Test.TestNotNull(What + TEXT(" has the test module"), Actual))
		{
			return;
		}
		Test.TestEqual(What + TEXT(" mode"), static_cast<int32>(Actual->Mode & 7), static_cast<int32>(Mode & 7));
		Test.TestEqual(What + TEXT(" flag"), Actual->bFlag, bFlag);
		Test.TestEqual(What + TEXT(" value"), Actual->Value, Value);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsSnapshotTypeIdTest, "System.Physics.NetworkPhysicsSnapshot.TypeId",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsSnapshotTypeIdTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	TestNotEqual(TEXT("The input-only ID differs from the ID with states"), GetInputOnlyTypeId(), GetVehicleTypeId());
	TestNotEqual(TEXT("The inputs name changes the ID"), GetSnapshotTypeId(StatesTypeName, TEXT("OtherInputs")), GetVehicleTypeId());
	TestTrue(TEXT("The plugin registers the vehicle type"), IsSnapshotDataTypeRegistered(GetVehicleTypeId()));
	TestFalse(TEXT("The input-only type is not registered outside a test"), IsSnapshotDataTypeRegistered(GetInputOnlyTypeId()));
	{
		FScopedInputOnlyType InputOnlyType;
		TestTrue(TEXT("The input-only type is registered"), IsSnapshotDataTypeRegistered(GetInputOnlyTypeId()));
		TestFalse(TEXT("The input-only type does not replicate movement"), IsSnapshotReplicatingMovement(GetInputOnlyTypeId()));
	}
	TestFalse(TEXT("The input-only type is unregistered"), IsSnapshotDataTypeRegistered(GetInputOnlyTypeId()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsSnapshotInputOnlyFullTest, "System.Physics.NetworkPhysicsSnapshot.InputOnly.FullWrite",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsSnapshotInputOnlyFullTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	FScopedInputOnlyType InputOnlyType;
	TRefCountPtr<FSnapshotPayload> Server = new FSnapshotPayload();
	FSnapshotRecord& ServerRecord = AddRecord(*Server, 2, GetInputOnlyTypeId());
	ServerRecord.Inputs = MakeInputHistory(10, { 0.25, -1.0, 1.0 });

	FWire Wire;
	TestTrue(TEXT("The full write succeeds"), WriteSnapshot(*Server, nullptr, 1, Wire));
	TRefCountPtr<FSnapshotPayload> Client = ReadSnapshot(Wire, nullptr);
	if (!TestNotNull(TEXT("The full read succeeds"), Client.GetReference()) || !TestEqual(TEXT("Record count"), Client->Records.Num(), 1))
	{
		return false;
	}
	const FSnapshotRecord& ClientRecord = Client->Records[0];
	TestEqual(TEXT("Slot"), ClientRecord.SlotIndex, 2U);
	TestEqual(TEXT("Type"), ClientRecord.TypeId, GetInputOnlyTypeId());
	TestNull(TEXT("An input-only record has no states"), ClientRecord.State.Get());
	TestFalse(TEXT("An input-only record has no movement"), ClientRecord.bHasMovement);
	TestInputsEqual(*this, TEXT("Full write"), ServerRecord.Inputs.Get(), ClientRecord.Inputs.Get(), 10, 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsSnapshotInputOnlyDeltaTest, "System.Physics.NetworkPhysicsSnapshot.InputOnly.DeltaWrite",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsSnapshotInputOnlyDeltaTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	FScopedInputOnlyType InputOnlyType;
	TRefCountPtr<FSnapshotPayload> Server0 = new FSnapshotPayload();
	AddRecord(*Server0, 0, GetInputOnlyTypeId()).Inputs = MakeInputHistory(10, { 0.25, 0.25, 0.5 });
	TRefCountPtr<FSnapshotPayload> Server1 = new FSnapshotPayload();
	FSnapshotRecord& ServerRecord1 = AddRecord(*Server1, 0, GetInputOnlyTypeId());
	ServerRecord1.Inputs = MakeInputHistory(11, { 0.25, 0.5, 0.5 });

	FWire Wire0;
	FWire Wire1;
	FWire FullWire1;
	TestTrue(TEXT("The base write succeeds"), WriteSnapshot(*Server0, nullptr, 1, Wire0));
	TestTrue(TEXT("The delta write succeeds"), WriteSnapshot(*Server1, Server0.GetReference(), 1, Wire1));
	TestTrue(TEXT("The full write succeeds"), WriteSnapshot(*Server1, nullptr, 1, FullWire1));
	TestTrue(FString::Printf(TEXT("The delta write (%lld bits) is smaller than the full write (%lld bits)"), Wire1.NumBits, FullWire1.NumBits), Wire1.NumBits < FullWire1.NumBits);

	TRefCountPtr<FSnapshotPayload> Client0 = ReadSnapshot(Wire0, nullptr);
	if (!TestNotNull(TEXT("The base read succeeds"), Client0.GetReference()))
	{
		return false;
	}
	TRefCountPtr<FSnapshotPayload> Client1 = ReadSnapshot(Wire1, Client0.GetReference());
	if (!TestNotNull(TEXT("The delta read succeeds"), Client1.GetReference()) || !TestEqual(TEXT("Record count"), Client1->Records.Num(), 1))
	{
		return false;
	}
	TestInputsEqual(*this, TEXT("Delta write"), ServerRecord1.Inputs.Get(), Client1->Records[0].Inputs.Get(), 11, 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsSnapshotInputOnlyOwnerTest, "System.Physics.NetworkPhysicsSnapshot.InputOnly.OwnerChange",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsSnapshotInputOnlyOwnerTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	constexpr uint32 Connection = 4;
	constexpr uint32 OtherConnection = 3;

	// Connection 4 receives the inputs, then owns the object, then receives the inputs again
	FScopedInputOnlyType InputOnlyType;
	TRefCountPtr<FSnapshotPayload> Servers[3];
	const uint32 Owners[3] = { OtherConnection, Connection, OtherConnection };
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Servers[Index] = new FSnapshotPayload();
		FSnapshotRecord& Record = AddRecord(*Servers[Index], 0, GetInputOnlyTypeId());
		Record.OwnerConnectionId = Owners[Index];
		Record.Inputs = MakeInputHistory(10 + Index, { 0.25 * Index, 1.0 });
	}

	TRefCountPtr<FSnapshotPayload> Client;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FWire Wire;
		const FString What = FString::Printf(TEXT("Snapshot %d"), Index);
		TestTrue(What + TEXT(" write succeeds"), WriteSnapshot(*Servers[Index], Index > 0 ? Servers[Index - 1].GetReference() : nullptr, Connection, Wire));
		Client = ReadSnapshot(Wire, Client.GetReference());
		if (!TestNotNull(What + TEXT(" read succeeds"), Client.GetReference()) || !TestEqual(What + TEXT(" record count"), Client->Records.Num(), 1))
		{
			return false;
		}
		if (Owners[Index] == Connection)
		{
			TestNull(What + TEXT(": the owner connection receives no inputs"), Client->Records[0].Inputs.Get());
		}
		else
		{
			TestInputsEqual(*this, What, Servers[Index]->Records[0].Inputs.Get(), Client->Records[0].Inputs.Get(), 10 + Index, 2);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsSnapshotMixedTest, "System.Physics.NetworkPhysicsSnapshot.InputOnly.MixedWithStates",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsSnapshotMixedTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	FScopedInputOnlyType InputOnlyType;
	FScopedTestModuleFactory ModuleFactory;
	TRefCountPtr<FSnapshotPayload> Servers[2];
	for (int32 Index = 0; Index < 2; ++Index)
	{
		Servers[Index] = new FSnapshotPayload();
		FSnapshotRecord& Vehicle = AddRecord(*Servers[Index], 0, GetVehicleTypeId());
		Vehicle.State = MakeStateHistory(20 + Index, { MakeModule(3, true, 100 + Index) });
		Vehicle.Inputs = MakeInputHistory(20 + Index, { 1.0 });
		AddRecord(*Servers[Index], 1, GetInputOnlyTypeId()).Inputs = MakeInputHistory(30 + Index, { -0.5, 0.5 });
	}

	TRefCountPtr<FSnapshotPayload> Client;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FWire Wire;
		const FString What = FString::Printf(TEXT("Snapshot %d"), Index);
		TestTrue(What + TEXT(" write succeeds"), WriteSnapshot(*Servers[Index], Index > 0 ? Servers[0].GetReference() : nullptr, 1, Wire));
		Client = ReadSnapshot(Wire, Client.GetReference());
		if (!TestNotNull(What + TEXT(" read succeeds"), Client.GetReference()) || !TestEqual(What + TEXT(" record count"), Client->Records.Num(), 2))
		{
			return false;
		}
		FNetworkModularVehicleStates States;
		TestModuleEqual(*this, What + TEXT(" vehicle"), GetTestModule(Client->Records[0].State.Get(), States), 3, true, 100 + Index);
		TestInputsEqual(*this, What + TEXT(" vehicle"), Servers[Index]->Records[0].Inputs.Get(), Client->Records[0].Inputs.Get(), 20 + Index, 1);
		TestNull(What + TEXT(" input-only record has no states"), Client->Records[1].State.Get());
		TestInputsEqual(*this, What + TEXT(" input-only"), Servers[Index]->Records[1].Inputs.Get(), Client->Records[1].Inputs.Get(), 30 + Index, 2);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsSnapshotTypeChangeTest, "System.Physics.NetworkPhysicsSnapshot.InputOnly.TypeChangeInSlot",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsSnapshotTypeChangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	FScopedInputOnlyType InputOnlyType;
	FScopedTestModuleFactory ModuleFactory;
	TRefCountPtr<FSnapshotPayload> Server0 = new FSnapshotPayload();
	AddRecord(*Server0, 5, GetInputOnlyTypeId()).Inputs = MakeInputHistory(10, { 0.5 });
	TRefCountPtr<FSnapshotPayload> Server1 = new FSnapshotPayload();
	FSnapshotRecord& Vehicle = AddRecord(*Server1, 5, GetVehicleTypeId());
	Vehicle.State = MakeStateHistory(11, { MakeModule(6, false, -7) });
	Vehicle.Inputs = MakeInputHistory(11, { -0.25 });

	FWire Wire0;
	FWire Wire1;
	TestTrue(TEXT("The base write succeeds"), WriteSnapshot(*Server0, nullptr, 1, Wire0));
	TestTrue(TEXT("The delta write succeeds"), WriteSnapshot(*Server1, Server0.GetReference(), 1, Wire1));
	TRefCountPtr<FSnapshotPayload> Client0 = ReadSnapshot(Wire0, nullptr);
	TRefCountPtr<FSnapshotPayload> Client1 = Client0 ? ReadSnapshot(Wire1, Client0.GetReference()) : nullptr;
	if (!TestNotNull(TEXT("Both reads succeed"), Client1.GetReference()) || !TestEqual(TEXT("Record count"), Client1->Records.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("The slot has the new type"), Client1->Records[0].TypeId, GetVehicleTypeId());
	FNetworkModularVehicleStates States;
	TestModuleEqual(*this, TEXT("New type"), GetTestModule(Client1->Records[0].State.Get(), States), 6, false, -7);
	TestInputsEqual(*this, TEXT("New type"), Vehicle.Inputs.Get(), Client1->Records[0].Inputs.Get(), 11, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsSnapshotUnexpectedStatesTest, "System.Physics.NetworkPhysicsSnapshot.InputOnly.UnexpectedStatesFailRead",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsSnapshotUnexpectedStatesTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	FScopedTestModuleFactory ModuleFactory;
	FWire Wire;
	{
		// The writer's registration of the ID has a state helper, and the reader's registration does not
		FScopedInputOnlyType WriterType(/*bWithStateHelper*/ true);
		TRefCountPtr<FSnapshotPayload> Server = new FSnapshotPayload();
		FSnapshotRecord& Record = AddRecord(*Server, 0, GetInputOnlyTypeId());
		Record.State = MakeStateHistory(10, { MakeModule(1, true, 1) });
		Record.Inputs = MakeInputHistory(10, { 1.0 });
		TestTrue(TEXT("The write succeeds"), WriteSnapshot(*Server, nullptr, 1, Wire));
	}
	FScopedInputOnlyType ReaderType;
	TestNull(TEXT("A record with states fails to read for an input-only type"), ReadSnapshot(Wire, nullptr).GetReference());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsSnapshotUnchangedModuleTest, "System.Physics.NetworkPhysicsSnapshot.BitCache.UnchangedModule",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsSnapshotUnchangedModuleTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	FScopedTestModuleFactory ModuleFactory;
	TRefCountPtr<FSnapshotPayload> Server0 = new FSnapshotPayload();
	AddRecord(*Server0, 0, GetVehicleTypeId()).State = MakeStateHistory(10, { MakeModule(5, true, 7) });
	// Equal values in a different object, as a recorded state has after each physics step
	TRefCountPtr<FSnapshotPayload> Unchanged = new FSnapshotPayload();
	AddRecord(*Unchanged, 0, GetVehicleTypeId()).State = MakeStateHistory(11, { MakeModule(5, true, 7) });
	TRefCountPtr<FSnapshotPayload> Changed = new FSnapshotPayload();
	AddRecord(*Changed, 0, GetVehicleTypeId()).State = MakeStateHistory(11, { MakeModule(5, true, 8) });

	FWire Wire0;
	FWire UnchangedWire;
	FWire SecondConnectionWire;
	FWire ChangedWire;
	TestTrue(TEXT("The base write succeeds"), WriteSnapshot(*Server0, nullptr, 1, Wire0));
	TestTrue(TEXT("The unchanged write succeeds"), WriteSnapshot(*Unchanged, Server0.GetReference(), 1, UnchangedWire));
	const int32 NumCached = Unchanged->Records[0].BitCache.Num();
	TestEqual(TEXT("The first write caches the record's module"), NumCached, 1);
	TestEqual(TEXT("The first write caches the base record's module"), Server0->Records[0].BitCache.Num(), 1);
	TestTrue(TEXT("The second connection's write succeeds"), WriteSnapshot(*Unchanged, Server0.GetReference(), 2, SecondConnectionWire));
	TestEqual(TEXT("The second write adds nothing to the cache"), Unchanged->Records[0].BitCache.Num(), NumCached);
	TestTrue(TEXT("Both connections receive the same bits"), UnchangedWire.NumBits == SecondConnectionWire.NumBits && UnchangedWire.Bytes == SecondConnectionWire.Bytes);
	TestTrue(TEXT("The changed write succeeds"), WriteSnapshot(*Changed, Server0.GetReference(), 1, ChangedWire));
	TestTrue(FString::Printf(TEXT("The unchanged module (%lld bits) is smaller than the changed module (%lld bits)"), UnchangedWire.NumBits, ChangedWire.NumBits), UnchangedWire.NumBits < ChangedWire.NumBits);

	TRefCountPtr<FSnapshotPayload> Client0 = ReadSnapshot(Wire0, nullptr);
	TRefCountPtr<FSnapshotPayload> Client1 = Client0 ? ReadSnapshot(UnchangedWire, Client0.GetReference()) : nullptr;
	if (!TestNotNull(TEXT("Both reads succeed"), Client1.GetReference()))
	{
		return false;
	}
	FNetworkModularVehicleStates BaseStates;
	FNetworkModularVehicleStates States;
	const FSnapshotTestModuleData* BaseModule = GetTestModule(Client0->Records[0].State.Get(), BaseStates);
	const FSnapshotTestModuleData* Module = GetTestModule(Client1->Records[0].State.Get(), States);
	TestModuleEqual(*this, TEXT("Unchanged"), Module, 5, true, 7);
	TestTrue(TEXT("The reader copies the base module instead of sharing its object"), Module != nullptr && Module != BaseModule);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsSnapshotUnsentBitsTest, "System.Physics.NetworkPhysicsSnapshot.BitCache.UnsentSourceBits",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsSnapshotUnsentBitsTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	// 13 and 5 send the same 3 bits. Bit 3 of 13 must not merge with the flag bit, which the base sets and this module clears.
	FScopedTestModuleFactory ModuleFactory;
	TRefCountPtr<FSnapshotPayload> Server0 = new FSnapshotPayload();
	AddRecord(*Server0, 0, GetVehicleTypeId()).State = MakeStateHistory(10, { MakeModule(5, true, 7) });
	TRefCountPtr<FSnapshotPayload> Server1 = new FSnapshotPayload();
	AddRecord(*Server1, 0, GetVehicleTypeId()).State = MakeStateHistory(11, { MakeModule(13, false, 7) });
	TRefCountPtr<FSnapshotPayload> SameBits = new FSnapshotPayload();
	AddRecord(*SameBits, 0, GetVehicleTypeId()).State = MakeStateHistory(11, { MakeModule(13, true, 7) });

	FWire Wire0;
	FWire Wire1;
	TestTrue(TEXT("The base write succeeds"), WriteSnapshot(*Server0, nullptr, 1, Wire0));
	TestTrue(TEXT("The delta write succeeds"), WriteSnapshot(*Server1, Server0.GetReference(), 1, Wire1));
	TRefCountPtr<FSnapshotPayload> Client0 = ReadSnapshot(Wire0, nullptr);
	TRefCountPtr<FSnapshotPayload> Client1 = Client0 ? ReadSnapshot(Wire1, Client0.GetReference()) : nullptr;
	if (!TestNotNull(TEXT("Both reads succeed"), Client1.GetReference()))
	{
		return false;
	}
	FNetworkModularVehicleStates States;
	TestModuleEqual(*this, TEXT("Cleared flag"), GetTestModule(Client1->Records[0].State.Get(), States), 5, false, 7);

	// A module whose sent bits equal the base's is unchanged, whatever its unsent bits hold
	FWire SameBitsWire;
	FWire UnchangedWire;
	TRefCountPtr<FSnapshotPayload> Unchanged = new FSnapshotPayload();
	AddRecord(*Unchanged, 0, GetVehicleTypeId()).State = MakeStateHistory(11, { MakeModule(5, true, 7) });
	TestTrue(TEXT("The same-bits write succeeds"), WriteSnapshot(*SameBits, Server0.GetReference(), 1, SameBitsWire));
	TestTrue(TEXT("The unchanged write succeeds"), WriteSnapshot(*Unchanged, Server0.GetReference(), 1, UnchangedWire));
	TestEqual(TEXT("A module with the same sent bits is sent as unchanged"), SameBitsWire.NumBits, UnchangedWire.NumBits);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsSnapshotDecayChangeTest, "System.Physics.NetworkPhysicsSnapshot.InputOnly.DecayChange",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsSnapshotDecayChangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	// The value stays the same and only the decay flag changes, which the input's unchanged bit does not cover
	FScopedInputOnlyType InputOnlyType;
	TRefCountPtr<FSnapshotPayload> Servers[2];
	for (int32 Index = 0; Index < 2; ++Index)
	{
		Servers[Index] = new FSnapshotPayload();
		TUniquePtr<Chaos::FBaseRewindHistory> History = FInputsHelper().CreateUniqueRewindHistory(1);
		FNetworkModularVehicleInputs Inputs = MakeInputs(10 + Index, 0.5, false, /*bThrottleDecay*/ Index == 0);
		History->RecordData(10 + Index, &Inputs);
		AddRecord(*Servers[Index], 0, GetInputOnlyTypeId()).Inputs = MoveTemp(History);
	}

	TRefCountPtr<FSnapshotPayload> Client;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FWire Wire;
		const FString What = FString::Printf(TEXT("Snapshot %d"), Index);
		TestTrue(What + TEXT(" write succeeds"), WriteSnapshot(*Servers[Index], Index > 0 ? Servers[0].GetReference() : nullptr, 1, Wire));
		Client = ReadSnapshot(Wire, Client.GetReference());
		if (!TestNotNull(What + TEXT(" read succeeds"), Client.GetReference()) || !TestEqual(What + TEXT(" record count"), Client->Records.Num(), 1))
		{
			return false;
		}
		TestInputsEqual(*this, What, Servers[Index]->Records[0].Inputs.Get(), Client->Records[0].Inputs.Get(), 10 + Index, 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsSnapshotFlagChangeTest, "System.Physics.NetworkPhysicsSnapshot.InputOnly.FlagChange",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsSnapshotFlagChangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	// Only the inverse decay and clear after consumed flags change, inside one history and between snapshots.
	// The unchanged test of DeltaNetSerialize compares only the value.
	FScopedInputOnlyType InputOnlyType;
	TRefCountPtr<FSnapshotPayload> Servers[2];
	for (int32 Index = 0; Index < 2; ++Index)
	{
		Servers[Index] = new FSnapshotPayload();
		TUniquePtr<Chaos::FBaseRewindHistory> History = FInputsHelper().CreateUniqueRewindHistory(2);
		for (int32 Entry = 0; Entry < 2; ++Entry)
		{
			const int32 Frame = 10 + 2 * Index + Entry;
			FNetworkModularVehicleInputs Inputs = MakeInputs(Frame, 0.5, false, /*bThrottleDecay*/ true, /*bBrakeFlags*/ (Index + Entry) % 2 == 1);
			History->RecordData(Frame, &Inputs);
		}
		AddRecord(*Servers[Index], 0, GetInputOnlyTypeId()).Inputs = MoveTemp(History);
	}

	TRefCountPtr<FSnapshotPayload> Client;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FWire Wire;
		const FString What = FString::Printf(TEXT("Snapshot %d"), Index);
		TestTrue(What + TEXT(" write succeeds"), WriteSnapshot(*Servers[Index], Index > 0 ? Servers[0].GetReference() : nullptr, 1, Wire));
		Client = ReadSnapshot(Wire, Client.GetReference());
		if (!TestNotNull(What + TEXT(" read succeeds"), Client.GetReference()) || !TestEqual(What + TEXT(" record count"), Client->Records.Num(), 1))
		{
			return false;
		}
		TestInputsEqual(*this, What, Servers[Index]->Records[0].Inputs.Get(), Client->Records[0].Inputs.Get(), 10 + 2 * Index, 2);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsSnapshotMovementTest, "System.Physics.NetworkPhysicsSnapshot.Movement.TeleportAndAcceleration",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsSnapshotMovementTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	// The teleport sequence advances and acceleration starts, as after an explicit teleport of a character
	const uint8 TeleportSeqs[2] = { 5, 6 };
	const bool bRepAccelerations[2] = { false, true };
	TRefCountPtr<FSnapshotPayload> Servers[2];
	for (int32 Index = 0; Index < 2; ++Index)
	{
		Servers[Index] = new FSnapshotPayload();
		Servers[Index]->PhysicsStepsPerSecond = 120;
		FSnapshotRecord& Record = AddRecord(*Servers[Index], 0, GetVehicleTypeId());
		Record.bHasMovement = true;
		FSnapshotMovement& Movement = Record.Movement;
		Movement.ServerFrame = 100 + Index;
		Movement.Location[0] = 12345 + 100 * Index;
		Movement.LinearVelocity[0] = 12000;
		Movement.Rotation[1] = 40000;
		Movement.bRepPhysics = true;
		Movement.TeleportSeq = TeleportSeqs[Index];
		Movement.bRepAcceleration = bRepAccelerations[Index];
		Movement.Acceleration[2] = bRepAccelerations[Index] ? -98000 : 0;
	}

	TRefCountPtr<FSnapshotPayload> Client;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FWire Wire;
		const FString What = FString::Printf(TEXT("Snapshot %d"), Index);
		TestTrue(What + TEXT(" write succeeds"), WriteSnapshot(*Servers[Index], Index > 0 ? Servers[0].GetReference() : nullptr, 1, Wire));
		Client = ReadSnapshot(Wire, Client.GetReference());
		if (!TestNotNull(What + TEXT(" read succeeds"), Client.GetReference()) || !TestEqual(What + TEXT(" record count"), Client->Records.Num(), 1))
		{
			return false;
		}
		const FSnapshotMovement& Expected = Servers[Index]->Records[0].Movement;
		const FSnapshotMovement& Actual = Client->Records[0].Movement;
		TestTrue(What + TEXT(" has movement"), Client->Records[0].bHasMovement);
		TestEqual(What + TEXT(" teleport sequence"), static_cast<int32>(Actual.TeleportSeq), static_cast<int32>(Expected.TeleportSeq));
		TestEqual(What + TEXT(" acceleration flag"), Actual.bRepAcceleration, Expected.bRepAcceleration);
		TestEqual(What + TEXT(" acceleration Z"), Actual.Acceleration[2], Expected.Acceleration[2]);
		TestEqual(What + TEXT(" location X"), Actual.Location[0], Expected.Location[0]);
		TestEqual(What + TEXT(" velocity X"), Actual.LinearVelocity[0], Expected.LinearVelocity[0]);
		TestEqual(What + TEXT(" rotation yaw"), Actual.Rotation[1], Expected.Rotation[1]);
		TestEqual(What + TEXT(" server frame"), Actual.ServerFrame, Expected.ServerFrame);
	}
	return true;
}

namespace UE::NetworkPhysics::SnapshotTests
{
	static FInputRelayRecord MakeRelayRecord(const uint32 SlotIndex, const uint32 TypeId, const int32 FirstFrame, const TArray<double>& Throttles)
	{
		FInputRelayRecord Record;
		Record.SlotIndex = SlotIndex;
		Record.TypeId = TypeId;
		Record.Inputs = MakeInputHistory(FirstFrame, Throttles);
		return Record;
	}

	/** How the reader of a relay sees each slot: the slot's type and generation */
	struct FRelayTestSlots
	{
		TMap<uint32, uint32> SlotTypes;
		TMap<uint32, uint8> SlotGenerations;

		explicit FRelayTestSlots(const TArray<FInputRelayRecord>& Records)
		{
			for (const FInputRelayRecord& Record : Records)
			{
				SlotTypes.Add(Record.SlotIndex, Record.TypeId);
				SlotGenerations.Add(Record.SlotIndex, Record.SlotGeneration);
			}
		}

		bool GetSlot(const uint32 SlotIndex, FInputRelaySlot& OutSlot) const
		{
			const uint32* TypeId = SlotTypes.Find(SlotIndex);
			if (!TypeId)
			{
				return false;
			}
			OutSlot.SlotGeneration = SlotGenerations.FindRef(SlotIndex);
			OutSlot.TypeId = *TypeId;
			OutSlot.QuantizationType = 0;
			return true;
		}
	};

	/** Returns -1 when the write fails */
	static int32 WriteInputRelay(TArray<FInputRelayRecord>& Records, const FRelayTestSlots& Slots, FWire& OutWire)
	{
		FNetBitWriter Writer(0);
		const int32 Result = Private::SerializeInputRelayForTest(Writer, Records
			, [&Slots](const uint32 SlotIndex, FInputRelaySlot& OutSlot) { return Slots.GetSlot(SlotIndex, OutSlot); });
		OutWire.NumBits = Writer.GetNumBits();
		OutWire.Bytes = TArray<uint8>(Writer.GetData(), static_cast<int32>(Writer.GetNumBytes()));
		return Writer.IsError() ? -1 : Result;
	}

	/** Returns the number of records that the read dropped */
	static int32 ReadInputRelay(const FWire& Wire, const FRelayTestSlots& Slots, TArray<FInputRelayRecord>& OutRecords)
	{
		FNetBitReader Reader(nullptr, Wire.Bytes.GetData(), Wire.NumBits);
		return Private::SerializeInputRelayForTest(Reader, OutRecords
			, [&Slots](const uint32 SlotIndex, FInputRelaySlot& OutSlot) { return Slots.GetSlot(SlotIndex, OutSlot); });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsInputRelayRoundTripTest, "System.Physics.NetworkPhysicsSnapshot.InputRelay.RoundTrip",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsInputRelayRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	FScopedInputOnlyType InputOnlyType;
	// Two types, the highest slot, and records with different first frames
	TArray<FInputRelayRecord> Server;
	Server.Add(MakeRelayRecord(0, GetVehicleTypeId(), 10, { 0.25, 0.25, 1.0 }));
	Server.Add(MakeRelayRecord(ANetworkPhysicsSnapshotReplicator::MaxSlots - 1, GetInputOnlyTypeId(), 20, { -1.0, 0.5 }));
	Server.Add(MakeRelayRecord(5, GetVehicleTypeId(), 30, { 0.0 }));
	const FRelayTestSlots Slots(Server);

	FWire Wire;
	TestEqual(TEXT("The write succeeds"), WriteInputRelay(Server, Slots, Wire), 0);
	TArray<FInputRelayRecord> Client;
	if (!TestEqual(TEXT("The read drops no record"), ReadInputRelay(Wire, Slots, Client), 0) || !TestEqual(TEXT("Record count"), Client.Num(), Server.Num()))
	{
		return false;
	}
	const int32 FirstFrames[] = { 10, 20, 30 };
	for (int32 Index = 0; Index < Server.Num(); ++Index)
	{
		const FString What = FString::Printf(TEXT("Record %d"), Index);
		TestEqual(What + TEXT(" slot"), Client[Index].SlotIndex, Server[Index].SlotIndex);
		TestEqual(What + TEXT(" type"), Client[Index].TypeId, Server[Index].TypeId);
		TestInputsEqual(*this, What, Server[Index].Inputs.Get(), Client[Index].Inputs.Get(), FirstFrames[Index], Server[Index].Inputs->GetHistorySize());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsInputRelayUnresolvedSlotTest, "System.Physics.NetworkPhysicsSnapshot.InputRelay.UnresolvedSlotDrops",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsInputRelayUnresolvedSlotTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	TArray<FInputRelayRecord> Server;
	Server.Add(MakeRelayRecord(1, GetVehicleTypeId(), 10, { 0.25, 1.0 }));
	Server.Add(MakeRelayRecord(2, GetVehicleTypeId(), 10, { -0.5 }));
	const FRelayTestSlots ServerSlots(Server);
	FWire Wire;
	TestEqual(TEXT("The write succeeds"), WriteInputRelay(Server, ServerSlots, Wire), 0);

	// A reader that cannot resolve the second slot keeps the first record
	FRelayTestSlots MissingSlot(Server);
	MissingSlot.SlotTypes.Remove(2);
	TArray<FInputRelayRecord> Client;
	TestEqual(TEXT("An unresolved slot drops its record"), ReadInputRelay(Wire, MissingSlot, Client), 1);
	if (TestEqual(TEXT("The record before it is read"), Client.Num(), 1))
	{
		TestInputsEqual(*this, TEXT("First record"), Server[0].Inputs.Get(), Client[0].Inputs.Get(), 10, 2);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsInputRelaySlotGenerationTest, "System.Physics.NetworkPhysicsSnapshot.InputRelay.SlotGenerationDrops",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsInputRelaySlotGenerationTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	// The server gave slot 2 to another object of the same type, and the client has not received the new slots
	TArray<FInputRelayRecord> Server;
	Server.Add(MakeRelayRecord(1, GetVehicleTypeId(), 10, { 0.25, 1.0 }));
	Server.Add(MakeRelayRecord(2, GetVehicleTypeId(), 10, { -0.5 }));
	Server[1].SlotGeneration = 3;
	const FRelayTestSlots ServerSlots(Server);
	FWire Wire;
	TestEqual(TEXT("The write succeeds"), WriteInputRelay(Server, ServerSlots, Wire), 0);

	FRelayTestSlots OlderSlots(Server);
	OlderSlots.SlotGenerations[2] = 2;
	TArray<FInputRelayRecord> Client;
	TestEqual(TEXT("A record for another object in the slot is dropped"), ReadInputRelay(Wire, OlderSlots, Client), 1);
	if (TestEqual(TEXT("The other record is read"), Client.Num(), 1))
	{
		TestEqual(TEXT("The read record's slot"), Client[0].SlotIndex, 1U);
	}

	Client.Reset();
	TestEqual(TEXT("A client with the new slots drops no record"), ReadInputRelay(Wire, ServerSlots, Client), 0);
	if (TestEqual(TEXT("Both records are read"), Client.Num(), 2))
	{
		TestEqual(TEXT("The slot generation is read"), static_cast<int32>(Client[1].SlotGeneration), 3);
		TestInputsEqual(*this, TEXT("Second record"), Server[1].Inputs.Get(), Client[1].Inputs.Get(), 10, 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsInputRelayEmptyTest, "System.Physics.NetworkPhysicsSnapshot.InputRelay.Empty",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsInputRelayEmptyTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	TArray<FInputRelayRecord> Server;
	const FRelayTestSlots Slots(Server);
	FWire Wire;
	TestEqual(TEXT("The write succeeds"), WriteInputRelay(Server, Slots, Wire), 0);
	TArray<FInputRelayRecord> Client;
	Client.Add(MakeRelayRecord(1, GetVehicleTypeId(), 10, { 1.0 }));
	TestEqual(TEXT("The read drops no record"), ReadInputRelay(Wire, Slots, Client), 0);
	TestEqual(TEXT("The read replaces the records"), Client.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNetworkPhysicsInputRelayCorruptTest, "System.Physics.NetworkPhysicsSnapshot.InputRelay.CorruptFailsRead",
	UE::NetworkPhysics::SnapshotTests::TestFlags)

bool FNetworkPhysicsInputRelayCorruptTest::RunTest(const FString& Parameters)
{
	using namespace UE::NetworkPhysics;
	using namespace UE::NetworkPhysics::SnapshotTests;

	TArray<FInputRelayRecord> NoRecords;
	const FRelayTestSlots Slots(NoRecords);
	auto ReadStream = [&Slots](FNetBitWriter& Writer, TArray<FInputRelayRecord>& OutRecords, bool& bOutReaderError)
	{
		FNetBitReader Reader(nullptr, Writer.GetData(), Writer.GetNumBits());
		const int32 NumDropped = UE::NetworkPhysics::Private::SerializeInputRelayForTest(Reader, OutRecords
			, [&Slots](const uint32 SlotIndex, FInputRelaySlot& OutSlot) { return Slots.GetSlot(SlotIndex, OutSlot); });
		bOutReaderError = Reader.IsError();
		return NumDropped;
	};
	{
		// A slot that the reader cannot resolve, with an empty record
		FNetBitWriter Writer(0);
		uint32 NumRecords = 1;
		Writer.SerializeIntPacked(NumRecords);
		uint32 SlotIndex = 3;
		Writer.SerializeBits(&SlotIndex, 6);
		uint32 SlotGeneration = 0;
		Writer.SerializeBits(&SlotGeneration, ANetworkPhysicsSnapshotReplicator::SlotGenerationBits);
		uint32 NumBits = 0;
		Writer.SerializeIntPacked(NumBits);
		TArray<FInputRelayRecord> Records;
		bool bReaderError = false;
		TestEqual(TEXT("An unresolved slot is dropped"), ReadStream(Writer, Records, bReaderError), 1);
		TestEqual(TEXT("A dropped record is not read"), Records.Num(), 0);
	}
	{
		// More records than the replicator has slots
		FNetBitWriter Writer(0);
		uint32 NumRecords = ANetworkPhysicsSnapshotReplicator::MaxSlots + 1;
		Writer.SerializeIntPacked(NumRecords);
		TArray<FInputRelayRecord> Records;
		bool bReaderError = false;
		TestTrue(TEXT("Too many records are dropped"), ReadStream(Writer, Records, bReaderError) > 0);
		TestTrue(TEXT("Too many records set the reader error"), bReaderError);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
