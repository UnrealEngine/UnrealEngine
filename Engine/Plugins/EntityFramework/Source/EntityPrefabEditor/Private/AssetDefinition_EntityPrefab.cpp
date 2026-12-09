// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetDefinition_EntityPrefab.h"
#include "Blueprint/BlueprintSupport.h"
#include "IAssetTools.h"
#include "IClassTypeActions.h"
#include "EntityPrefabEditor.h"
#include "EntityPrefab.h"
#include "EntityEditorStyle.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Misc/PackageName.h"
#include "Prefabs/EntityPrefabEditorMode.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "ContentBrowserMenuContexts.h"
#include "SceneGraphEditorUtil.h"
#include "SimulationEntity.h"
#include "ToolMenus.h"

#include "ThumbnailRendering/SceneThumbnailInfo.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetDefinition_EntityPrefab)

#define LOCTEXT_NAMESPACE "AssetTypeActions"

namespace MenuExtension_EntityPrefab
{

	static void ExecuteCreatePrefabSubclass(const FToolMenuContext& InContext)
	{
		const UContentBrowserAssetContextMenuContext* const Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
		if (Context->SelectedAssets.Num() == 1)
		{
			if (const UBlueprint* const Prefab = Context->LoadFirstSelectedObject<UBlueprint>())
			{
				FString InitialPath = Context->SelectedAssets[0].GetObjectPathString();
				InitialPath = FPaths::GetPath(InitialPath);

				UE::SceneGraphEditorUtil::CreatePrefabSubclass(Prefab, &InitialPath);
			}
		}
	}

	static FDelayedAutoRegisterHelper DelayedAutoRegister(EDelayedRegisterRunPhase::EndOfEngineInit, []
	{
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateLambda([]()
		{
			const FToolMenuOwnerScoped OwnerScoped(UE_MODULE_NAME);
			UToolMenu* const Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(UEntityPrefab::StaticClass());

			FToolMenuSection& Section = Menu->FindOrAddSection("GetAssetActions");
			Section.AddDynamicEntry(NAME_None, FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& InSection)
			{
				if (const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InSection))
				{
					if (Context->SelectedAssets.Num() == 1)
					{
						const TAttribute<FText> Label = LOCTEXT("EnityPrefab_CreateSubclass", "Create Subclass");
						const TAttribute<FText> ToolTip = LOCTEXT("EnityPrefab_CreateSubclassTooltip", "Create new Prefab Subclass");
						const FSlateIcon Icon = FSlateIcon();
						FToolUIAction UIAction;
						UIAction.ExecuteAction = FToolMenuExecuteAction::CreateStatic(ExecuteCreatePrefabSubclass);
						InSection.AddMenuEntry("EnityPrefab_CreateSubclass", Label, ToolTip, Icon, UIAction);
					}
				}
			}));
		}));
	});
}


FText UAssetDefinition_EntityPrefab::GetAssetDisplayName() const
{
	return LOCTEXT("AssetTypeActions_EntityPrefab", "Entity Prefab");
}

FText UAssetDefinition_EntityPrefab::GetAssetDisplayName(const FAssetData& AssetData) const
{
	if (AssetData.FindTag(EntityPrefabMetaData::Name_SimulationPrefabAssetRegistryTag))
	{
		return LOCTEXT("AssetTypeActions_SimulationPrefab", "Simulation Prefab");
	}

	// Only override the type label when the immediate parent is itself a prefab. When ParentClassPath equals NativeParentClassPath there is no 
	// blueprint layer in between, so the prefab derives directly from a native/Verse class (e.g. entity) and we keep the generic "Entity Prefab" 
	// label rather than showing "entity".
	FString ParentClassPath;
	FString NativeParentClassPath;
	if (AssetData.GetTagValue(FBlueprintTags::ParentClassPath, ParentClassPath) && !ParentClassPath.IsEmpty()
		&& AssetData.GetTagValue(FBlueprintTags::NativeParentClassPath, NativeParentClassPath)
		&& ParentClassPath != NativeParentClassPath)
	{
		FName ParentClassFName(*FPackageName::ObjectPathToObjectName(FPackageName::ExportTextPathToObjectPath(ParentClassPath)));
		if (!ParentClassFName.IsNone())
		{
			return UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(ParentClassFName);
		}
	}

	return GetAssetDisplayName();
}

FLinearColor UAssetDefinition_EntityPrefab::GetAssetColor() const
{
	return FEntityEditorStyle::Get().GetColor("EntityPrefabColor");
}

TSoftClassPtr<> UAssetDefinition_EntityPrefab::GetAssetClass() const
{
	return UEntityPrefab::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_EntityPrefab::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = { EAssetCategoryPaths::Basic };
	return Categories;
}

TArray<FAssetData> UAssetDefinition_EntityPrefab::PrepareToActivateAssets(const FAssetActivateArgs& ActivateArgs) const
{
	// The Content Browser asks here before it loads or opens anything, so Cancel never reaches the asset editor subsystem.
	return UEntityPrefabEditorMode::PromptExitForAssetEditor(ActivateArgs.Assets) ? Super::PrepareToActivateAssets(ActivateArgs) : TArray<FAssetData>();
}

EAssetCommandResult UAssetDefinition_EntityPrefab::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	// Catch-all for callers that open through the asset editor subsystem directly. Must run before the assets are resolved to objects,
	// since closing in-place editing may reload their packages to discard changes.
	if (!UEntityPrefabEditorMode::PromptExitForAssetEditor(OpenArgs.Assets))
	{
		return EAssetCommandResult::Handled;
	}

	// Let specific IClassTypeActions customizations claim the asset before falling back to the default EntityPrefab behavior
	TArray<FAssetData> UnhandledAssets;
	OpenAssetsWithClassTypeActions(OpenArgs, UnhandledAssets);
	if (UnhandledAssets.IsEmpty())
	{
		return EAssetCommandResult::Handled;
	}

	FAssetOpenArgs UnhandledArgs = OpenArgs;
	UnhandledArgs.Assets = UnhandledAssets;

	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();

	for (UEntityPrefab* Prefab : UnhandledArgs.LoadObjects<UEntityPrefab>())
	{
		if (Prefab->GeneratedClass)
		{
			UEntityPrefabEditor* AssetEditor = NewObject<UEntityPrefabEditor>(AssetEditorSubsystem, NAME_None, RF_Transient);
			AssetEditor->SetObjectToEdit(Prefab);
			AssetEditor->Initialize();
		}
		else
		{
			FNotificationInfo Notif(FText::Format(LOCTEXT("FailedToOpenPrefab", "Failed to open prefab {0}, maybe the prefab is an old format that is not supported anymore."), FText::FromString(Prefab->GetName())));
			Notif.ExpireDuration = 3.0f;
			FSlateNotificationManager::Get().AddNotification(Notif)->SetCompletionState(SNotificationItem::CS_Fail);
		}
	}
	return EAssetCommandResult::Handled;
}

TWeakPtr<IClassTypeActions> UAssetDefinition_EntityPrefab::GetClassTypeActions(const FAssetData& AssetData) const
{
	// Resolve by the prefab's native ancestor so a subclass can register its own IClassTypeActions
	FString ParentClassName;
	if (!AssetData.GetTagValue(FBlueprintTags::NativeParentClassPath, ParentClassName))
	{
		AssetData.GetTagValue(FBlueprintTags::ParentClassPath, ParentClassName);
	}

	if (!ParentClassName.IsEmpty())
	{
		if (UClass* ParentClass = UClass::TryFindTypeSlow<UClass>(FPackageName::ExportTextPathToObjectPath(ParentClassName)))
		{
			return IAssetTools::Get().GetClassTypeActionsForClass(ParentClass);
		}
	}

	return TWeakPtr<IClassTypeActions>();
}

const FSlateBrush* UAssetDefinition_EntityPrefab::GetThumbnailBrush(const FAssetData& InAssetData, const FName InClassName) const
{
	return FEntityEditorStyle::Get().GetBrush("ClassThumbnail.EntityPrefab");
}

const FSlateBrush* UAssetDefinition_EntityPrefab::GetIconBrush(const FAssetData& InAssetData, const FName InClassName) const
{
	return FEntityEditorStyle::Get().GetBrush("ClassIcon.EntityPrefab");
}

UThumbnailInfo* UAssetDefinition_EntityPrefab::LoadThumbnailInfo(const FAssetData& InAssetData) const
{
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("EntityPrefabEditor.EnablePrefabThumbnails"));
		
	if(!CVar)
	{
		return nullptr;
	}

	return CVar->GetBool() ? UE::Editor::FindOrCreateThumbnailInfo(InAssetData.GetAsset(), USceneThumbnailInfo::StaticClass()) : nullptr;
}

#undef LOCTEXT_NAMESPACE
