// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IRemoteControlModule.h"
#include "Misc/AutomationTest.h"
#include "RCPropertyUtilities.h"
#include "RemoteControlTestData.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_EDITOR

#define GET_SETTER_TEST_PROP(PropName) URemoteControlSetterTestObject::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(URemoteControlSetterTestObject, PropName))
#define GET_SETTER_TEST_FUNC(FuncName) URemoteControlSetterTestObject::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(URemoteControlSetterTestObject, FuncName))

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRemoteControlFindSetterFunctionTest, "Plugins.RemoteControl.Setter.FindSetterFunction", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRemoteControlFindSetterFunctionTest::RunTest(const FString& Parameters)
{
	using namespace RemoteControlPropertyUtilities;

	constexpr bool bEmulatePackaged = true;
	UClass* TestClass = URemoteControlSetterTestObject::StaticClass();

	// Each property is queried in both modes, back and forth, since results are cached per mode
	// and one mode's setter must never be returned for the other.
	{
		FProperty* Property = GET_SETTER_TEST_PROP(MetadataOnlySetterValue);
		UFunction* MetadataSetter = GET_SETTER_TEST_FUNC(ApplyMetadataOnlySetterValue);

		TestEqual(TEXT("Editor lookup finds the BlueprintSetter."), FindSetterFunction(Property, TestClass), MetadataSetter);
		TestNull(TEXT("Emulated packaged lookup ignores the BlueprintSetter."), FindSetterFunction(Property, TestClass, bEmulatePackaged));
		TestEqual(TEXT("Editor lookup still finds the BlueprintSetter after an emulated packaged lookup."), FindSetterFunction(Property, TestClass), MetadataSetter);
	}

	{
		FProperty* Property = GET_SETTER_TEST_PROP(MetadataAndConventionSetterValue);
		UFunction* MetadataSetter = GET_SETTER_TEST_FUNC(ApplyMetadataAndConventionSetterValue);
		UFunction* ConventionSetter = GET_SETTER_TEST_FUNC(SetMetadataAndConventionSetterValue);

		TestEqual(TEXT("Emulated packaged lookup falls back to the setter naming convention."), FindSetterFunction(Property, TestClass, bEmulatePackaged), ConventionSetter);
		TestEqual(TEXT("Editor lookup prefers the BlueprintSetter over the naming convention."), FindSetterFunction(Property, TestClass), MetadataSetter);
		TestEqual(TEXT("Emulated packaged lookup still uses the naming convention after an editor lookup."), FindSetterFunction(Property, TestClass, bEmulatePackaged), ConventionSetter);
	}

	{
		FProperty* Property = GET_SETTER_TEST_PROP(ConventionSetterValue);
		UFunction* ConventionSetter = GET_SETTER_TEST_FUNC(SetConventionSetterValue);

		TestEqual(TEXT("Editor lookup finds the setter by naming convention."), FindSetterFunction(Property, TestClass), ConventionSetter);
		TestEqual(TEXT("Emulated packaged lookup finds the setter by naming convention."), FindSetterFunction(Property, TestClass, bEmulatePackaged), ConventionSetter);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRemoteControlPropertySupportsRawModificationTest, "Plugins.RemoteControl.Setter.PropertySupportsRawModification", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRemoteControlPropertySupportsRawModificationTest::RunTest(const FString& Parameters)
{
	constexpr bool bWithEditor = true;
	const IRemoteControlModule& RemoteControlModule = IRemoteControlModule::Get();
	TStrongObjectPtr<URemoteControlSetterTestObject> TestObject{ NewObject<URemoteControlSetterTestObject>() };
	UClass* TestClass = URemoteControlSetterTestObject::StaticClass();

	// Editor check first so the editor setter is already cached when the packaged check runs.
	FProperty* MetadataOnlyProperty = GET_SETTER_TEST_PROP(MetadataOnlySetterValue);
	TestTrue(TEXT("A BlueprintSetter makes the property editable in editor."), RemoteControlModule.PropertySupportsRawModification(MetadataOnlyProperty, TestObject.Get(), bWithEditor));
	TestFalse(TEXT("A BlueprintSetter doesn't make the property editable in packaged."), RemoteControlModule.PropertySupportsRawModification(MetadataOnlyProperty, TestObject.Get(), !bWithEditor));

	FProperty* MetadataAndConventionProperty = GET_SETTER_TEST_PROP(MetadataAndConventionSetterValue);
	TestTrue(TEXT("A BlueprintSetter with a conventional setter makes the property editable in editor."), RemoteControlModule.PropertySupportsRawModification(MetadataAndConventionProperty, TestObject.Get(), bWithEditor));
	TestTrue(TEXT("A BlueprintSetter with a conventional setter makes the property editable in packaged."), RemoteControlModule.PropertySupportsRawModification(MetadataAndConventionProperty, TestObject.Get(), !bWithEditor));

	FProperty* ConventionProperty = GET_SETTER_TEST_PROP(ConventionSetterValue);
	TestTrue(TEXT("A conventional setter makes the property editable in editor."), RemoteControlModule.PropertySupportsRawModification(ConventionProperty, TestObject.Get(), bWithEditor));
	TestTrue(TEXT("A conventional setter makes the property editable in packaged."), RemoteControlModule.PropertySupportsRawModification(ConventionProperty, TestObject.Get(), !bWithEditor));

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	TestFalse(TEXT("PropertySupportsRawModificationWithoutEditor ignores the BlueprintSetter."), RemoteControlModule.PropertySupportsRawModificationWithoutEditor(MetadataOnlyProperty, TestClass));
	TestTrue(TEXT("PropertySupportsRawModificationWithoutEditor finds the conventional setter."), RemoteControlModule.PropertySupportsRawModificationWithoutEditor(MetadataAndConventionProperty, TestClass));
	TestTrue(TEXT("PropertySupportsRawModificationWithoutEditor finds the conventional setter without BlueprintSetter."), RemoteControlModule.PropertySupportsRawModificationWithoutEditor(ConventionProperty, TestClass));
PRAGMA_ENABLE_DEPRECATION_WARNINGS

	return true;
}

#undef GET_SETTER_TEST_FUNC
#undef GET_SETTER_TEST_PROP

#endif // WITH_EDITOR
