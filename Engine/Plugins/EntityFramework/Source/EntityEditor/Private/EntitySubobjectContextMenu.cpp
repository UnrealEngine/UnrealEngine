// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntitySubobjectContextMenu.h"

#include "Component.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Entity.h"
#include "EntityProxyActor.h"
#include "DataStorage/Features.h"
#include "ISolarisEditorModule.h"
#include "LevelEditorContextMenu.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "SolarisEditorStyle.h"
#include "SubobjectEditorMenuContext.h"
#include "SSubobjectInstanceEditor.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "EntityContextMenu.h"
#include "ToolMenuSection.h"

#define LOCTEXT_NAMESPACE "EntitySubobjectContextMenu"

DEFINE_LOG_CATEGORY_STATIC(LogEntityEditor, Log, All);

namespace
{
	bool FindSelectedVerseComponents(USubobjectEditorMenuContext* SubobjectEditorContext, TArray<TNotNull<verse::component*>>& OutSelectedComponents)
	{
		if (ensure(IsValid(SubobjectEditorContext)) == false)
		{
			return false;
		}

		const TArray<UObject*> SelectedObjects = SubobjectEditorContext->GetSelectedObjects();

		bool bFoundComponent = false;
		for (UObject* SelectedObject : SelectedObjects)
		{
			UObject* ObjectToCheck = SelectedObject;

			// Peek through a proxy at the underlying component
			if (UEntityProxyActorComponent* ProxyComponent = Cast<UEntityProxyActorComponent>(SelectedObject))
			{
				ObjectToCheck = ProxyComponent->GetEntityComponent().Get();
			}

			if (verse::component* SelectedComponent = Cast<verse::component>(ObjectToCheck))
			{
				OutSelectedComponents.Add(SelectedComponent);
				bFoundComponent = true;
			}
		}

		return bFoundComponent;
	}

	bool FindSelectedVerseComponents(const FToolMenuContext& MenuContext, TArray<TNotNull<verse::component*>>& OutSelectedComponents)
	{
		USubobjectEditorMenuContext* SubobjectContext = MenuContext.FindContext<USubobjectEditorMenuContext>();
		return FindSelectedVerseComponents(SubobjectContext, OutSelectedComponents);
	}

	void OpenVerseClass(const FToolMenuContext& MenuContext)
	{
		TArray<TNotNull<verse::component*>> SelectedComponents;
		if (FindSelectedVerseComponents(MenuContext, SelectedComponents) == false)
		{
			return;
		}

		ISolarisEditorModule& SolarisEditorModule = ISolarisEditorModule::Get();
		for (const TNotNull<verse::component*> SelectedComponent : SelectedComponents)
		{
			if (SolarisEditorModule.CanOpenVerseClassInCurrentProject(SelectedComponent->GetClass()))
			{
				SolarisEditorModule.OpenVerseClassInCurrentProject(SelectedComponent->GetClass());
			}
		}
	}

	bool CanOpenVerseClass(const FToolMenuContext& MenuContext)
	{
		TArray<TNotNull<verse::component*>> SelectedComponents;
		if (FindSelectedVerseComponents(MenuContext, SelectedComponents) == false)
		{
			return false;
		}

		ISolarisEditorModule& SolarisEditorModule = ISolarisEditorModule::Get();
		for (const TNotNull<verse::component*> SelectedComponent : SelectedComponents)
		{
			if (SolarisEditorModule.CanOpenVerseClassInCurrentProject(SelectedComponent->GetClass()))
			{
				return true;
			}
		}

		return false;
	}

	void LogComponentOverrides(const FToolMenuContext& MenuContext)
	{
		TArray<TNotNull<verse::component*>> SelectedComponents;
		if (FindSelectedVerseComponents(MenuContext, SelectedComponents) == false)
		{
			return;
		}

		for (const TNotNull<verse::component*> SelectedComponent : SelectedComponents)
		{
			UE::SceneGraphEditorUtil::LogOverrides(SelectedComponent, UE::SceneGraphEditorUtil::EOverrideDescsOptions::EditablesOnly);
		}
	}

	bool CanLogComponentOverrides(const FToolMenuContext& MenuContext)
	{
		if (!FEntityContextMenu::IsLogOverridesEnabled())
		{
			return false;
		}
		TArray<TNotNull<verse::component*>> SelectedComponents;
		return FindSelectedVerseComponents(MenuContext, SelectedComponents);
	}
} // anonymous namespace

void FEntitySubobjectContextMenu::RegisterContextMenu()
{
	const FToolMenuOwnerScoped OwnerScoped(this);

	UToolMenu* ContextMenu = UToolMenus::Get()->ExtendMenu("Kismet.SubobjectEditorContextMenu");
	if (ensureMsgf(IsValid(ContextMenu), TEXT("Failed to find sub-object editor context menu")))
	{
		const FToolMenuInsert SectionInsert { "EditComponent", EToolMenuInsertType::After };
		ContextMenu->AddDynamicSection("EntitySection", FNewToolMenuDelegate::CreateRaw(this, &FEntitySubobjectContextMenu::FillMenu), SectionInsert);
	}
}

void FEntitySubobjectContextMenu::UnregisterContextMenu()
{
	UToolMenus::UnregisterOwner(this);
}

void FEntitySubobjectContextMenu::FillMenu(UToolMenu* InMenu)
{
	FToolMenuSection& Section = InMenu->FindOrAddSection("EntitySection", LOCTEXT("Entity", "Entity"));

	// Open Verse Class
	FToolUIAction Action;
	Action.ExecuteAction = FToolMenuExecuteAction::CreateStatic(OpenVerseClass);
	Action.CanExecuteAction = FToolMenuIsActionButtonVisible::CreateStatic(CanOpenVerseClass);

	Section.AddMenuEntry("OpenVerseClass"
		, LOCTEXT("OpenVerseClass_Title", "Open Verse Class")
		, LOCTEXT("OpenVerseClass_Tooltip", "Open the source file where this Verse class is defined in VS Code.")
		, FSlateIcon(FSolarisEditorStyle::Get().GetStyleSetName(), FSolarisEditorStyle::VerseIcon)
		, Action
		, EUserInterfaceActionType::Button
	);

	// Log Overrides
	FToolUIAction LogOverridesAction;
	LogOverridesAction.ExecuteAction = FToolMenuExecuteAction::CreateStatic(LogComponentOverrides);
	LogOverridesAction.IsActionVisibleDelegate = FToolMenuIsActionButtonVisible::CreateStatic(CanLogComponentOverrides);

	Section.AddMenuEntry("LogOverrides"
		, LOCTEXT("LogOverrides_Title", "Log Overrides")
		, LOCTEXT("LogOverrides_Tooltip", "Logs all editable property overrides for this component to the output log.")
		, FSlateIcon()
		, LogOverridesAction
		, EUserInterfaceActionType::Button
	);
}

#undef LOCTEXT_NAMESPACE
