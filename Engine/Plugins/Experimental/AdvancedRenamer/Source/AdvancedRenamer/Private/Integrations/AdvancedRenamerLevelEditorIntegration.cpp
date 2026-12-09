// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Integrations/AdvancedRenamerLevelEditorIntegration.h"
#include "Providers/IAdvancedRenamerProvider.h"
#include "Providers/AdvancedRenamerActorProvider.h"
#include "Providers/AdvancedRenamerCompositeProvider.h"
#include "AdvancedRenamerCommands.h"
#include "Containers/Array.h"
#include "Delegates/IDelegateInstance.h"
#include "EditorModeManager.h"
#include "GameFramework/Actor.h"
#include "IAdvancedRenamerModule.h"
#include "ILevelEditor.h"
#include "LevelEditor.h"
#include "Selection.h"
#include "Templates/SharedPointer.h"
#include "ToolMenus.h"

#define LOCTEXT_NAMESPACE "AdvancedRenamerLevelEditorIntegration"

namespace UE::AdvancedRenamer::Private
{
	FDelegateHandle LevelEditorCreatedDelegateHandle;

	TArray<AActor*> GetSelectedActors(TSharedRef<ILevelEditor> InLevelEditor)
	{
		USelection* ActorSelection = InLevelEditor->GetEditorModeManager().GetSelectedActors();

		if (!ActorSelection)
		{
			return {};
		}

		TArray<AActor*> SelectedActors;
		int32 Count = ActorSelection->GetSelectedObjects<AActor>(SelectedActors);

		return SelectedActors;
	}

	bool CanOpenAdvancedActorRenamer(TWeakPtr<ILevelEditor> InLevelEditorWeak)
	{
		TSharedPtr<ILevelEditor> LevelEditor = InLevelEditorWeak.Pin();
		if (!LevelEditor)
		{
			return false;
		}

		for (AActor* SelectedActor : GetSelectedActors(LevelEditor.ToSharedRef()))
		{
			if (IsValid(SelectedActor))
			{
				return true;
			}
		}
		return false;
	}

	bool CanOpenAdvancedCompositeRenamer(TWeakPtr<ILevelEditor> InLevelEditorWeak)
	{
		if (CanOpenAdvancedActorRenamer(InLevelEditorWeak))
		{
			return true;
		}
		// check if any of the custom rename providers have renamable objects selected and the composite renamer can be opened
		bool bCanOpen = false;
		IAdvancedRenamerModule::Get().OnCollectCanOpenRenamer().Broadcast(bCanOpen);
		return bCanOpen;
	}

	TSharedPtr<IAdvancedRenamerProvider> CreateActorProvider(TSharedRef<ILevelEditor> InLevelEditor)
	{
		TArray<TWeakObjectPtr<AActor>> WeakActors;
		for (AActor* SelectedActor : GetSelectedActors(InLevelEditor))
		{
			if (IsValid(SelectedActor))
			{
				WeakActors.Add(SelectedActor);
			}
		}

		IAdvancedRenamerModule::Get().OnFilterAdvancedRenamerActors().Broadcast(WeakActors);

		if (WeakActors.IsEmpty())
		{
			return nullptr;
		}

		TSharedRef<FAdvancedRenamerActorProvider> ActorProvider = MakeShared<FAdvancedRenamerActorProvider>();
		ActorProvider->SetActorList(WeakActors);
		return ActorProvider;
	}

	void GatherProviders(const TSharedRef<ILevelEditor>& LevelEditor, TArray<TSharedRef<IAdvancedRenamerProvider>>& OutProviders)
	{
		// always add actor provider
		if (TSharedPtr<IAdvancedRenamerProvider> ActorProvider = CreateActorProvider(LevelEditor))
		{
			OutProviders.Add(ActorProvider.ToSharedRef());
		}

		// Other modules can add providers via OnCollectAdvancedRenamerProviders
		//	This is currently used in EntityEditorModule to add an entity provider to allow for entity and actor renaming in one renamer
		IAdvancedRenamerModule::Get().OnCollectAdvancedRenamerProviders().Broadcast(OutProviders);
		OutProviders.RemoveAll([](const TSharedRef<IAdvancedRenamerProvider>& Provider) { return Provider->Num() == 0; });
	}

	// Open renamer using composite provider made up of actor provider and any providers added in modules
	void RenameSelectedObjects(TWeakPtr<ILevelEditor> InLevelEditorWeak)
	{
		if (TSharedPtr<ILevelEditor> LevelEditor = InLevelEditorWeak.Pin())
		{
			TArray<TSharedRef<IAdvancedRenamerProvider>> Providers;
			GatherProviders(LevelEditor.ToSharedRef(), Providers);

			if (!Providers.IsEmpty())
			{
				TSharedRef<FAdvancedRenamerCompositeProvider> CompositeProvider = MakeShared<FAdvancedRenamerCompositeProvider>();
				for (const TSharedRef<IAdvancedRenamerProvider>& Provider : Providers)
				{
					CompositeProvider->AddProvider(Provider);
				}

				IAdvancedRenamerModule& Module = IAdvancedRenamerModule::Get();
				const TSharedPtr<IToolkitHost> ToolkitHost = StaticCastSharedPtr<IToolkitHost>(LevelEditor);
				Module.OpenAdvancedRenamer(StaticCastSharedRef<IAdvancedRenamerProvider>(CompositeProvider), ToolkitHost);
			}
		}
	}

	void RenameSharedClassActors(TWeakPtr<ILevelEditor> InLevelEditorWeak)
	{
		TSharedPtr<ILevelEditor> LevelEditor = InLevelEditorWeak.Pin();

		if (!LevelEditor)
		{
			return;
		}

		IAdvancedRenamerModule& AdvancedRenamerModule = IAdvancedRenamerModule::Get();

		TArray<AActor*> SelectedActors = GetSelectedActors(LevelEditor.ToSharedRef());
		SelectedActors = AdvancedRenamerModule.GetActorsSharingClassesInWorld(SelectedActors);

		AdvancedRenamerModule.OpenAdvancedRenamerForActors(SelectedActors, StaticCastSharedPtr<IToolkitHost>(LevelEditor));
	}

	void OnLevelEditorCreated(TSharedPtr<ILevelEditor> InLevelEditor)
	{
		const FAdvancedRenamerCommands& AdvRenCommands = FAdvancedRenamerCommands::Get();

		const TSharedPtr<FUICommandList>& LevelEditorAction = InLevelEditor->GetLevelEditorActions();
		if (LevelEditorAction.IsValid())
		{
			LevelEditorAction->MapAction(
				AdvRenCommands.BatchRenameObject,
				FExecuteAction::CreateStatic(&RenameSelectedObjects, InLevelEditor.ToWeakPtr()),
				FCanExecuteAction::CreateStatic(&CanOpenAdvancedCompositeRenamer, InLevelEditor.ToWeakPtr())
			);

			LevelEditorAction->MapAction(
				AdvRenCommands.BatchRenameSharedClassActors,
				FExecuteAction::CreateStatic(&RenameSharedClassActors, InLevelEditor.ToWeakPtr()),
				FCanExecuteAction::CreateStatic(&CanOpenAdvancedActorRenamer, InLevelEditor.ToWeakPtr())
			);
		}

		FInputBindingManager::Get().RegisterCommandList(AdvRenCommands.GetContextName(), LevelEditorAction.ToSharedRef());
	}
}

static const TArray<FName, TInlineAllocator<2>> Menus = {
	"LevelEditor.ActorContextMenu.EditSubMenu",
	"LevelEditor.LevelEditorSceneOutliner.ContextMenu.EditSubMenu"
};

void FAdvancedRenamerLevelEditorIntegration::Initialize()
{
	using namespace UE::AdvancedRenamer::Private;

	FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
	LevelEditorCreatedDelegateHandle = LevelEditorModule.OnLevelEditorCreated().AddStatic(&OnLevelEditorCreated);
	InitializeMenu();
}

void FAdvancedRenamerLevelEditorIntegration::Shutdown()
{
	using namespace UE::AdvancedRenamer::Private;

	if (FLevelEditorModule* LevelEditorModule = FModuleManager::LoadModulePtr<FLevelEditorModule>("LevelEditor"))
	{
		LevelEditorModule->OnLevelEditorCreated().Remove(LevelEditorCreatedDelegateHandle);
		LevelEditorCreatedDelegateHandle.Reset();
	}
	ShutdownMenu();
}

void FAdvancedRenamerLevelEditorIntegration::InitializeMenu()
{
	const FAdvancedRenamerCommands& AdvRenCommands = FAdvancedRenamerCommands::Get();

	const TAttribute<FText> TextAttribute;

	for (const FName& Menu : Menus)
	{
		UToolMenu* ToolMenu = UToolMenus::Get()->ExtendMenu(Menu);
		FToolMenuSection& Section = ToolMenu->FindOrAddSection(NAME_None);

		Section.AddMenuEntry(
			AdvRenCommands.BatchRenameObject,
			LOCTEXT("BatchRename", "Rename Selected Objects"),
			LOCTEXT("BatchRenameToolTip", "Opens the Batch Renamer Panel to rename all selected objects.")
			
		);

		Section.AddMenuEntry(
			AdvRenCommands.BatchRenameSharedClassActors,
			LOCTEXT("BatchRenameByClass", "Rename Actors of Selected Actor Classes")
		);
	}
}

void FAdvancedRenamerLevelEditorIntegration::ShutdownMenu()
{
	if (UToolMenus* ToolMenus = UToolMenus::Get())
	{
		for (const FName& Menu : Menus)
		{
			ToolMenus->RemoveEntry(Menu, NAME_None, TEXT("RenameSelectedActors"));
			ToolMenus->RemoveEntry(Menu, NAME_None, TEXT("RenameSharedClassActors"));
		}
	}
}

#undef LOCTEXT_NAMESPACE
