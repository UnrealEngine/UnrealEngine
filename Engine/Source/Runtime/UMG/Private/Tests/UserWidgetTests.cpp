// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Blueprint/UserWidget.h"
#include "Extensions/UserWidgetExtension.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "../Animation/Tests/WidgetAnimationTeardownTestWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

// AddExtension is Blueprint callable and rejects a null or abstract extension class with a warning.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUserWidgetAddNullOrAbstractExtensionTest,
		"System.Engine.UMG.UserWidget.AddNullOrAbstractExtension",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FUserWidgetAddNullOrAbstractExtensionTest::RunTest(const FString& Parameters)
{
	AddExpectedMessage(TEXT("with a null or abstract extension class"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);

	TStrongObjectPtr<UWidgetAnimationTeardownTestWidget> UserWidget(NewObject<UWidgetAnimationTeardownTestWidget>(GetTransientPackage()));
	TestNull(TEXT("A null extension class is rejected"), UserWidget->AddExtension(nullptr));
	TestNull(TEXT("An abstract extension class is rejected"), UserWidget->AddExtension(UUserWidgetExtension::StaticClass()));
	TestEqual(TEXT("No extension is added"), UserWidget->GetExtensions(UUserWidgetExtension::StaticClass()).Num(), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
