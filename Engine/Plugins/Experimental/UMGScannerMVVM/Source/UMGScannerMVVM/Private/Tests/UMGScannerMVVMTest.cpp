// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Editor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "MVVMBlueprintViewEvent.h"
#include "MVVMEditorSubsystem.h"
#include "UMGScannerSubsystem.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "WHRefCache.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintFactory.h"
#include "Widgets/SWidget.h"

BEGIN_DEFINE_SPEC(
	FUMGScannerMVVMTest,
	"Editor.UMG.UMGScanner.MVVM",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter | EAutomationTestFlags::CriticalPriority)

/** A widget Blueprint whose view binds its button's OnClicked to SetRenderOpacity, compiled. */
UWidgetBlueprint* WidgetBlueprint = nullptr;
TStrongObjectPtr<UUserWidget> Screen;
TSharedPtr<SWidget> ScreenSlate;

/** The connections the scan lists on the screen's button. */
TArray<FUMGScannerConnection> ReadButtonConnections() const
{
	const FString Ref = UE::WidgetHelper::FWidgetRefCache::Get().GetOrAssignRef(ScreenSlate.ToSharedRef(), "t").ToString();
	const FUMGScannerActionList List = UUMGScannerSubsystem::Get()->GetActions(Ref);
	const FUMGScannerWidgetInfo* Button = List.Widgets.FindByPredicate([](const FUMGScannerWidgetInfo& Info)
	{
		return Info.Name == TOptional<FName>(TEXT("Btn"));
	});
	return Button ? Button->Connections : TArray<FUMGScannerConnection>();
}

END_DEFINE_SPEC(FUMGScannerMVVMTest)

void FUMGScannerMVVMTest::Define()
{
	BeforeEach([this]()
	{
		constexpr EBlueprintCompileOptions CompileOptions = EBlueprintCompileOptions::SkipSave | EBlueprintCompileOptions::SkipGarbageCollection;
		UMVVMEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/UMGScannerMVVMTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		UWidgetBlueprintFactory* Factory = NewObject<UWidgetBlueprintFactory>();
		Factory->ParentClass = UUserWidget::StaticClass();
		WidgetBlueprint = Cast<UWidgetBlueprint>(
			Factory->FactoryCreateNew(UWidgetBlueprint::StaticClass(), Package, TEXT("WBP_UMGScannerMVVM"), RF_Transient, nullptr, GWarn));
		UButton* Button = WidgetBlueprint->WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("Btn"));
		Button->bIsVariable = true;
		WidgetBlueprint->WidgetTree->RootWidget = Button;
		FKismetEditorUtilities::CompileBlueprint(WidgetBlueprint, CompileOptions);

		UMVVMBlueprintViewEvent* Event = Subsystem->AddEvent(WidgetBlueprint);
		FString PathError;
		Subsystem->SetEventPath(Event, Subsystem->ResolvePropertyPath(WidgetBlueprint, Button, TEXT("OnClicked"), PathError), false);
		Subsystem->SetEventDestinationPath(Event, Subsystem->ResolvePropertyPath(WidgetBlueprint, nullptr, TEXT("SetRenderOpacity"), PathError));
		FKismetEditorUtilities::CompileBlueprint(WidgetBlueprint, CompileOptions);

		// The view binds its events when the widget is constructed, which TakeWidget does.
		Screen.Reset(NewObject<UUserWidget>(GetTransientPackage(), WidgetBlueprint->GeneratedClass));
		Screen->Initialize();
		ScreenSlate = Screen->TakeWidget();
	});

	AfterEach([this]()
	{
		ScreenSlate.Reset();
		Screen.Reset();
		WidgetBlueprint = nullptr;
	});

	It("Lists a bound MVVM event on the widget it targets, and drops it once unbound", [this]()
	{
		auto HasClickEvent = [](const TArray<FUMGScannerConnection>& Connections)
		{
			return Connections.ContainsByPredicate([](const FUMGScannerConnection& Connection)
			{
				return Connection.Kind == EUMGScannerConnectionKind::EventBinding && Connection.Name == GET_MEMBER_NAME_CHECKED(UButton, OnClicked);
			});
		};
		TestTrue(TEXT("The button's OnClicked event is listed"), HasClickEvent(ReadButtonConnections()));

		Cast<UButton>(Screen->WidgetTree->FindWidget(TEXT("Btn")))->OnClicked.Clear();
		TestFalse(TEXT("Not listed once the delegate no longer holds it"), HasClickEvent(ReadButtonConnections()));
	});
}

#endif
