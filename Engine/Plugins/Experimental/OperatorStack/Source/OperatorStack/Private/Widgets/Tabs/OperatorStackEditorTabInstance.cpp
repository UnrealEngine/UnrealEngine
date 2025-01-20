// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/Tabs/OperatorStackEditorTabInstance.h"

#include "Contexts/OperatorStackEditorContext.h"
#include "Customizations/OperatorStackEditorStackCustomization.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "GameFramework/Actor.h"
#include "ILevelEditor.h"
#include "Items/OperatorStackEditorItem.h"
#include "Items/OperatorStackEditorObjectItem.h"
#include "Selection.h"
#include "Subsystems/OperatorStackEditorSubsystem.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SOperatorStackEditorWidget.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "OperatorStackEditorTabInstance"

FOperatorStackEditorTabInstance::FOperatorStackEditorTabInstance(const TSharedRef<ILevelEditor>& InLevelEditor)
	: LevelEditorWeak(InLevelEditor)
{
}

FOperatorStackEditorTabInstance::~FOperatorStackEditorTabInstance()
{
	UnbindDelegates();
	UnregisterTab();
}

TSharedPtr<SDockTab> FOperatorStackEditorTabInstance::InvokeTab()
{
	const TSharedPtr<ILevelEditor> LevelEditor = LevelEditorWeak.Pin();

	if (!LevelEditor.IsValid())
	{
		return nullptr;
	}

	const TSharedPtr<FTabManager> TabManager = LevelEditor->GetTabManager();

	if (!TabManager.IsValid())
	{
		return nullptr;
	}

	TSharedPtr<SDockTab> Tab = TabManager->TryInvokeTab(UOperatorStackEditorSubsystem::TabId);

	if (Tab.IsValid())
	{
		Tab->ActivateInParent(ETabActivationCause::SetDirectly);
		Tab->DrawAttention();
	}

	return Tab;
}

bool FOperatorStackEditorTabInstance::CloseTab()
{
	const TSharedPtr<ILevelEditor> LevelEditor = LevelEditorWeak.Pin();

	if (!LevelEditor.IsValid())
	{
		return false;
	}

	const TSharedPtr<FTabManager> TabManager = LevelEditor->GetTabManager();

	if (!TabManager.IsValid())
	{
		return false;
	}

	const TSharedPtr<SDockTab> Tab = TabManager->FindExistingLiveTab(UOperatorStackEditorSubsystem::TabId);

	if (Tab.IsValid())
	{
		return Tab->RequestCloseTab();
	}

	return false;
}

bool FOperatorStackEditorTabInstance::RefreshTab(UObject* InContext, bool bInForce)
{
	const TSharedPtr<ILevelEditor> LevelEditor = LevelEditorWeak.Pin();
	if (!LevelEditor.IsValid())
	{
		return false;
	}

	const UTypedElementSelectionSet* SelectionSet = LevelEditor->GetElementSelectionSet();
	if (!SelectionSet)
	{
		return false;
	}

	const UWorld* ContextWorld = InContext->GetWorld();
	if (LevelEditor->GetWorld() != ContextWorld)
	{
		return false;
	}

	if (bInForce)
	{
		OnSelectionSetChanged(SelectionSet);
	}
	else
	{
		const TSharedPtr<SOperatorStackEditorWidget> Widget = GetOperatorStackEditorWidget();
		if (!Widget.IsValid())
		{
			return false;
		}

		const FOperatorStackEditorContextPtr Context = Widget->GetContext();
		if (!Context.IsValid())
		{
			return false;
		}

		const AActor* ContextActor = InContext->GetTypedOuter<AActor>();
		if (!ContextActor)
		{
			return false;
		}

		const TArray<UObject*> SelectedObjects = SelectionSet->GetSelectedObjects();
		if (!SelectedObjects.Contains(ContextActor) && !SelectedObjects.Contains(InContext))
		{
			return false;
		}

		Widget->RefreshContext();
	}
	
	return true;
}

bool FOperatorStackEditorTabInstance::FocusTab(const UObject* InContext, FName InIdentifier)
{
	const TSharedPtr<ILevelEditor> LevelEditor = LevelEditorWeak.Pin();
	if (!LevelEditor.IsValid())
	{
		return false;
	}

	if (LevelEditor->GetWorld() != InContext->GetWorld())
	{
		return false;
	}

	InvokeTab();

	if (!InIdentifier.IsNone())
	{
		if (const TSharedPtr<SOperatorStackEditorWidget> Widget = GetOperatorStackEditorWidget())
		{
			Widget->SetActiveCustomization(InIdentifier);
		}
	}

	return true;
}

TSharedPtr<SOperatorStackEditorWidget> FOperatorStackEditorTabInstance::GetOperatorStackEditorWidget() const
{
	TSharedPtr<SOperatorStackEditorWidget> Widget;

	if (WidgetIdentifier == INDEX_NONE)
	{
		return Widget;
	}

	if (UOperatorStackEditorSubsystem* Subsystem = UOperatorStackEditorSubsystem::Get())
	{
		Widget = Subsystem->FindWidget(WidgetIdentifier);
	}

	return Widget;
}

bool FOperatorStackEditorTabInstance::RegisterTab()
{
	const TSharedPtr<ILevelEditor> LevelEditor = LevelEditorWeak.Pin();

	if (!LevelEditor.IsValid())
	{
		return false;
	}

	const TSharedPtr<FTabManager> TabManager = LevelEditor->GetTabManager();

	if (!TabManager.IsValid())
	{
		return false;
	}

	static const FText DisplayNameText = LOCTEXT("OperatorStackTabName", "Operator Stack");

	TabManager->RegisterTabSpawner(
		UOperatorStackEditorSubsystem::TabId,
		FOnSpawnTab::CreateSP(this, &FOperatorStackEditorTabInstance::OnSpawnTab)
	)
	.SetDisplayNameAttribute(DisplayNameText)
	.SetDisplayName(DisplayNameText)
	.SetGroup(WorkspaceMenu::GetMenuStructure().GetLevelEditorCategory())
	.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.UserDefinedStruct"));

	// To auto-invoke tab
	UnbindDelegates();
	BindDelegates();

	return true;
}

TSharedRef<SDockTab> FOperatorStackEditorTabInstance::OnSpawnTab(const FSpawnTabArgs& InArgs)
{
	const TSharedPtr<ILevelEditor> LevelEditor = LevelEditorWeak.Pin();
	UOperatorStackEditorSubsystem* Subsystem = UOperatorStackEditorSubsystem::Get();

	check(!!Subsystem)
	check(LevelEditor.IsValid())

	const TSharedRef<SOperatorStackEditorWidget> Widget = Subsystem->GenerateWidget();
	WidgetIdentifier = Widget->GetPanelId();

	OnSelectionSetChanged(LevelEditor->GetElementSelectionSet());

	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSPLambda(this, [this](float)
	{
		const UOperatorStackEditorSubsystem* Subsystem = UOperatorStackEditorSubsystem::Get();
		const TSharedPtr<SOperatorStackEditorWidget> Widget = GetOperatorStackEditorWidget();
		
		if (Subsystem && Widget)
		{
			Subsystem->OnOperatorStackSpawnedDelegate.Broadcast(Widget.ToSharedRef());
		}

		return false;
	}), 0);

	return SNew(SDockTab)
		.TabRole(ETabRole::PanelTab)
		.Content()
		[
			Widget
		];
}

void FOperatorStackEditorTabInstance::OnSelectionSetChanged(const UTypedElementSelectionSet* InSelection)
{
	if (!InSelection || !LevelEditorWeak.IsValid())
	{
		return;
	}
	
	const TArray<UObject*> SelectedObjects = InSelection->GetSelectedObjects();

	TSharedPtr<SOperatorStackEditorWidget> Widget = GetOperatorStackEditorWidget();

	TArray<FOperatorStackEditorItemPtr> SelectedItems;
	Algo::Transform(SelectedObjects, SelectedItems, [](UObject* InObject)
	{
		return MakeShared<FOperatorStackEditorObjectItem>(InObject);
	});
	const FOperatorStackEditorContext Context(SelectedItems);

	if (!Widget.IsValid())
	{
		// Invoke tab
		const UOperatorStackEditorSubsystem* Subsystem = UOperatorStackEditorSubsystem::Get();

		check(!!Subsystem)

		bool bInvokeTab = !Subsystem->ForEachCustomization([this, &Context](UOperatorStackEditorStackCustomization* InCustomization)->bool
		{
			if (InCustomization && InCustomization->ShouldFocusCustomization(Context))
			{
				return false;
			}
				
			return true;
		});

		if (bInvokeTab)
		{
			InvokeTab();
			Widget = GetOperatorStackEditorWidget();
		}
	}

	if (Widget.IsValid())
	{
		Widget->SetContext(Context);
	}
}

void FOperatorStackEditorTabInstance::OnSelectionChanged(UObject* InSelectionObject)
{
	if (const USelection* Selection = Cast<USelection>(InSelectionObject))
	{
		OnSelectionSetChanged(Selection->GetElementSelectionSet());
	}
}

bool FOperatorStackEditorTabInstance::UnregisterTab()
{
	const TSharedPtr<ILevelEditor> LevelEditor = LevelEditorWeak.Pin();

	if (!LevelEditor.IsValid())
	{
		return false;
	}

	const TSharedPtr<FTabManager> TabManager = LevelEditor->GetTabManager();

	if (!TabManager.IsValid())
	{
		return false;
	}

	return TabManager->UnregisterTabSpawner(UOperatorStackEditorSubsystem::TabId);
}

void FOperatorStackEditorTabInstance::BindDelegates()
{
	const TSharedPtr<ILevelEditor> LevelEditor = LevelEditorWeak.Pin();

	if (!LevelEditor.IsValid())
	{
		return;
	}

	LevelEditor->GetMutableElementSelectionSet()->OnChanged().AddSP(this, &FOperatorStackEditorTabInstance::OnSelectionSetChanged);
	USelection::SelectionChangedEvent.AddSP(this, &FOperatorStackEditorTabInstance::OnSelectionChanged);
}

void FOperatorStackEditorTabInstance::UnbindDelegates()
{
	const TSharedPtr<ILevelEditor> LevelEditor = LevelEditorWeak.Pin();

	if (!LevelEditor.IsValid())
	{
		return;
	}

	LevelEditor->GetMutableElementSelectionSet()->OnChanged().RemoveAll(this);
	USelection::SelectionChangedEvent.RemoveAll(this);
}

#undef LOCTEXT_NAMESPACE