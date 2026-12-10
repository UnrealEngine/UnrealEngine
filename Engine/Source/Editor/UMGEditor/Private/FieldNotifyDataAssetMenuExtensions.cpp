// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Blueprint/FieldNotifyDataAsset.h"
#include "ContentBrowserMenuContexts.h"
#include "FieldNotifyDataAssetInstanceFactory.h"
#include "IAssetTools.h"
#include "Misc/DelayedAutoRegister.h"
#include "Styling/AppStyle.h"
#include "ToolMenu.h"
#include "ToolMenuSection.h"
#include "ToolMenus.h"

#define LOCTEXT_NAMESPACE "FieldNotifyDataAssetMenuExtensions"

// Same shape as MenuExtension_MaterialInterface, which adds Create Material Instance to a material's context menu.
namespace UE::UMGEditor::MenuExtension_FieldNotifyDataAsset
{
	static void ExecuteNewInstance(const FToolMenuContext& MenuContext)
	{
		const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(MenuContext);
		if (Context == nullptr)
		{
			return;
		}

		IAssetTools::Get().CreateAssetsFrom<UFieldNotifyDataAsset>(
			Context->LoadSelectedObjects<UFieldNotifyDataAsset>(), UFieldNotifyDataAsset::StaticClass(), TEXT("_Inst"), [](UFieldNotifyDataAsset* SourceObject)
			{
				UFieldNotifyDataAssetInstanceFactory* Factory = NewObject<UFieldNotifyDataAssetInstanceFactory>();
				Factory->InitialParent = SourceObject;
				return Factory;
			}
		);
	}

	static bool IsNewInstanceVisible(const FToolMenuContext& MenuContext)
	{
		// The instance lands next to its parent, so cooked or read-only selections cannot host it.
		const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(MenuContext);
		return Context != nullptr && Context->bCanBeModified && !Context->bHasCookedPackages;
	}

	static FDelayedAutoRegisterHelper DelayedAutoRegister(EDelayedRegisterRunPhase::EndOfEngineInit, UE_MODULE_NAME, []
	{
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateLambda([]()
		{
			FToolMenuOwnerScoped OwnerScoped(UE_MODULE_NAME);
			UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(UFieldNotifyDataAsset::StaticClass());

			FToolMenuSection& Section = Menu->FindOrAddSection("GetAssetActions");
			Section.AddDynamicEntry(NAME_None, FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& InSection)
			{
				const TAttribute<FText> Label = LOCTEXT("FieldNotifyDataAsset_NewInstance", "Create Data Asset Instance");
				const TAttribute<FText> ToolTip = LOCTEXT("FieldNotifyDataAsset_NewInstanceTooltip", "Creates a data asset that inherits every value from this one until you override it.");
				const FSlateIcon Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.DataAsset");

				FToolUIAction UIAction;
				UIAction.ExecuteAction = FToolMenuExecuteAction::CreateStatic(&ExecuteNewInstance);
				UIAction.IsActionVisibleDelegate = FToolMenuIsActionButtonVisible::CreateStatic(&IsNewInstanceVisible);

				InSection.AddMenuEntry("FieldNotifyDataAsset_NewInstance", Label, ToolTip, Icon, UIAction);
			}));
		}));
	});
}

#undef LOCTEXT_NAMESPACE
