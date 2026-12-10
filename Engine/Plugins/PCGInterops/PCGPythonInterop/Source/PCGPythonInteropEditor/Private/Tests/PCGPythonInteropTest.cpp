// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGContext.h"
#include "PCGParamData.h"
#include "Data/PCGPointArrayData.h"
#include "Elements/PCGExecutePythonScript.h"
#include "Metadata/PCGMetadata.h"
#include "Tests/PCGTestsCommon.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"

#include "IPythonScriptPlugin.h"
#include "PythonScriptTypes.h"

#if WITH_EDITOR

/*
 * Tests for the typed dynamic pins of the Execute Python Script node.
 *
 * 1. NoPins: a script on a node without dynamic pins runs and emits nothing.
 * 2. ScalarPins: Double pins in and out, and an int that arrives as a float.
 * 3. ValuePins: Boolean, Name and Integer32 output pins.
 * 4. StructPins: Vector, Rotator, Quaternion and Transform pins, including full double precision.
 * 5. ListPins: a list becomes one entry per item, and Any pins take the item type.
 * 6. DataPins: point data arrives as a copy and the input stays untouched.
 * 7. Namespace: the script runs as the main module in a private namespace.
 * 8. ReservedLabels: the labels of the node's own pins cannot be taken by a dynamic pin.
 * 9. RejectedValues: a value that does not fit its pin is dropped without a crash.
 * 10. ScriptError: a script that raises emits nothing and leaves no generated names behind.
 */

namespace PCGPythonInterop
{
	static bool IsPythonAvailable(FAutomationTestBase& Test)
	{
		IPythonScriptPlugin* PythonPlugin = IPythonScriptPlugin::Get();
		if (!PythonPlugin || !PythonPlugin->IsPythonAvailable())
		{
			Test.AddWarning(TEXT("Python is not available, so the test was skipped."));
			return false;
		}

		return true;
	}

	static UPCGExecutePythonScriptSettings* MakeSettings(PCGTestsCommon::FTestData& TestData)
	{
		UPCGExecutePythonScriptSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGExecutePythonScriptSettings>(TestData);
		Settings->bMuteEditorToast = true;
		return Settings;
	}

	static FPCGDataTypeIdentifier ParamType(const EPCGMetadataTypes ValueType)
	{
		return UPCGPythonScriptSettingsBase::MakeAttributeSetPinType(ValueType);
	}

	static void AddPin(UPCGExecutePythonScriptSettings* Settings, const EPCGPinDirection Direction, const FName Label, const FPCGDataTypeIdentifier& Type)
	{
		FPCGPinProperties Properties = Settings->CreateDefaultDynamicPin(Direction);
		Properties.Label = Label;
		Properties.AllowedTypes = Type;
		Settings->GetMutableDynamicPinContainer(Direction)->AddPin(MoveTemp(Properties));
	}

	template <typename ValueType>
	static UPCGParamData* MakeParam(const FName Attribute, const ValueType& Value)
	{
		UPCGParamData* Param = NewObject<UPCGParamData>();
		Param->MutableMetadata()->CreateAttribute<ValueType>(Attribute, Value, true, false);
		Param->MutableMetadata()->AddEntry();
		return Param;
	}

	static void AddInput(PCGTestsCommon::FTestData& TestData, const FName Pin, UPCGData* Data)
	{
		FPCGTaggedData& Tagged = TestData.InputData.TaggedData.Emplace_GetRef();
		Tagged.Pin = Pin;
		Tagged.Data = Data;
	}

	/** Sets the script on the node and runs the element to completion. The caller reads the result from the returned context. */
	static TUniquePtr<FPCGContext> RunScript(PCGTestsCommon::FTestData& TestData, UPCGExecutePythonScriptSettings* Settings, const FString& Script)
	{
		Settings->SetPinDefaultValue(UPCGPythonScriptSettingsBase::ScriptSourcePinLabel, Script);

		const FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context = TestData.InitializeTestContext();
		while (!Element->Execute(Context.Get())) {}
		return Context;
	}

	static const UPCGData* FindOutput(const FPCGDataCollection& Collection, const FName Pin)
	{
		const TArray<FPCGTaggedData> OnPin = Collection.GetInputsByPin(Pin);
		return OnPin.IsEmpty() ? nullptr : OnPin[0].Data.Get();
	}

	/** Reads every entry of the attribute named after the pin from the data on that output pin. */
	template <typename ValueType>
	static bool ReadValues(const FPCGDataCollection& Collection, const FName Pin, TArray<ValueType>& OutValues)
	{
		const UPCGData* Data = FindOutput(Collection, Pin);
		if (!Data)
		{
			return false;
		}

		FPCGAttributePropertyInputSelector Selector;
		Selector.SetAttributeName(Pin);
		return PCGAttributeAccessorHelpers::ExtractAllValues(Data, Selector, OutValues, nullptr, EPCGAttributeAccessorFlags::StrictType, /*bQuiet=*/true);
	}

	/** Reads the first entry of the attribute named after the pin from the data on that output pin. */
	template <typename ValueType>
	static bool ReadFirst(const FPCGDataCollection& Collection, const FName Pin, ValueType& OutValue)
	{
		TArray<ValueType> Values;
		if (!ReadValues<ValueType>(Collection, Pin, Values) || Values.IsEmpty())
		{
			return false;
		}

		OutValue = Values[0];
		return true;
	}
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPythonInterop_NoPinsTest, FPCGTestBaseClass, "Plugins.PCG.PythonInterop.NoPins", PCGTestsCommon::TestFlags)

bool FPCGPythonInterop_NoPinsTest::RunTest(const FString& Parameters)
{
	using namespace PCGPythonInterop;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	PCGTestsCommon::FTestData TestData;
	UPCGExecutePythonScriptSettings* Settings = MakeSettings(TestData);
	Settings->GetMutableDynamicPinContainer(EPCGPinDirection::Input)->PinProperties.Reset();
	Settings->GetMutableDynamicPinContainer(EPCGPinDirection::Output)->PinProperties.Reset();

	const TUniquePtr<FPCGContext> Context = RunScript(TestData, Settings, TEXT("value = 1 + 1\n"));
	UTEST_NOT_NULL("The element produced a context", Context.Get());
	UTEST_TRUE("A script on a node without dynamic pins emits no data", Context->OutputData.TaggedData.IsEmpty());

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPythonInterop_ScalarPinsTest, FPCGTestBaseClass, "Plugins.PCG.PythonInterop.ScalarPins", PCGTestsCommon::TestFlags)

bool FPCGPythonInterop_ScalarPinsTest::RunTest(const FString& Parameters)
{
	using namespace PCGPythonInterop;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	PCGTestsCommon::FTestData TestData;
	UPCGExecutePythonScriptSettings* Settings = MakeSettings(TestData);
	AddPin(Settings, EPCGPinDirection::Input, TEXT("Scale"), ParamType(EPCGMetadataTypes::Double));
	AddPin(Settings, EPCGPinDirection::Input, TEXT("Count"), ParamType(EPCGMetadataTypes::Double));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("Doubled"), ParamType(EPCGMetadataTypes::Double));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("CountPlusHalf"), ParamType(EPCGMetadataTypes::Double));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("CountType"), ParamType(EPCGMetadataTypes::String));

	AddInput(TestData, TEXT("Scale"), MakeParam<double>(TEXT("Value"), 5.5));
	AddInput(TestData, TEXT("Count"), MakeParam<int32>(TEXT("Value"), 3));

	const TUniquePtr<FPCGContext> Context = RunScript(
		TestData,
		Settings,
			TEXT("Doubled = Scale * 2.0\n")
			TEXT("CountPlusHalf = Count + 0.5\n")
			TEXT("CountType = type(Count).__name__\n"));
	const FPCGDataCollection& Out = Context->OutputData;

	double Doubled = 0.0;
	UTEST_TRUE("The Doubled output pin holds a Double attribute", ReadFirst(Out, TEXT("Doubled"), Doubled));
	UTEST_EQUAL_TOLERANCE("A Double input is multiplied in Python and read back", Doubled, 11.0, UE_DOUBLE_SMALL_NUMBER);

	FString CountType;
	UTEST_TRUE("The CountType output pin holds a String attribute", ReadFirst(Out, TEXT("CountType"), CountType));
	UTEST_EQUAL("An int32 attribute on a Double pin arrives in Python as a float", CountType, FString(TEXT("float")));

	double CountPlusHalf = 0.0;
	UTEST_TRUE("The CountPlusHalf output pin holds a Double attribute", ReadFirst(Out, TEXT("CountPlusHalf"), CountPlusHalf));
	UTEST_EQUAL_TOLERANCE("The int32 input takes part in float arithmetic", CountPlusHalf, 3.5, UE_DOUBLE_SMALL_NUMBER);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPythonInterop_ValuePinsTest, FPCGTestBaseClass, "Plugins.PCG.PythonInterop.ValuePins", PCGTestsCommon::TestFlags)

bool FPCGPythonInterop_ValuePinsTest::RunTest(const FString& Parameters)
{
	using namespace PCGPythonInterop;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	PCGTestsCommon::FTestData TestData;
	UPCGExecutePythonScriptSettings* Settings = MakeSettings(TestData);
	AddPin(Settings, EPCGPinDirection::Output, TEXT("Flag"), ParamType(EPCGMetadataTypes::Boolean));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("Label"), ParamType(EPCGMetadataTypes::Name));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("Whole"), ParamType(EPCGMetadataTypes::Integer32));

	const TUniquePtr<FPCGContext> Context = RunScript(
		TestData,
		Settings,
			TEXT("Flag = True\n")
			TEXT("Label = 'Alpha'\n")
			TEXT("Whole = 7\n"));
	const FPCGDataCollection& Out = Context->OutputData;

	bool Flag = false;
	UTEST_TRUE("The Flag output pin holds a Boolean attribute", ReadFirst(Out, TEXT("Flag"), Flag));
	UTEST_TRUE("A Python True fills a Boolean pin", Flag);

	FName Label;
	UTEST_TRUE("The Label output pin holds a Name attribute", ReadFirst(Out, TEXT("Label"), Label));
	UTEST_EQUAL("A Python str fills a Name pin", Label, FName(TEXT("Alpha")));

	int32 Whole = 0;
	UTEST_TRUE("The Whole output pin holds an Integer32 attribute", ReadFirst(Out, TEXT("Whole"), Whole));
	UTEST_EQUAL("A Python int fills an Integer32 pin", Whole, 7);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPythonInterop_StructPinsTest, FPCGTestBaseClass, "Plugins.PCG.PythonInterop.StructPins", PCGTestsCommon::TestFlags)

bool FPCGPythonInterop_StructPinsTest::RunTest(const FString& Parameters)
{
	using namespace PCGPythonInterop;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	PCGTestsCommon::FTestData TestData;
	UPCGExecutePythonScriptSettings* Settings = MakeSettings(TestData);
	AddPin(Settings, EPCGPinDirection::Input, TEXT("Position"), ParamType(EPCGMetadataTypes::Vector));
	AddPin(Settings, EPCGPinDirection::Input, TEXT("Pose"), ParamType(EPCGMetadataTypes::Transform));
	AddPin(Settings, EPCGPinDirection::Input, TEXT("Turn"), ParamType(EPCGMetadataTypes::Rotator));
	AddPin(Settings, EPCGPinDirection::Input, TEXT("Orientation"), ParamType(EPCGMetadataTypes::Quaternion));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("Moved"), ParamType(EPCGMetadataTypes::Vector));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("PoseOut"), ParamType(EPCGMetadataTypes::Transform));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("TurnOut"), ParamType(EPCGMetadataTypes::Rotator));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("OrientationOut"), ParamType(EPCGMetadataTypes::Quaternion));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("Spun"), ParamType(EPCGMetadataTypes::Rotator));

	// A negative w is the same rotation as a positive w, but a trip through a Rotator would flip it. That is how the test sees the quaternion cross unchanged.
	const FQuat PoseRotation = FQuat(-0.1, -0.2, -0.3, -0.9).GetNormalized();
	const FTransform InputPose(PoseRotation, FVector(4.0, 5.0, 6.0), FVector(1.0, 1.0, 2.0));
	const FRotator InputTurn(12.3456789012345, -45.6789012345678, 78.9012345678901);
	const FQuat InputOrientation = FQuat(0.12345678901234, -0.23456789012345, 0.34567890123456, 0.9).GetNormalized();

	AddInput(TestData, TEXT("Position"), MakeParam<FVector>(TEXT("Value"), FVector(1.0, 2.0, 3.0)));
	AddInput(TestData, TEXT("Pose"), MakeParam<FTransform>(TEXT("Value"), InputPose));
	AddInput(TestData, TEXT("Turn"), MakeParam<FRotator>(TEXT("Value"), InputTurn));
	AddInput(TestData, TEXT("Orientation"), MakeParam<FQuat>(TEXT("Value"), InputOrientation));

	const TUniquePtr<FPCGContext> Context = RunScript(
		TestData,
		Settings,
			TEXT("Moved = unreal.Vector(Position.x + 1.0, Position.y, Position.z)\n")
			TEXT("PoseOut = Pose\n")
			TEXT("TurnOut = Turn\n")
			TEXT("OrientationOut = Orientation\n")
			TEXT("Spun = unreal.Rotator(10.0, 20.0, 30.0)\n"));
	const FPCGDataCollection& Out = Context->OutputData;

	FVector Moved = FVector::ZeroVector;
	UTEST_TRUE("The Moved output pin holds a Vector attribute", ReadFirst(Out, TEXT("Moved"), Moved));
	UTEST_EQUAL_TOLERANCE("A Vector input is read and rebuilt in Python", Moved, FVector(2.0, 2.0, 3.0), UE_SMALL_NUMBER);

	FTransform PoseOut;
	UTEST_TRUE("The PoseOut output pin holds a Transform attribute", ReadFirst(Out, TEXT("PoseOut"), PoseOut));
	UTEST_EQUAL_TOLERANCE("The Transform translation crosses unchanged", PoseOut.GetTranslation(), InputPose.GetTranslation(), UE_SMALL_NUMBER);
	UTEST_EQUAL_TOLERANCE("The Transform scale crosses unchanged", PoseOut.GetScale3D(), InputPose.GetScale3D(), UE_SMALL_NUMBER);
	TestEqual("The Transform rotation keeps its sign", PoseOut.GetRotation().W, PoseRotation.W, 1e-12);
	TestEqual("The Transform rotation keeps its x", PoseOut.GetRotation().X, PoseRotation.X, 1e-12);
	TestEqual("The Transform rotation keeps its y", PoseOut.GetRotation().Y, PoseRotation.Y, 1e-12);
	TestEqual("The Transform rotation keeps its z", PoseOut.GetRotation().Z, PoseRotation.Z, 1e-12);

	FRotator TurnOut = FRotator::ZeroRotator;
	UTEST_TRUE("The TurnOut output pin holds a Rotator attribute", ReadFirst(Out, TEXT("TurnOut"), TurnOut));
	TestEqual("A Rotator pitch keeps full double precision", TurnOut.Pitch, InputTurn.Pitch, 1e-12);
	TestEqual("A Rotator yaw keeps full double precision", TurnOut.Yaw, InputTurn.Yaw, 1e-12);
	TestEqual("A Rotator roll keeps full double precision", TurnOut.Roll, InputTurn.Roll, 1e-12);

	FQuat OrientationOut = FQuat::Identity;
	UTEST_TRUE("The OrientationOut output pin holds a Quaternion attribute", ReadFirst(Out, TEXT("OrientationOut"), OrientationOut));
	TestEqual("A Quaternion x keeps full double precision", OrientationOut.X, InputOrientation.X, 1e-12);
	TestEqual("A Quaternion y keeps full double precision", OrientationOut.Y, InputOrientation.Y, 1e-12);
	TestEqual("A Quaternion z keeps full double precision", OrientationOut.Z, InputOrientation.Z, 1e-12);
	TestEqual("A Quaternion w keeps full double precision", OrientationOut.W, InputOrientation.W, 1e-12);

	FRotator Spun = FRotator::ZeroRotator;
	UTEST_TRUE("The Spun output pin holds a Rotator attribute", ReadFirst(Out, TEXT("Spun"), Spun));
	UTEST_EQUAL_TOLERANCE("A Rotator built in Python maps roll, pitch and yaw to the right fields", Spun, FRotator(20.0, 30.0, 10.0), UE_SMALL_NUMBER);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPythonInterop_ListPinsTest, FPCGTestBaseClass, "Plugins.PCG.PythonInterop.ListPins", PCGTestsCommon::TestFlags)

bool FPCGPythonInterop_ListPinsTest::RunTest(const FString& Parameters)
{
	using namespace PCGPythonInterop;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	PCGTestsCommon::FTestData TestData;
	UPCGExecutePythonScriptSettings* Settings = MakeSettings(TestData);
	AddPin(Settings, EPCGPinDirection::Output, TEXT("Squares"), ParamType(EPCGMetadataTypes::Double));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("IntegerList"), FPCGDataTypeIdentifier(EPCGDataType::Any));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("MixedList"), FPCGDataTypeIdentifier(EPCGDataType::Any));

	const TUniquePtr<FPCGContext> Context = RunScript(
		TestData,
		Settings,
			TEXT("Squares = [n * n for n in range(4)]\n")
			TEXT("IntegerList = [1, 2, 3]\n")
			TEXT("MixedList = [1, 2.5]\n"));
	const FPCGDataCollection& Out = Context->OutputData;

	TArray<double> Squares;
	UTEST_TRUE("The Squares output pin holds a Double attribute", ReadValues(Out, TEXT("Squares"), Squares));
	UTEST_EQUAL("A list becomes one entry per item", Squares, TArray<double>({0.0, 1.0, 4.0, 9.0}));

	TArray<int64> IntegerList;
	UTEST_TRUE("The IntegerList output pin holds an Integer64 attribute", ReadValues(Out, TEXT("IntegerList"), IntegerList));
	UTEST_EQUAL("An Any pin takes the type of the list items", IntegerList, TArray<int64>({1, 2, 3}));

	TArray<double> MixedList;
	UTEST_TRUE("The MixedList output pin holds a Double attribute", ReadValues(Out, TEXT("MixedList"), MixedList));
	UTEST_EQUAL("A list that mixes ints and floats is a Double list", MixedList, TArray<double>({1.0, 2.5}));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPythonInterop_DataPinsTest, FPCGTestBaseClass, "Plugins.PCG.PythonInterop.DataPins", PCGTestsCommon::TestFlags)

bool FPCGPythonInterop_DataPinsTest::RunTest(const FString& Parameters)
{
	using namespace PCGPythonInterop;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	PCGTestsCommon::FTestData TestData;
	UPCGExecutePythonScriptSettings* Settings = MakeSettings(TestData);
	AddPin(Settings, EPCGPinDirection::Input, TEXT("Points"), FPCGDataTypeIdentifier(FPCGDataTypeInfoPoint::AsId()));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("PointCount"), ParamType(EPCGMetadataTypes::Integer64));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("PointsOut"), FPCGDataTypeIdentifier(FPCGDataTypeInfoPoint::AsId()));

	UPCGPointArrayData* InputPoints = NewObject<UPCGPointArrayData>();
	InputPoints->SetNumPoints(10);
	InputPoints->SetDensity(1.0f);
	AddInput(TestData, TEXT("Points"), InputPoints);

	const TUniquePtr<FPCGContext> Context = RunScript(
		TestData,
		Settings,
			TEXT("PointCount = Points.get_num_points()\n")
			TEXT("Points.set_density(0.25)\n")
			TEXT("PointsOut = Points\n"));
	const FPCGDataCollection& Out = Context->OutputData;

	int64 PointCount = 0;
	UTEST_TRUE("The PointCount output pin holds an Integer64 attribute", ReadFirst(Out, TEXT("PointCount"), PointCount));
	UTEST_EQUAL("The script sees every input point", PointCount, int64(10));

	const UPCGBasePointData* OutputPoints = Cast<UPCGBasePointData>(FindOutput(Out, TEXT("PointsOut")));
	UTEST_NOT_NULL("The PointsOut pin holds point data", OutputPoints);
	UTEST_TRUE("The script worked on a copy of the input", OutputPoints != InputPoints);
	UTEST_EQUAL_TOLERANCE("The copy carries the density the script set", OutputPoints->GetDensity(0), 0.25f, UE_SMALL_NUMBER);
	UTEST_EQUAL_TOLERANCE("The input data keeps its density", InputPoints->GetDensity(0), 1.0f, UE_SMALL_NUMBER);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPythonInterop_NamespaceTest, FPCGTestBaseClass, "Plugins.PCG.PythonInterop.Namespace", PCGTestsCommon::TestFlags)

bool FPCGPythonInterop_NamespaceTest::RunTest(const FString& Parameters)
{
	using namespace PCGPythonInterop;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	PCGTestsCommon::FTestData TestData;
	UPCGExecutePythonScriptSettings* Settings = MakeSettings(TestData);
	AddPin(Settings, EPCGPinDirection::Output, TEXT("ModuleName"), ParamType(EPCGMetadataTypes::String));

	const TUniquePtr<FPCGContext> Context = RunScript(TestData, Settings, TEXT("ModuleName = __name__\n"));

	FString ModuleName;
	UTEST_TRUE("The ModuleName output pin holds a String attribute", ReadFirst(Context->OutputData, TEXT("ModuleName"), ModuleName));
	UTEST_EQUAL("The script runs as the main module", ModuleName, FString(TEXT("__main__")));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPythonInterop_ReservedLabelsTest, FPCGTestBaseClass, "Plugins.PCG.PythonInterop.ReservedLabels", PCGTestsCommon::TestFlags)

bool FPCGPythonInterop_ReservedLabelsTest::RunTest(const FString& Parameters)
{
	using namespace PCGPythonInterop;

	PCGTestsCommon::FTestData TestData;
	const UPCGExecutePythonScriptSettings* Settings = MakeSettings(TestData);

	UTEST_TRUE("The script source pin label is reserved", Settings->IsDynamicPinLabelReserved(UPCGPythonScriptSettingsBase::ScriptSourcePinLabel));
	UTEST_TRUE("The execution dependency pin label is reserved", Settings->IsDynamicPinLabelReserved(PCGPinConstants::DefaultExecutionDependencyLabel));
	UTEST_FALSE("An ordinary label is not reserved", Settings->IsDynamicPinLabelReserved(TEXT("Scale")));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPythonInterop_RejectedValuesTest, FPCGTestBaseClass, "Plugins.PCG.PythonInterop.RejectedValues", PCGTestsCommon::TestFlags)

bool FPCGPythonInterop_RejectedValuesTest::RunTest(const FString& Parameters)
{
	using namespace PCGPythonInterop;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	AddExpectedMessage(TEXT("has a label that is not a valid attribute name"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	PCGTestsCommon::FTestData TestData;
	UPCGExecutePythonScriptSettings* Settings = MakeSettings(TestData);
	AddPin(Settings, EPCGPinDirection::Output, TEXT("Bad+Name"), ParamType(EPCGMetadataTypes::Double));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("StringForDouble"), ParamType(EPCGMetadataTypes::Double));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("FloatForInteger"), ParamType(EPCGMetadataTypes::Integer32));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("LongName"), ParamType(EPCGMetadataTypes::Name));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("Accepted"), ParamType(EPCGMetadataTypes::Double));

	const TUniquePtr<FPCGContext> Context = RunScript(
		TestData,
		Settings,
			TEXT("Bad_Name = 1.0\n")
			TEXT("StringForDouble = 'text'\n")
			TEXT("FloatForInteger = 1.5\n")
			TEXT("LongName = 'x' * 2000\n")
			TEXT("Accepted = 2.0\n"));
	const FPCGDataCollection& Out = Context->OutputData;

	UTEST_NULL("A label that is not a valid attribute name is rejected", FindOutput(Out, TEXT("Bad+Name")));
	UTEST_NULL("A str assigned to a Double pin is rejected", FindOutput(Out, TEXT("StringForDouble")));
	UTEST_NULL("A float assigned to an Integer32 pin is rejected", FindOutput(Out, TEXT("FloatForInteger")));
	UTEST_NULL("A str too long for a Name is rejected", FindOutput(Out, TEXT("LongName")));

	double Accepted = 0.0;
	UTEST_TRUE("A rejected pin does not stop the other pins from emitting", ReadFirst(Out, TEXT("Accepted"), Accepted));
	UTEST_EQUAL_TOLERANCE("The accepted pin keeps its value", Accepted, 2.0, UE_DOUBLE_SMALL_NUMBER);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGPythonInterop_ScriptErrorTest, FPCGTestBaseClass, "Plugins.PCG.PythonInterop.ScriptError", PCGTestsCommon::TestFlags)

bool FPCGPythonInterop_ScriptErrorTest::RunTest(const FString& Parameters)
{
	using namespace PCGPythonInterop;

	if (!IsPythonAvailable(*this))
	{
		return true;
	}

	// The traceback reaches the log as an error and the node reports the failure on the graph.
	AddExpectedError(TEXT("Traceback|File \"<|RuntimeError"), EAutomationExpectedErrorFlags::Contains, 0);

	PCGTestsCommon::FTestData TestData;
	UPCGExecutePythonScriptSettings* Settings = MakeSettings(TestData);
	AddPin(Settings, EPCGPinDirection::Input, TEXT("Scale"), ParamType(EPCGMetadataTypes::Double));
	AddPin(Settings, EPCGPinDirection::Output, TEXT("Doubled"), ParamType(EPCGMetadataTypes::Double));
	AddInput(TestData, TEXT("Scale"), MakeParam<double>(TEXT("Value"), 5.5));

	const TUniquePtr<FPCGContext> Context = RunScript(
		TestData,
		Settings,
			TEXT("Doubled = Scale * 2.0\n")
			TEXT("raise RuntimeError('pcg_test_failure')\n"));
	UTEST_NULL("A script that raises emits no data", FindOutput(Context->OutputData, TEXT("Doubled")));

	FPythonCommandEx Evaluate;
	Evaluate.ExecutionMode = EPythonCommandExecutionMode::EvaluateStatement;
	Evaluate.Command = TEXT("any(name.startswith('_pcg') or name in ('Scale', 'Doubled') for name in dir(__import__('__main__')))");
	UTEST_TRUE("The console can evaluate a statement", IPythonScriptPlugin::Get()->ExecPythonCommandEx(Evaluate));
	UTEST_EQUAL("A failed script leaves no generated or pin names in the console globals", Evaluate.CommandResult, FString(TEXT("False")));

	return true;
}

#endif // WITH_EDITOR
