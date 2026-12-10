// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Blueprint/UserWidget.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/ScopeExit.h"
#include "MVVMBlueprintView.h"
#include "MVVMBlueprintViewModelContext.h"
#include "MVVMDeveloperProjectSettings.h"
#include "MVVMEditorSubsystem.h"
#include "MVVMGameSubsystem.h"
#include "Tests/MVVMEditorTestHelpers.h"
#include "Tests/MVVMViewBlueprintPreCompileTest.h"
#include "UObject/Package.h"
#include "View/MVVMView.h"
#include "View/MVVMViewClass.h"
#include "Widgets/SWidget.h"

#if WITH_AUTOMATION_WORKER

/**
 * A view with a global viewmodel source initializes its sources when the game instance has no UMVVMGameSubsystem;
 * the optional source is left unset.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMViewGlobalViewModelWithoutGameSubsystemTest, "System.Plugins.MVVM.View.GlobalViewModelWithoutGameSubsystem", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMVVMViewGlobalViewModelWithoutGameSubsystemTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Private::EditorTestHelpers;
	UMVVMEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("MVVM editor subsystem"), Subsystem))
	{
		return false;
	}
	UWidgetBlueprint* WidgetBlueprint = CreateWidgetBlueprintWithImage(TEXT("WBP_ViewGlobalViewModel"));
	if (!TestNotNull(TEXT("Widget blueprint"), WidgetBlueprint))
	{
		return false;
	}
	ON_SCOPE_EXIT{ ReleaseWidgetBlueprint(WidgetBlueprint); };

	// The project settings may not allow the global collection creation type (it is a private config set): allow it for the test.
	const FSetProperty* AllowedCreationTypeProperty = FindFProperty<FSetProperty>(UMVVMDeveloperProjectSettings::StaticClass(), TEXT("AllowedContextCreationType"));
	if (!TestNotNull(TEXT("AllowedContextCreationType property"), AllowedCreationTypeProperty))
	{
		return false;
	}
	TSet<EMVVMBlueprintViewModelContextCreationType>* AllowedCreationTypes = AllowedCreationTypeProperty->ContainerPtrToValuePtr<TSet<EMVVMBlueprintViewModelContextCreationType>>(GetMutableDefault<UMVVMDeveloperProjectSettings>());
	bool bGlobalCreationTypeAlreadyAllowed = false;
	AllowedCreationTypes->Add(EMVVMBlueprintViewModelContextCreationType::GlobalViewModelCollection, &bGlobalCreationTypeAlreadyAllowed);
	ON_SCOPE_EXIT
	{
		if (!bGlobalCreationTypeAlreadyAllowed)
		{
			AllowedCreationTypes->Remove(EMVVMBlueprintViewModelContextCreationType::GlobalViewModelCollection);
		}
	};

	Subsystem->RequestView(WidgetBlueprint);
	const FGuid ViewModelId = Subsystem->AddViewModel(WidgetBlueprint, UMVVMViewBlueprintPreCompileTestViewModel::StaticClass());
	UMVVMBlueprintView* View = Subsystem->GetView(WidgetBlueprint);
	FMVVMBlueprintViewModelContext* Context = View ? View->FindViewModel(ViewModelId) : nullptr;
	if (!TestNotNull(TEXT("Viewmodel context"), Context))
	{
		return false;
	}
	const FName ViewModelName = Context->GetViewModelName();
	Context->CreationType = EMVVMBlueprintViewModelContextCreationType::GlobalViewModelCollection;
	Context->GlobalViewModelIdentifier = TEXT("ViewGlobalViewModelTest");
	Context->bGlobalViewModelCollectionUpdate = true;
	// Optional: a missing instance is not an error. The collection lookup is still performed.
	Context->bOptional = true;
	// Without bindings, the view is only created when requested.
	View->GetSettings()->bCreateViewWithoutBindings = true;
	// The widget is created without a player context: let it initialize (and create its view) anyway.
	WidgetBlueprint->bCanCallInitializedWithoutPlayerContext = true;
	FKismetEditorUtilities::CompileBlueprint(WidgetBlueprint, EBlueprintCompileOptions::SkipSave | EBlueprintCompileOptions::SkipGarbageCollection);
	UClass* WidgetClass = WidgetBlueprint->GeneratedClass;
	if (!TestNotNull(TEXT("Generated class"), WidgetClass))
	{
		return false;
	}

	// A game world whose game instance is not initialized: GetSubsystem<UMVVMGameSubsystem>() returns null.
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("ViewGlobalViewModelWorld")));
	ON_SCOPE_EXIT
	{
		World->SetGameInstance(nullptr);
		World->DestroyWorld(false);
	};

	// Create the widget before the game instance is set, so the widget is outered to the world (UUserWidget::GetWorld() returns it).
	UUserWidget* UserWidget = CreateWidget<UUserWidget>(World, WidgetClass);
	if (!TestNotNull(TEXT("User widget"), UserWidget))
	{
		return false;
	}
	UGameInstance* GameInstance = NewObject<UGameInstance>(GEngine);
	World->SetGameInstance(GameInstance);
	if (!TestTrue(TEXT("The widget's world is the test world"), UserWidget->GetWorld() == World)
		|| !TestNull(TEXT("The game subsystem does not exist"), GameInstance->GetSubsystem<UMVVMGameSubsystem>()))
	{
		return false;
	}

	// Constructing the widget initializes the view and its sources.
	TSharedRef<SWidget> SlateWidget = UserWidget->TakeWidget();
	UMVVMView* MVVMView = UserWidget->GetExtension<UMVVMView>();
	if (TestNotNull(TEXT("The widget has a view"), MVVMView) && TestNotNull(TEXT("The view has a view class"), MVVMView->GetViewClass()))
	{
		TestEqual(TEXT("The view class has the global source"), MVVMView->GetViewClass()->GetSources().Num(), 1);
		TestTrue(TEXT("The sources are initialized"), MVVMView->AreSourcesInitialized());
		TestNull(TEXT("The optional global source is not set"), MVVMView->GetViewModel(ViewModelName).GetObject());
	}
	UserWidget->ReleaseSlateResources(true);
	return true;
}

#endif // WITH_AUTOMATION_WORKER
