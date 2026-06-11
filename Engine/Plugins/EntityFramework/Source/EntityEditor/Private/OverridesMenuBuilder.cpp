//  Copyright Epic Games, Inc. All Rights Reserved.

#include "OverridesMenuBuilder.h"

#include "CardLayoutCvar.h"
#include "Editor/UnrealEdEngine.h"
#include "EntityDetailsDisplayManager.h"
#include "InstanceDataObjectFixupToolModule.h"
#include "PropertyPath.h"
#include "ToolMenuSection.h"
#include "ToolMenus.h"
#include "ScopedTransaction.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Components/EntityComponentCommands.h"
#include "EntityEditorUtils/PropertyPathHelpers.h"
#include "SceneGraphEditorUtil.h"
#include "Subsystems/PropertyVisibilityOverrideSubsystem.h"
#include "UnrealEdGlobals.h"
#include "UObject/OverridableManager.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/OverrideEventHelper.h"

#define LOCTEXT_NAMESPACE "OverridesMenuBuilder"

static bool bEnableResetToDefault = false;

static FAutoConsoleVariableRef CVarGuardBandMultiplier(
	TEXT("DetailsPanel.Overrides.EnableResetToDefault"),
	bEnableResetToDefault,
	TEXT("Enable the menu entry to only reset an overriden value back to default without clearing the override."));

static bool bEnableDataRecoveryTool = false;


static FAutoConsoleVariableRef CVarEnableDataRecoveryTool(
	TEXT("IDO.EnableDataRecoveryTool"),
	bEnableDataRecoveryTool,
	TEXT("Enable the menu entry to fixup unknown properties in the data recovery tool."),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
		{
			if (bEnableDataRecoveryTool)
			{
				FInstanceDataObjectFixupToolModule::Get().RegisterTabSpawners();
			}
			else
			{
				FInstanceDataObjectFixupToolModule::Get().UnregisterTabSpawners();
			}
		}));


FOverridesMenuBuilder::FOnClearOverrideRequested FOverridesMenuBuilder::OnClearOverrideRequestedEvent;

FOverridesMenuBuilder::FOverridesMenuBuilder(bool bInIsCategoryOverride, TWeakObjectPtr<UObject> InObject, const TWeakPtr<FEntityDetailsDisplayManager>& InDisplayManager)
	: FToolElementRegistrationArgs("FOverridesMenuBuilder")
	, DisplayManager(InDisplayManager)
	, bIsCategoryOverride(bInIsCategoryOverride)
	, Object(InObject)
{
	FOverridesMenuBuilder::OnClearOverrideRequestedEvent.AddRaw(this, &FOverridesMenuBuilder::OnClearOverrideRequested);
}

FOverridesMenuBuilder::~FOverridesMenuBuilder()
{
	FOverridesMenuBuilder::OnClearOverrideRequestedEvent.RemoveAll(this);
}

TSharedPtr<SWidget>  FOverridesMenuBuilder::GenerateWidget()
{
	InitializeMenu();
	
	return ToolMenu.IsValid() ?
		UToolMenus::Get()->GenerateWidget(ToolMenu.Get()) :
		SNullWidget::NullWidget;
}

void FOverridesMenuBuilder::OverrideAllObjectProperties()
{
	if(!ensureMsgf(Object.IsValid(), TEXT("Expecting a valid object")))
	{
		return;
	}
	ensureMsgf(!PropertyPath.IsValid(), TEXT("There should not be any property path!"));

	FScopedTransaction Transaction( LOCTEXT("OverrideAllObjectProperties", "Override All Object Properties") );
	Object->Modify();
	UE::SendOverrideAllObjectPropertiesEvent(Object.Get());
}

bool FOverridesMenuBuilder::CanOverrideAllObjectProperties() const
{
	return Object.IsValid() && 
		FOverridableManager::Get().GetOverriddenState(Object.Get(), &UE::PropertyVisibility::ConsiderPropertyForOverriddenState) != EOverriddenState::AllOverridden;
}

void FOverridesMenuBuilder::OnClearOverrideRequested(UObject* ObjectToClear, TSharedPtr<FPropertyPath> PropertyPathToClear)
{
	if (ObjectToClear == nullptr || (ObjectToClear != Object))
	{
		return;
	}

	if (PropertyPathToClear && PropertyPath)
	{
		if (!FPropertyPath::AreEqual(PropertyPathToClear.ToSharedRef(), PropertyPath.ToSharedRef()))
		{
			return;
		}
	}
	else if (!(PropertyPathToClear == nullptr && PropertyPath == nullptr))
	{
		return;
	}

	if (CanClearOverride())
	{
		ClearOverride();
	}
}

void FOverridesMenuBuilder::RemoveComponent()
{
	TSharedPtr<FEntityDetailsDisplayManager> DisplayManagerShared = DisplayManager.Pin();
	if( DisplayManagerShared )
	{
		const verse::component* ResolvedComponent = Cast<verse::component>(Object.Get());
		if (ResolvedComponent)
		{
			DisplayManagerShared->RemoveComponent(ResolvedComponent);
		}
		else
		{
			const FString ObjectName = Object.IsValid() ? Object->GetName() : TEXT("nullptr");
			const FString ClassName = Object.IsValid() ? Object->GetClass()->GetName() : TEXT("nullptr");
			ensureMsgf(false, TEXT("Object [%s : %s] is not of type verse::component. Ignoring RemoveComponent"), *ObjectName, *ClassName);
		}
	}
	else
	{
		verse::component* Component = Cast<verse::component>(Object.Get());
		if (Component && ensure(Component->GetEntity()))
		{
			const FScopedTransaction Transaction(LOCTEXT("RemoveComponent", "Remove Component"));
			Component->GetEntity()->Modify();
			UE::SceneGraphAPI::DestroyComponent(Component->GetEntityChecked(), Component);
		}
	}
}

bool FOverridesMenuBuilder::CanRemoveComponent() const
{
	// The Remove Component button is only visible with card layout since a context menu
	// is not available on the category row
	// In non-card layout, the remove component button already exists in the context menu
	// in the same way as remove actor component
	return UE::Editor::SceneGraph::IsCardlayoutEnabled();
}

void FOverridesMenuBuilder::ClearOverride()
{
	if(!ensureMsgf(Object.IsValid(), TEXT("Expecting a valid object")))
	{
		return;
	}

	const bool bIsProperty = PropertyPath.IsValid();
	if (bIsProperty)
	{
		FScopedTransaction Transaction( LOCTEXT("ClearPropertyOverride", "Clear Property Override") );
		Object->Modify();

		// Reset to default before clearing the overrides as reset creates overrides
		// TODO: Ideally we would not be relying on something external to do the actual reset of values.
		//  Currently, if this ensure fails, the values will end up unchanged despite the override
		//  information being cleared.
		if (ensure(ResetToDefault.IsBound()))
		{
			ResetToDefault.Execute();
		}

		FEditPropertyChain Chain;
		PropertyPathHelpers::BuildEditPropertyChain(*PropertyPath, &Chain);
		TMap<FPropertyChangeEventContainerKey, int32> Map;
		FPropertyChangedEvent Event = PropertyPathHelpers::BuildPropertyChangedEvent(*PropertyPath, &Map);
		
		UE::SendClearOverriddenPropertyEvent(Object.Get(), Event, Chain);
	}
	else
	{
		FScopedTransaction Transaction( LOCTEXT("ClearObjectOverride", "Clear Object Override") );
		Object->Modify();

		// Reset to default before clearing the overrides as reset creates overrides
		// TODO: See todo in the if branch
		if (ensure(ResetToDefault.IsBound()))
		{
			ResetToDefault.Execute();
		}

		UE::SendClearOverridesEvent(Object.Get());
	}

	// In case we're resetting transform components, update gizmo
	// TODO: This won't update the gizmo in the prefab editor. This is probably best
	//  addressed whenever we set up a proper signaling mechanism to gizmos.
	UE::SceneGraphEditorUtil::SyncProxyActorTransform(Cast<verse::component>(Object.Get()));
	GUnrealEd->UpdatePivotLocationForSelection();
	GUnrealEd->RedrawLevelEditingViewports();
}

bool FOverridesMenuBuilder::CanClearOverride() const
{
	if(!Object.IsValid())
	{
		return false;
	}

	const bool bIsProperty = PropertyPath.IsValid();
	if (bIsProperty)
	{
		FEditPropertyChain Chain;
		PropertyPathHelpers::BuildEditPropertyChain(*PropertyPath, &Chain);
		TMap<FPropertyChangeEventContainerKey, int32> Map;
		FPropertyChangedEvent Event = PropertyPathHelpers::BuildPropertyChangedEvent(*PropertyPath, &Map);

		bool bInherited = false;
		EOverriddenPropertyOperation Operation = FOverridableManager::Get().GetOverriddenPropertyOperation(Object.Get(), Event, Chain, &bInherited);
		return Operation != EOverriddenPropertyOperation::None && bInherited == false;
	}
	else
	{
		return FOverridableManager::Get().GetOverriddenState(Object.Get(), &UE::PropertyVisibility::ConsiderPropertyForOverriddenState) != EOverriddenState::NoOverrides;
	}
}

void FOverridesMenuBuilder::OverrideProperty()
{
	if(!ensureMsgf(Object.IsValid(), TEXT("Expecting a valid object")))
	{
		return;
	}
	if(!ensureMsgf(PropertyPath.IsValid(), TEXT("Expecting an edit property chain")))
	{
		return;
	}

	FScopedTransaction Transaction( LOCTEXT("OverrideProperty", "Override Property") );
	Object->Modify();

	FEditPropertyChain Chain;
	PropertyPathHelpers::BuildEditPropertyChain(*PropertyPath, &Chain);
	TMap<FPropertyChangeEventContainerKey, int32> Map;
	FPropertyChangedEvent Event = PropertyPathHelpers::BuildPropertyChangedEvent(*PropertyPath, &Map);

	UE::SendOverridePropertyEvent(Object.Get(), Event, Chain);
}

bool FOverridesMenuBuilder::CanOverrideProperty() const
{
	if (Object.IsValid() && PropertyPath.IsValid())
	{
		FEditPropertyChain Chain;
		PropertyPathHelpers::BuildEditPropertyChain(*PropertyPath, &Chain);
		TMap<FPropertyChangeEventContainerKey, int32> Map;
		FPropertyChangedEvent Event = PropertyPathHelpers::BuildPropertyChangedEvent(*PropertyPath, &Map);

		EOverriddenPropertyOperation Operation = FOverridableManager::Get().GetOverriddenPropertyOperation(Object.Get(), Event, Chain);
		return Operation != EOverriddenPropertyOperation::Replace;
	}
	
	return false;
}

void FOverridesMenuBuilder::InitializeMenu()
{
	const FEntityComponentCommands& Commands = FEntityComponentCommands::Get();
	TSharedRef<FUICommandList> ActionList = MakeShared<FUICommandList>();
	static const FName CategoryMenuName = "CategoryMenu";
	static const FName PropertyMenuName = "PropertyMenu";
	const FName ActiveMenu = bIsCategoryOverride ? CategoryMenuName : PropertyMenuName;

	ToolMenu = UToolMenus::Get()->
						RegisterMenu(ActiveMenu,
							NAME_None,
							EMultiBoxType::Menu, false);

	ActionList->MapAction(
		Commands.OverrideAllObjectProperties,
		FExecuteAction::CreateSP(this, &FOverridesMenuBuilder::OverrideAllObjectProperties),
		FCanExecuteAction::CreateSP(this, &FOverridesMenuBuilder::CanOverrideAllObjectProperties),
		EUIActionRepeatMode::RepeatDisabled);

	// TODO Pull verse::component specific actions from this class
	// The Remove Component button is only visible with card layout since a context menu
	// is not available on the category row
	// In non-card layout, the remove component button already exists in the context menu
	// in the same way as remove actor component
	if (Cast<verse::component>(Object) && UE::Editor::SceneGraph::IsCardlayoutEnabled())
	{
		ActionList->MapAction(
			Commands.RemoveComponent,
			FExecuteAction::CreateSP(this, &FOverridesMenuBuilder::RemoveComponent),
			FCanExecuteAction::CreateSP(this, &FOverridesMenuBuilder::CanRemoveComponent),
			EUIActionRepeatMode::RepeatDisabled);
	}

	ActionList->MapAction(
		Commands.OverrideProperty,
		FExecuteAction::CreateSP(this, &FOverridesMenuBuilder::OverrideProperty),
		FCanExecuteAction::CreateSP(this, &FOverridesMenuBuilder::CanOverrideProperty),
		EUIActionRepeatMode::RepeatDisabled);
	
	ActionList->MapAction(
		Commands.ClearOverride,
		FExecuteAction::CreateSP(this, &FOverridesMenuBuilder::ClearOverride),
		FCanExecuteAction::CreateSP(this, &FOverridesMenuBuilder::CanClearOverride),
		EUIActionRepeatMode::RepeatDisabled);

	ActionList->MapAction(
		Commands.ResetPropertyToDefault,
		FExecuteAction::CreateSP(this, &FOverridesMenuBuilder::ResetWidget),
		FCanExecuteAction::CreateSP(this, &FOverridesMenuBuilder::CanResetToDefault),
		FIsActionChecked(),
		FIsActionButtonVisible::CreateSP(this, &FOverridesMenuBuilder::IsResetToDefaultVisible),
		EUIActionRepeatMode::RepeatDisabled);

	// TODO Pull verse::component specific actions from this class
	if (Cast<verse::component>(Object))
	{
		ActionList->MapAction(
			Commands.OpenDataRecoveryTool,
			FExecuteAction::CreateSP(this, &FOverridesMenuBuilder::OpenDataRecoveryTool),
			FCanExecuteAction(),
			FIsActionChecked(),
			FIsActionButtonVisible::CreateSP(this, &FOverridesMenuBuilder::IsDataRecoveryToolVisible),
			EUIActionRepeatMode::RepeatDisabled);
	}


	static const FName OverrideSectionName = TEXT("Override Section");
	FToolMenuSection& OverrideSection = ToolMenu->AddSection(OverrideSectionName);
	ToolMenu->bShouldCloseWindowAfterMenuSelection = true;
	ToolMenu->bCloseSelfOnly = true;

	if (bIsCategoryOverride)
	{
		OverrideSection.AddMenuEntryWithCommandList(Commands.OverrideAllObjectProperties, ActionList);
		OverrideSection.AddMenuEntryWithCommandList(Commands.ResetPropertyToDefault, ActionList, TAttribute<FText>() /* Label override */, LOCTEXT("ResetCategoryTooltip", "Revert this component to its inherited definition, but retain its override." /* Tooltip override */));
		OverrideSection.AddMenuEntryWithCommandList(Commands.ClearOverride, ActionList, TAttribute<FText>() /* Label override */, LOCTEXT("ClearCategoryTooltip", "Revert this component to its inherited definition, and clear its override.." /* Tooltip override */));
		if (Cast<verse::component>(Object))
		{
			const bool bAddRemoveComponentButton = UE::Editor::SceneGraph::IsCardlayoutEnabled();
			const bool bAddFixupTool = UE::FPropertyBagRepository::Get().RequiresFixup(Object.Get()) && IsDataRecoveryToolVisible();

			if (bAddRemoveComponentButton || bAddFixupTool)
			{
				OverrideSection.AddSeparator(TEXT("="));
				if (bAddRemoveComponentButton)
				{
					OverrideSection.AddMenuEntryWithCommandList(Commands.RemoveComponent, ActionList);
				}
				if (bAddFixupTool)
				{
					OverrideSection.AddSeparator(TEXT("Fixup"));
					OverrideSection.AddMenuEntryWithCommandList(Commands.OpenDataRecoveryTool, ActionList);
				}
			}
			
		}
			
	}
	else
	{
		OverrideSection.AddMenuEntryWithCommandList(Commands.OverrideProperty, ActionList);
		OverrideSection.AddMenuEntryWithCommandList(Commands.ResetPropertyToDefault, ActionList);
		OverrideSection.AddMenuEntryWithCommandList(Commands.ClearOverride, ActionList);
	}
	
}

void FOverridesMenuBuilder::SetPropertyPath(const TSharedRef<FPropertyPath>& InPropertyPath)
{
	PropertyPath = InPropertyPath;
}

FOverridesMenuBuilder& FOverridesMenuBuilder::Set_ResetToDefault(FResetToDefault InResetToDefault)
{
	ResetToDefault.Unbind();
	ResetToDefault = InResetToDefault;
	return *this;
}

void FOverridesMenuBuilder::ResetWidget()
{
	FScopedTransaction Transaction( LOCTEXT("ResetToDefault", "Reset To Default") );
	Object->Modify();

	ResetToDefault.ExecuteIfBound();
}

bool FOverridesMenuBuilder::CanResetToDefault() const
{
	const bool bIsProperty = PropertyPath.IsValid();

	FEditPropertyChain Chain;
	if(bIsProperty)
	{
		PropertyPathHelpers::BuildEditPropertyChain(*PropertyPath, &Chain);
	}
	TMap<FPropertyChangeEventContainerKey, int32> Map;
	FPropertyChangedEvent Event = bIsProperty ? PropertyPathHelpers::BuildPropertyChangedEvent(*PropertyPath, &Map) : FPropertyChangedEvent(nullptr);

	const EOverriddenState State = FOverridableManager::Get().GetOverriddenState(Object.Get(), &UE::PropertyVisibility::ConsiderPropertyForOverriddenState, FPropertyVisitorPath(Event, Chain));
	return State != EOverriddenState::NoOverrides;
}

bool FOverridesMenuBuilder::IsResetToDefaultVisible() const
{
	return bEnableResetToDefault;
}

void FOverridesMenuBuilder::OpenDataRecoveryTool() const
{
	if (verse::component* Component = Cast<verse::component>(Object))
	{
		if (verse::entity* Entity = Component->GetEntity(); ensureMsgf(Entity, TEXT("Could not open instance data transforms editor. Component not associated with entity")))
		{
			FTopLevelAssetPath ClassPath = Object->GetClass()->GetClassPathName();
			FInstanceDataObjectFixupToolModule::Get().CreateDataRecoveryToolDialog(ClassPath);
		}
	}
	else
	{
		const FString TypeName = Object.IsValid() ? *Object->GetClass()->GetName() : TEXT("nullptr");
		ensureMsgf(false, TEXT("Could not open instance data transforms editor. Object is not component. Type is: [%s]"), *TypeName);
	}
}

bool FOverridesMenuBuilder::IsDataRecoveryToolVisible() const
{
	return bEnableDataRecoveryTool;
}
#undef LOCTEXT_NAMESPACE
