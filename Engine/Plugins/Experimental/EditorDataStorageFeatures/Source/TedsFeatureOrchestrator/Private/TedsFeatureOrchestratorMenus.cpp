// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsFeatureOrchestratorMenus.h"

#include "Containers/Set.h"
#include "TedsFeatureOrchestratorMenusPrivate.h"
#include "TedsFeatureOrchestratorSpaces.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "Widgets/FeatureOrchestratorPane.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TedsFeatureOrchestratorMenus)

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

namespace Menus
{
	/** The owner of the orchestrator's extensions, so they go with the module. */
	const FName OwnerName("FeatureOrchestrator");

	/** The dynamic section's name in every menu it extends. */
	const FName SectionName("FeatureOrchestrator");

	const FName HelpMenuName("Help");

	TSet<FName>& GetPresentedLocations()
	{
		static TSet<FName> Locations;
		return Locations;
	}

	/**
	 * Adds the sections contributed to the menu in the pane it is generated for. On the pane's menu bar, also its Window
	 * menu: where a contribution places an entry named Window, else before Help, else last.
	 *
	 * Location is the menu the section extends. ToolMenus runs a dynamic section against a temporary menu of its own, which
	 * has the context but not the name, so the section is told it when it is added.
	 */
	void AddContributions(UToolMenu* Menu, FName Location)
	{
		const UFeatureOrchestratorMenuContext* Context = Menu ? Menu->FindContext<UFeatureOrchestratorMenuContext>() : nullptr;
		if (!Context)
		{
			// Generated outside an orchestrator: there is no pane to present the contributions of.
			return;
		}

		const bool bIsMenuBar = !Context->MenuBarName.IsNone() && Location == Context->MenuBarName;
		const TSharedPtr<SFeatureOrchestratorPane> Pane = Context->Pane.Pin();
		bool bPlacedWindow = false;
		FName HelpSection;

		if (const TSharedPtr<FFeatureMenuModel> Model = Context->Menus.Pin())
		{
			for (const FMenuContribution& Contribution : Model->GetContributions())
			{
				if (Contribution.Location != Location)
				{
					continue;
				}

				for (const FToolMenuSection& Section : Contribution.Sections)
				{
					FToolMenuSection& Target = Menu->FindOrAddSection(Section.Name, Section.Label, Section.InsertPosition);
					for (const FToolMenuEntry& Entry : Section.Blocks)
					{
						if (bIsMenuBar && Entry.Name == WindowMenuName)
						{
							// A feature only places the Window menu: the pane's own takes its place.
							if (Pane.IsValid() && !bPlacedWindow)
							{
								Target.AddEntry(Pane->MakeWindowMenuEntry());
								bPlacedWindow = true;
							}
							continue;
						}
						if (bIsMenuBar && Entry.Name == HelpMenuName && HelpSection.IsNone())
						{
							HelpSection = Target.Name;
						}
						Target.AddEntry(Entry);
					}
				}
			}
		}

		if (bIsMenuBar && Pane.IsValid() && !bPlacedWindow)
		{
			FToolMenuEntry Window = Pane->MakeWindowMenuEntry();
			if (!HelpSection.IsNone())
			{
				Window.InsertPosition = FToolMenuInsert(HelpMenuName, EToolMenuInsertType::Before);
				Menu->FindOrAddSection(HelpSection).AddEntry(Window);
			}
			else
			{
				Menu->FindOrAddSection("FeatureOrchestrator.Window").AddEntry(Window);
			}
		}
	}
}

void ExtendMenuWithContributions(FName Location)
{
	if (Location.IsNone() || Menus::GetPresentedLocations().Contains(Location))
	{
		return;
	}

	UToolMenus* ToolMenus = UToolMenus::TryGet();
	if (!ToolMenus)
	{
		return;
	}

	// Extended rather than registered, so a host registers its menus as whatever type it likes, before or after this.
	FToolMenuOwnerScoped OwnerScoped(Menus::OwnerName);
	ToolMenus->ExtendMenu(Location)->AddDynamicSection(Menus::SectionName, FNewToolMenuDelegate::CreateStatic(&Menus::AddContributions, Location));
	Menus::GetPresentedLocations().Add(Location);
}

void StopPresentingMenuContributions()
{
	UToolMenus::UnregisterOwner(Menus::OwnerName);
	Menus::GetPresentedLocations().Reset();
}

}
