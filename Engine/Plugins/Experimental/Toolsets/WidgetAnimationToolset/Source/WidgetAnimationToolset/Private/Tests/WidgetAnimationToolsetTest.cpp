// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/WidgetAnimation.h"
#include "Blueprint/UserWidget.h"
#include "Editor.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Tests/TestAssetSandbox.h"
#include "UObject/Package.h"
#include "WidgetAnimationToolset.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintEditor.h"
#include "WidgetBlueprintEditorSubsystem.h"

BEGIN_DEFINE_SPEC(FWidgetAnimationToolsetSpec, "AIAssistant.Toolsets.WidgetAnimationToolset.WidgetAnimationToolsetSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	// Where Widget Blueprint fixtures are created
	TUniquePtr<FTestAssetSandbox> Sandbox;
END_DEFINE_SPEC(FWidgetAnimationToolsetSpec)

void FWidgetAnimationToolsetSpec::Define()
{
	BeforeAll([this]()
	{
		Sandbox = MakeUnique<FTestAssetSandbox>(TEXT("WidgetAnimationToolsetSpecTemp"));
	});

	AfterAll([this]()
	{
		Sandbox.Reset();
	});

	It(TEXT("RemoveWidgetAnimation refreshes the animation list of an open Widget Blueprint editor"), [this]()
	{
		if (GIsBuildMachine || !FApp::CanEverRender())
		{
			AddInfo(TEXT("Skipping: opening a Widget Blueprint editor requires an active editor UI."));
			return;
		}

		UAssetEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
		if (!TestNotNull("AssetEditorSubsystem", Subsystem))
		{
			return;
		}

		const FString Name = FTestAssetSandbox::UniqueName(TEXT("WBP_RemoveAnimation"));
		UWidgetBlueprint* WidgetBlueprint = UWidgetBlueprintEditorSubsystem::CreateWidgetBlueprint(
			CreatePackage(*(Sandbox->Folder() / Name)), FName(*Name), BPTYPE_Normal, UUserWidget::StaticClass());
		if (!TestNotNull("WidgetBlueprint", WidgetBlueprint))
		{
			return;
		}

		ON_SCOPE_EXIT { Subsystem->CloseAllEditorsForAsset(WidgetBlueprint); };

		UWidgetAnimation* Animation = UWidgetAnimationToolset::CreateWidgetAnimation(WidgetBlueprint, TEXT("Anim")).Animation;
		Subsystem->OpenEditorForAsset(WidgetBlueprint);
		FWidgetBlueprintEditor* Editor = static_cast<FWidgetBlueprintEditor*>(Subsystem->FindEditorForAsset(WidgetBlueprint, /*bFocusIfOpen=*/false));
		if (!TestNotNull("Animation", Animation) || !TestNotNull("WidgetBlueprintEditor", Editor))
		{
			return;
		}

		int32 AnimationListUpdates = 0;
		const FDelegateHandle Handle = Editor->OnWidgetAnimationsUpdated.AddLambda([&AnimationListUpdates]() { ++AnimationListUpdates; });
		ON_SCOPE_EXIT { Editor->OnWidgetAnimationsUpdated.Remove(Handle); };

		TestTrue("removal succeeds", UWidgetAnimationToolset::RemoveWidgetAnimation(WidgetBlueprint, Animation));
		TestTrue("open editor's animation list was told to refresh", AnimationListUpdates > 0);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
