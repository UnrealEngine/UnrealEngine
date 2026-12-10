// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CommonUILibrary.h"
#include "Components/Spacer.h"
#include "Components/VerticalBox.h"
#include "UObject/Package.h"

// FindParentWidgetOfType is BlueprintCallable and Type can be left unset; IsA(nullptr) is not allowed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommonUILibraryFindParentWidgetOfTypeNullTypeTest, "CommonUI.Library.CommonUILibrary.FindParentWidgetOfTypeNullType",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FCommonUILibraryFindParentWidgetOfTypeNullTypeTest::RunTest(const FString& Parameters)
{
	UVerticalBox* Box = NewObject<UVerticalBox>(GetTransientPackage());
	USpacer* Spacer = NewObject<USpacer>(GetTransientPackage());
	Box->AddChild(Spacer);

	TestTrue(TEXT("Control: a parent of a valid type is found"), UCommonUILibrary::FindParentWidgetOfType(Spacer, UVerticalBox::StaticClass()) == Box);
	TestNull(TEXT("A null type finds nothing"), UCommonUILibrary::FindParentWidgetOfType(Spacer, nullptr));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
