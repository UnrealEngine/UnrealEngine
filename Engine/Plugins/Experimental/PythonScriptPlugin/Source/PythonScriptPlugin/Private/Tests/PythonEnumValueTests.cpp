// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_PYTHON && WITH_EDITOR

#include "Containers/UnrealString.h"
#include "PyGenUtil.h"
#include "PyTest.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/UnrealType.h"

BEGIN_DEFINE_SPEC(
	FPythonEnumValueSpec,
	"Python.EnumValues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	const FProperty* EnumProp = nullptr;

	FString PythonizeEnumValue(const uint8 InValue) const
	{
		return PyGenUtil::PythonizeValue(EnumProp, &InValue);
	}
END_DEFINE_SPEC(FPythonEnumValueSpec)

void FPythonEnumValueSpec::Define()
{
	BeforeEach([this]()
	{
		EnumProp = FPyTestStruct::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FPyTestStruct, Enum));
		TestNotNull(TEXT("Enum property"), CastField<const FEnumProperty>(EnumProp));
	});

	It(TEXT("Names the entry of an exported value"), [this]()
	{
		TestEqual(TEXT("Value of One"), PythonizeEnumValue(static_cast<uint8>(EPyTestEnum::One)), FString(TEXT("PyTestEnum.ONE")));
		TestEqual(TEXT("Value of Two"), PythonizeEnumValue(static_cast<uint8>(EPyTestEnum::Two)), FString(TEXT("PyTestEnum.TWO")));
	});

	It(TEXT("Writes the number of the implicit _MAX value, which the Python enum doesn't define"), [this]()
	{
		TestEqual(TEXT("Value of _MAX"), PythonizeEnumValue(static_cast<uint8>(EPyTestEnum::Two) + 1), FString(TEXT("2")));
	});

	It(TEXT("Writes the number of a value without an entry"), [this]()
	{
		TestEqual(TEXT("Value without an entry"), PythonizeEnumValue(7), FString(TEXT("7")));
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_PYTHON && WITH_EDITOR
