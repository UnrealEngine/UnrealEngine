// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "WidgetBlueprintEditorSubsystem.h"
#include "WidgetAnalysisMVVMTestFixtures.h"
#include "WidgetAnalysisMVVMTestFlags.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "MVVMViewModelBase.h"
#include "UObject/Package.h"
#include "WidgetBlueprint.h"

BEGIN_DEFINE_SPEC(
	FWidgetAnalysisToolsMVVMTest,
	"System.Plugins.MVVM.WidgetAnalysis.Tools",
	WidgetAnalysisMVVMTest::Flags)

UWidgetBlueprint* TestBP = nullptr;
int32 TestCounter = 0;

END_DEFINE_SPEC(FWidgetAnalysisToolsMVVMTest)

void FWidgetAnalysisToolsMVVMTest::Define()
{
	BeforeEach([this]()
	{
		WidgetAnalysisMVVMTest::RegisterTestMountPoint();
	});
	AfterEach([this]()
	{
		TestBP = nullptr;
		WidgetAnalysisMVVMTest::UnregisterTestMountPoint();
	});




	Describe("Error paths: null required arguments", [this]()
	{


		It("GetViewModelConnectionMap(nullptr) returns a default-constructed result", [this]()
		{
			const FViewModelConnectionMapResult Result = UWidgetBlueprintEditorSubsystem::Get()->GetViewModelConnectionMap(TSubclassOf<UMVVMViewModelBase>(nullptr));
			TestEqual(TEXT("no Widgets"), Result.Widgets.Num(), 0);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
