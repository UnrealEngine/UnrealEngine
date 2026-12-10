// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LandscapeScriptUtils.h"
#include "LandscapeEditTypes.h"
#include "LandscapeLayerInfoObject.h"
#include "Math/Plane.h"
#include "Math/Quat.h"
#include "Math/Range.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Misc/AutomationTest.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Landscape::Tests::Private
{
	/** @return the text a script would get from a result, empty when the result holds no error */
	template<typename ValueType>
	static FString GetErrorText(const UE::Landscape::TValueOrScriptError<ValueType>& Result)
	{
		return Result.HasValue() ? FString() : Result.GetError().ToString();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLandscapeScriptUtilsFiniteValueTest,
	"Landscape.ScriptUtils.FiniteValue",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLandscapeScriptUtilsFiniteValueTest::RunTest(const FString& Parameters)
{
	// The predicate under test is the building block of the Validate functions
	using namespace UE::Landscape::Private;

	UTEST_TRUE("Float is finite", IsFiniteValue(0.5f));
	UTEST_FALSE("Float NaN", IsFiniteValue(std::numeric_limits<float>::quiet_NaN()));
	UTEST_FALSE("Double infinity", IsFiniteValue(std::numeric_limits<double>::infinity()));
	UTEST_TRUE("Integer is finite", IsFiniteValue(int32(7)));

	UTEST_TRUE("Vector is finite", IsFiniteValue(FVector(5.0, 5.0, 5.0)));
	// Assigned after construction: the vector constructor has its own NaN diagnostic, which logs an error in Debug builds
	FVector VectorWithInfiniteComponent = FVector::ZeroVector;
	VectorWithInfiniteComponent.Y = std::numeric_limits<double>::infinity();
	UTEST_FALSE("Vector with infinite component", IsFiniteValue(VectorWithInfiniteComponent));

	// The W component is assigned after construction: the plane constructor has its own NaN diagnostic
	FPlane PlaneWithInfiniteW(0.0, 0.0, 1.0, 0.0);
	PlaneWithInfiniteW.W = std::numeric_limits<double>::infinity();
	UTEST_TRUE("Plane is finite", IsFiniteValue(FPlane(0.0, 0.0, 1.0, 5.0)));
	UTEST_FALSE("Plane with infinite W", IsFiniteValue(PlaneWithInfiniteW));

	UTEST_TRUE("Color is finite", IsFiniteValue(FLinearColor::Red));
	UTEST_FALSE("Color with NaN component", IsFiniteValue(FLinearColor(0.0f, std::numeric_limits<float>::quiet_NaN(), 0.0f, 1.0f)));
	UTEST_FALSE("Color with infinite alpha", IsFiniteValue(FLinearColor(0.0f, 0.0f, 0.0f, std::numeric_limits<float>::infinity())));
	UTEST_TRUE("Quat is finite", IsFiniteValue(FQuat::Identity));
	UTEST_TRUE("Rotator is finite", IsFiniteValue(FRotator::ZeroRotator));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLandscapeScriptUtilsValidateTest,
	"Landscape.ScriptUtils.Validate",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLandscapeScriptUtilsValidateTest::RunTest(const FString& Parameters)
{
	using namespace UE::Landscape;
	using UE::Landscape::Tests::Private::GetErrorText;

	const float NaN = std::numeric_limits<float>::quiet_NaN();

	UTEST_TRUE("Finite quat is valid", ValidateArgFinite(FQuat::Identity, TEXTVIEW("InRotation")).HasValue());
	UTEST_TRUE("Integer is valid", ValidateArgFinite(int32(3), TEXTVIEW("InLODIndex")).HasValue());
	UTEST_EQUAL("NaN is an error", GetErrorText(ValidateArgFinite(NaN, TEXTVIEW("InOpacity"))), TEXT("[InvalidArgument:Arg] (InOpacity) Value: nan is not finite"));

	UTEST_TRUE("Float in range is valid", ValidateArgInRange(0.5f, FFloatRange::Inclusive(0.0f, 1.0f), TEXTVIEW("InOpacity")).HasValue());
	UTEST_TRUE("Float on inclusive bounds is valid", ValidateArgInRange(1.0f, FFloatRange::Inclusive(0.0f, 1.0f), TEXTVIEW("InOpacity")).HasValue()
		&& ValidateArgInRange(0.0f, FFloatRange::Inclusive(0.0f, 1.0f), TEXTVIEW("InOpacity")).HasValue());
	UTEST_TRUE("Integer in range is valid", ValidateArgInRange(int32(3), FInt32Range::Inclusive(0, 7), TEXTVIEW("InLODIndex")).HasValue());
	UTEST_TRUE("Unsigned 64-bit integer in range is valid", ValidateArgInRange(uint64(3), TRange<uint64>::AtLeast(1), TEXTVIEW("InCount")).HasValue());
	UTEST_TRUE("Any finite value is in a range without bounds", ValidateArgInRange(-1.0e9f, FFloatRange::All(), TEXTVIEW("InOffset")).HasValue());

	UTEST_EQUAL("NaN is the finite error from the range check",
		GetErrorText(ValidateArgInRange(NaN, FFloatRange::Inclusive(0.0f, 1.0f), TEXTVIEW("InOpacity"))), TEXT("[InvalidArgument:Arg] (InOpacity) Value: nan is not finite"));
	UTEST_EQUAL("NaN is the finite error from a range without bounds",
		GetErrorText(ValidateArgInRange(NaN, FFloatRange::All(), TEXTVIEW("InOffset"))), TEXT("[InvalidArgument:Arg] (InOffset) Value: nan is not finite"));
	UTEST_EQUAL("Float above range is an error",
		GetErrorText(ValidateArgInRange(1.5f, FFloatRange::Inclusive(0.0f, 1.0f), TEXTVIEW("InOpacity"))),
		TEXT("[InvalidArgument:Arg] (InOpacity) Value: 1.5, valid range: [0.0, 1.0]"));
	UTEST_EQUAL("Integer below range is an error",
		GetErrorText(ValidateArgInRange(int32(-1), FInt32Range::Inclusive(0, 7), TEXTVIEW("InLODIndex"))),
		TEXT("[InvalidArgument:Arg] (InLODIndex) Value: -1, valid range: [0, 7]"));
	UTEST_EQUAL("Float equal to the maximum of inverted bounds is an error",
		GetErrorText(ValidateArgInRange(0.0f, FFloatRange::Inclusive(1.0f, 0.0f), TEXTVIEW("InOpacity"))),
		TEXT("[InvalidArgument:Arg] (InOpacity) Value: 0.0, valid range: [1.0, 0.0]"));

	// An argument error keeps the argument name apart from the message
	const FSuccessOrScriptError AboveRange = ValidateArgInRange(1.5f, FFloatRange::Inclusive(0.0f, 1.0f), TEXTVIEW("InOpacity"));
	UTEST_TRUE("Error of a value out of range", AboveRange.HasError());
	UTEST_TRUE("Error of a value out of range is an argument error", AboveRange.GetError().IsArgError());
	UTEST_EQUAL("Argument name of the error", AboveRange.GetError().ArgName, TEXT("InOpacity"));
	UTEST_EQUAL("Message of the error", AboveRange.GetError().Message, TEXT("Value: 1.5, valid range: [0.0, 1.0]"));

	UTEST_TRUE("Float on minimum is valid", ValidateArgInRange(0.0f, FFloatRange::AtLeast(0.0f), TEXTVIEW("InFalloff")).HasValue());
	UTEST_TRUE("Integer on maximum is valid", ValidateArgInRange(int32(7), FInt32Range::AtMost(7), TEXTVIEW("InLODCount")).HasValue());
	UTEST_EQUAL("Float below minimum is an error",
		GetErrorText(ValidateArgInRange(-0.5f, FFloatRange::AtLeast(0.0f), TEXTVIEW("InFalloff"))), TEXT("[InvalidArgument:Arg] (InFalloff) Value: -0.5, minimum: 0.0"));
	UTEST_EQUAL("Integer above maximum is an error",
		GetErrorText(ValidateArgInRange(int32(8), FInt32Range::AtMost(7), TEXTVIEW("InLODCount"))), TEXT("[InvalidArgument:Arg] (InLODCount) Value: 8, maximum: 7"));
	UTEST_TRUE("Infinity is an error from the minimum check",
		GetErrorText(ValidateArgInRange(std::numeric_limits<float>::infinity(), FFloatRange::AtLeast(0.0f), TEXTVIEW("InRadius")))
			.StartsWith(TEXT("[InvalidArgument:Arg] (InRadius) Value: ")));
	UTEST_TRUE("Negative infinity is an error from the maximum check",
		GetErrorText(ValidateArgInRange(-std::numeric_limits<float>::infinity(), FFloatRange::AtMost(1.0f), TEXTVIEW("InRadius")))
			.StartsWith(TEXT("[InvalidArgument:Arg] (InRadius) Value: ")));
	UTEST_EQUAL("NaN is the finite error from the minimum check",
		GetErrorText(ValidateArgInRange(NaN, FFloatRange::AtLeast(0.0f), TEXTVIEW("InFalloff"))), TEXT("[InvalidArgument:Arg] (InFalloff) Value: nan is not finite"));

	UTEST_TRUE("Float above an exclusive minimum is valid", ValidateArgInRange(0.5f, FFloatRange::GreaterThan(0.0f), TEXTVIEW("InRadius")).HasValue());
	UTEST_EQUAL("Float on an exclusive minimum is an error",
		GetErrorText(ValidateArgInRange(0.0f, FFloatRange::GreaterThan(0.0f), TEXTVIEW("InRadius"))),
		TEXT("[InvalidArgument:Arg] (InRadius) Value: 0.0, must be greater than 0.0"));
	UTEST_EQUAL("Integer on an exclusive maximum is an error",
		GetErrorText(ValidateArgInRange(int32(7), FInt32Range::LessThan(7), TEXTVIEW("InLODIndex"))),
		TEXT("[InvalidArgument:Arg] (InLODIndex) Value: 7, must be less than 7"));
	UTEST_EQUAL("Float on the exclusive side of a half-open range is an error",
		GetErrorText(ValidateArgInRange(0.0f, FFloatRange(FFloatRange::BoundsType::Exclusive(0.0f), FFloatRange::BoundsType::Inclusive(1.0f)), TEXTVIEW("InOpacity"))),
		TEXT("[InvalidArgument:Arg] (InOpacity) Value: 0.0, valid range: (0.0, 1.0]"));
	UTEST_EQUAL("Float on the bounds of an exclusive range is an error",
		GetErrorText(ValidateArgInRange(1.0f, FFloatRange::Exclusive(0.0f, 1.0f), TEXTVIEW("InOpacity"))),
		TEXT("[InvalidArgument:Arg] (InOpacity) Value: 1.0, valid range: (0.0, 1.0)"));

	UTEST_TRUE("Different enum value is valid",
		ValidateArgNotEqual(ELandscapeToolTargetType::Heightmap, ELandscapeToolTargetType::Invalid, TEXTVIEW("InType")).HasValue());
	UTEST_TRUE("Different integer is valid", ValidateArgNotEqual(int32(3), INDEX_NONE, TEXTVIEW("InLayerIndex")).HasValue());
	UTEST_TRUE("Same integer is valid", ValidateArgEqual(int32(4), 4, TEXTVIEW("InChannelCount")).HasValue());
	UTEST_TRUE("Same vector is valid", ValidateArgEqual(FVector::OneVector, FVector(1.0), TEXTVIEW("InScale")).HasValue());

	UTEST_EQUAL("Same enum value is an error",
		GetErrorText(ValidateArgNotEqual(ELandscapeToolTargetType::Invalid, ELandscapeToolTargetType::Invalid, TEXTVIEW("InType"))),
		TEXT("[InvalidArgument:Arg] (InType) Value: Invalid is not allowed"));
	UTEST_EQUAL("Same integer is an error",
		GetErrorText(ValidateArgNotEqual(int32(INDEX_NONE), INDEX_NONE, TEXTVIEW("InLayerIndex"))), TEXT("[InvalidArgument:Arg] (InLayerIndex) Value: -1 is not allowed"));
	UTEST_EQUAL("Different integer is an error",
		GetErrorText(ValidateArgEqual(int32(3), 4, TEXTVIEW("InChannelCount"))), TEXT("[InvalidArgument:Arg] (InChannelCount) Value: 3, expected: 4"));

	ULandscapeLayerInfoObject* Object = NewObject<ULandscapeLayerInfoObject>();
	const ULandscapeLayerInfoObject* ConstObject = Object;
	const TObjectPtr<ULandscapeLayerInfoObject> ObjectPtr = Object;
	const TWeakObjectPtr<ULandscapeLayerInfoObject> WeakObjectPtr = Object;
#if WITH_EDITOR
	const FSuccessOrScriptError NotInAnyWorld = ValidateIsEditorWorld(Object);
	UTEST_TRUE("Object that is in no world is an error",
		GetErrorText(NotInAnyWorld).EndsWith(TEXT("is not in the editor world. PIE and preview worlds are not supported.")));
	UTEST_FALSE("Error of an object that is in no world is not an argument error", NotInAnyWorld.GetError().IsArgError());
	UTEST_TRUE("Null object is an error",
		GetErrorText(ValidateIsEditorWorld(nullptr)).EndsWith(TEXT("is not in the editor world. PIE and preview worlds are not supported.")));
#endif // WITH_EDITOR

	UTEST_TRUE("Pointer to an object is valid", ValidateArgNotNull(Object, TEXTVIEW("InLayerInfo")).HasValue());
	UTEST_TRUE("Pointer to a const object is valid", ValidateArgNotNull(ConstObject, TEXTVIEW("InLayerInfo")).HasValue());
	UTEST_TRUE("TObjectPtr to an object is valid", ValidateArgNotNull(ObjectPtr, TEXTVIEW("InLayerInfo")).HasValue());
	UTEST_TRUE("TWeakObjectPtr to an object is valid", ValidateArgNotNull(WeakObjectPtr, TEXTVIEW("InLayerInfo")).HasValue());

	const ULandscapeLayerInfoObject* NullObject = nullptr;
	UTEST_EQUAL("Null pointer is an error",
		GetErrorText(ValidateArgNotNull(NullObject, TEXTVIEW("InLayerInfo"))), TEXT("[InvalidArgument:Arg] (InLayerInfo) Value: None is not allowed"));
	UTEST_EQUAL("Null TObjectPtr is an error",
		GetErrorText(ValidateArgNotNull(TObjectPtr<ULandscapeLayerInfoObject>(), TEXTVIEW("InLayerInfo"))), TEXT("[InvalidArgument:Arg] (InLayerInfo) Value: None is not allowed"));
	UTEST_EQUAL("Null TWeakObjectPtr is an error",
		GetErrorText(ValidateArgNotNull(TWeakObjectPtr<ULandscapeLayerInfoObject>(), TEXTVIEW("InLayerInfo"))), TEXT("[InvalidArgument:Arg] (InLayerInfo) Value: None is not allowed"));

	// A destroyed object is only seen as null through a weak pointer : the other two still hold its address until it is garbage collected
	Object->MarkAsGarbage();
	UTEST_EQUAL("TWeakObjectPtr to a destroyed object is an error",
		GetErrorText(ValidateArgNotNull(WeakObjectPtr, TEXTVIEW("InDestroyedLayerInfo"))), TEXT("[InvalidArgument:Arg] (InDestroyedLayerInfo) Value: None is not allowed"));
	UTEST_TRUE("Pointer to a destroyed object is valid", ValidateArgNotNull(Object, TEXTVIEW("InDestroyedLayerInfo")).HasValue());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLandscapeScriptUtilsRaiseTest,
	"Landscape.ScriptUtils.Raise",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLandscapeScriptUtilsRaiseTest::RunTest(const FString& Parameters)
{
	using namespace UE::Landscape;

	// Nothing is reported until an error is raised
	const FSuccessOrScriptError NotFinite = ValidateArgFinite(std::numeric_limits<float>::quiet_NaN(), TEXTVIEW("InOpacity"));
	const TValueOrScriptError<int32> NoValue = FScriptError(TEXT("the value could not be found."));
	UTEST_TRUE("A result with an error holds no value", NotFinite.HasError() && !NotFinite.HasValue() && NoValue.HasError() && !NoValue.HasValue());

	UTEST_FALSE("A result without an error raises nothing", RaiseIfError(ValidateArgFinite(0.5f, TEXTVIEW("InOpacity"))));
	const TValueOrScriptError<int32> Value = MakeValue(3);
	UTEST_FALSE("A result with a value raises nothing", RaiseIfError(Value));
	UTEST_EQUAL("A result with a value holds it", Value.GetValue(), 3);

	// There is no script frame here, so each raise is an error in the log. A logged error counts against one expected pattern only,
	// so every pattern is a whole message.
	AddExpectedErrorPlain(TEXT("[InvalidArgument:Arg] (InOpacity) Value: nan is not finite"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("the value could not be found."), EAutomationExpectedErrorFlags::Contains, 2);

	UTEST_TRUE("A validation error is raised", RaiseIfError(NotFinite));
	UTEST_TRUE("The error of a value result is raised", RaiseIfError(NoValue));
	RaiseScriptError(TEXT("the value could not be found."));

	// An error passes from one result type to another, and the result it came from keeps it
	const TValueOrScriptError<int32> Source = FScriptError::ForArg(TEXTVIEW("InName"), TEXT("has no value"));
	const TValueOrScriptError<FString> Passed = Source;
	UTEST_EQUAL("A passed error keeps its text", Passed.GetError().ToString(), TEXT("[InvalidArgument:Arg] (InName) has no value"));
	UTEST_TRUE("The result an error was passed on from still holds it", Source.HasError());
	const FSuccessOrScriptError PassedFromValidation = FSuccessOrScriptError(NotFinite);
	const TValueOrScriptError<int32> PassedToValue = PassedFromValidation;
	UTEST_TRUE("A validation still holds its error after passing it on", PassedFromValidation.HasError() && PassedToValue.HasError());

	return true;
}

#if WITH_METADATA

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLandscapeScriptUtilsPropertyClampTest,
	"Landscape.ScriptUtils.PropertyClamp",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FLandscapeScriptUtilsPropertyClampTest::RunTest(const FString& Parameters)
{
	using namespace UE::Landscape;
	using UE::Landscape::Tests::Private::GetErrorText;

	const UClass* Class = ULandscapeLayerInfoObject::StaticClass();
	// Hardness is clamped to [0, 1], the tiling only has a minimum of 0.01 and the color mask has no clamp metadata
	const FName Hardness = ULandscapeLayerInfoObject::GetHardnessMemberName();
	const FName Tiling = ULandscapeLayerInfoObject::GetSplineFalloffModulationTilingMemberName();
	const FName ColorMask = ULandscapeLayerInfoObject::GetSplineFalloffModulationColorMaskMemberName();

	UTEST_TRUE("In range is valid", ValidateArgInPropertyRange(Class, Hardness, 0.5f, TEXTVIEW("InHardness")).HasValue());
	UTEST_TRUE("On bounds is valid", ValidateArgInPropertyRange(Class, Hardness, 0.0f, TEXTVIEW("InHardness")).HasValue()
		&& ValidateArgInPropertyRange(Class, Hardness, 1.0f, TEXTVIEW("InHardness")).HasValue());
	UTEST_TRUE("Float on a minimum that is not exact in binary is valid",
		ValidateArgInPropertyRange(Class, Tiling, 0.01f, TEXTVIEW("InTiling")).HasValue());
	UTEST_TRUE("No maximum is valid", ValidateArgInPropertyRange(Class, Tiling, 1.0e9f, TEXTVIEW("InTiling")).HasValue());
	UTEST_TRUE("No clamp metadata is valid", ValidateArgInPropertyRange(Class, ColorMask, 1000, TEXTVIEW("InColorMask")).HasValue());

	UTEST_EQUAL("Above maximum is an error", GetErrorText(ValidateArgInPropertyRange(Class, Hardness, 1.5f, TEXTVIEW("InHardness"))),
		TEXT("[InvalidArgument:Arg] (InHardness) Value: 1.5, valid range: [0.0, 1.0]"));
	UTEST_EQUAL("Below minimum is an error", GetErrorText(ValidateArgInPropertyRange(Class, Hardness, -0.5f, TEXTVIEW("InHardness"))),
		TEXT("[InvalidArgument:Arg] (InHardness) Value: -0.5, valid range: [0.0, 1.0]"));
	UTEST_EQUAL("Below a minimum with no maximum is an error", GetErrorText(ValidateArgInPropertyRange(Class, Tiling, 0.0f, TEXTVIEW("InTiling"))),
		TEXT("[InvalidArgument:Arg] (InTiling) Value: 0.0, minimum: 0.01"));
	UTEST_EQUAL("NaN is an error", GetErrorText(ValidateArgInPropertyRange(Class, Hardness, std::numeric_limits<float>::quiet_NaN(), TEXTVIEW("InHardness"))),
		TEXT("[InvalidArgument:Arg] (InHardness) Value: nan is not finite"));

	// Hardness is private, so the member pointer overload is reached through the script setter that uses it. There is no script frame
	// here, so each error a script setter raises is an error in the log
	AddExpectedErrorPlain(TEXT("[InvalidArgument:Arg] (InHardness) Value: 2.0, valid range: [0.0, 1.0]"), EAutomationExpectedErrorFlags::Contains, 1);
	ULandscapeLayerInfoObject* LayerInfo = NewObject<ULandscapeLayerInfoObject>();
	LayerInfo->SetHardness_Script(0.25f, /*bInModify = */false);
	UTEST_EQUAL("Member pointer finds the property and accepts a value in range", LayerInfo->GetHardness(), 0.25f);
	LayerInfo->SetHardness_Script(2.0f, /*bInModify = */false);
	UTEST_EQUAL("Member pointer finds the property and rejects a value out of range", LayerInfo->GetHardness(), 0.25f);

	// The other properties validated by member pointer are private too, so each is reached through its script setter
	AddExpectedErrorPlain(TEXT("[InvalidArgument:Arg] (InWeight) Value: 1.5, valid range: [0.0, 1.0]"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("[InvalidArgument:Arg] (InTiling) Value: 0.009, minimum: 0.01"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("[InvalidArgument:Arg] (InBias) Value: -1.0, minimum: 0.0"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("[InvalidArgument:Arg] (InScale) Value: -1.0, minimum: 0.0"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("[InvalidArgument:Arg] (InColor) Value: "), EAutomationExpectedErrorFlags::Contains, 1);

	LayerInfo->SetMinimumCollisionRelevanceWeight_Script(0.5f, /*bInModify = */false);
	LayerInfo->SetMinimumCollisionRelevanceWeight_Script(1.5f, /*bInModify = */false);
	UTEST_EQUAL("Minimum collision relevance weight keeps the last value in range", LayerInfo->GetMinimumCollisionRelevanceWeight(), 0.5f);

	LayerInfo->SetSplineFalloffModulationTiling_Script(0.01f, /*bInModify = */false);
	LayerInfo->SetSplineFalloffModulationTiling_Script(0.009f, /*bInModify = */false);
	UTEST_EQUAL("Tiling keeps the last value in range", LayerInfo->GetSplineFalloffModulationTiling(), 0.01f);

	LayerInfo->SetSplineFalloffModulationBias_Script(0.0f, /*bInModify = */false);
	LayerInfo->SetSplineFalloffModulationBias_Script(-1.0f, /*bInModify = */false);
	UTEST_EQUAL("Bias keeps the last value in range", LayerInfo->GetSplineFalloffModulationBias(), 0.0f);

	LayerInfo->SetSplineFalloffModulationScale_Script(1.0e30f, /*bInModify = */false);
	LayerInfo->SetSplineFalloffModulationScale_Script(-1.0f, /*bInModify = */false);
	UTEST_EQUAL("Scale has no maximum and keeps the last value in range", LayerInfo->GetSplineFalloffModulationScale(), 1.0e30f);

	LayerInfo->SetLayerUsageDebugColor_Script(FLinearColor::Red, /*bInModify = */false);
	LayerInfo->SetLayerUsageDebugColor_Script(FLinearColor(0.0f, std::numeric_limits<float>::quiet_NaN(), 0.0f, 1.0f), /*bInModify = */false);
	UTEST_TRUE("A color with a non-finite component is rejected", LayerInfo->GetLayerUsageDebugColor() == FLinearColor::Red);

	return true;
}

#endif // WITH_METADATA

#endif // WITH_DEV_AUTOMATION_TESTS
