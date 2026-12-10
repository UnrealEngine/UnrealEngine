// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetRegistry/AssetData.h"
#include "Blueprint/WidgetTree.h"
#include "Misc/AutomationTest.h"
#include "Templates/WidgetTemplateClass.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

// A palette entry for an unloaded widget blueprint whose asset can no longer be loaded (deleted or moved) creates no widget.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWidgetTemplateClassCreateFromUnloadableAssetTest,
	"Editor.UMG.Templates.WidgetTemplateClass.CreateFromUnloadableAsset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWidgetTemplateClassCreateFromUnloadableAssetTest::RunTest(const FString& Parameters)
{
	const FAssetData MissingAsset(
		FName(TEXT("/Engine/WidgetTemplateClassTest/MissingWidgetBlueprint")),
		FName(TEXT("/Engine/WidgetTemplateClassTest")),
		FName(TEXT("MissingWidgetBlueprint")),
		FTopLevelAssetPath(TEXT("/Script/UMGEditor"), TEXT("WidgetBlueprint")));

	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage(), NAME_None, RF_Transient);
	if (!TestNotNull(TEXT("Widget tree created"), Tree))
	{
		return false;
	}

	// Loading the missing asset can log a load warning, which is the expected outcome here.
	AddExpectedMessagePlain(TEXT("MissingWidgetBlueprint"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

	TSharedRef<FWidgetTemplateClass> Template = MakeShared<FWidgetTemplateClass>(MissingAsset, nullptr);
	TestNull(TEXT("No widget is created from an asset that cannot be loaded"), Template->Create(Tree));
	TestFalse(TEXT("The template still has no widget class"), Template->GetWidgetClass().IsValid());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
