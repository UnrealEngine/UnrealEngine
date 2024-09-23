// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ContentBrowserMenuContexts.h"
#include "Misc/DelayedAutoRegister.h"
#include "SContentBrowser.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "UObject/NameTypes.h"

#define LOCTEXT_NAMESPACE "ContentBrowser"

FDelayedAutoRegisterHelper SContentBrowser::PathViewFiltersMenuRegistration(
	EDelayedRegisterRunPhase::EndOfEngineInit,
	[]
	{
		static const FName PathViewFiltersMenuName("ContentBrowser.AssetViewOptions.PathViewFilters");
		if (!ensureAlways(!UToolMenus::Get()->IsMenuRegistered(PathViewFiltersMenuName)))
		{
			return;
		}

		FToolMenuOwnerScoped OwnerScoped(UE_MODULE_NAME);

		UToolMenu* Menu = UToolMenus::Get()->RegisterMenu(PathViewFiltersMenuName);

		Menu->AddDynamicSection(NAME_None, FNewToolMenuDelegate::CreateLambda([](UToolMenu* InMenu)
		{
			if (const UContentBrowserAssetViewContextMenuContext* AssetViewContext = InMenu->FindContext<UContentBrowserAssetViewContextMenuContext>())
			{
				if (const TSharedPtr<SContentBrowser> ContentBrowser = AssetViewContext->OwningContentBrowser.Pin())
				{
					ContentBrowser->PopulatePathViewFiltersMenu(InMenu);
				}
			}
			else if (const UContentBrowserMenuContext* ContentBrowserContext = InMenu->FindContext<UContentBrowserMenuContext>())
			{
				if (const TSharedPtr<SContentBrowser> ContentBrowser = ContentBrowserContext->ContentBrowser.Pin())
				{
					ContentBrowser->PopulatePathViewFiltersMenu(InMenu);
				}
			}
		}));
	});

#undef LOCTEXT_NAMESPACE
