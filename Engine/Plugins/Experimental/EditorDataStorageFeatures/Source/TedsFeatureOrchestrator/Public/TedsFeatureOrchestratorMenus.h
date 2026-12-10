// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "DataStorage/Handles.h"
#include "Templates/SharedPointer.h"
#include "ToolMenuSection.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"

#include "TedsFeatureOrchestratorMenus.generated.h"

#define UE_API TEDSFEATUREORCHESTRATOR_API

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

class SFeatureOrchestratorPane;

/**
 * ToolMenus sections a Feature Factory adds to one menu of the orchestrator, while it is available.
 */
struct FMenuContribution
{
	/** Unique within the orchestrator. Registering an ID again replaces the previous contribution. */
	FName ContributionId;

	/** The name of the ToolMenus menu the sections go in. */
	FName Location;

	/** The sections added to the menu when generated. */
	TArray<FToolMenuSection> Sections;
};

/** The menu contributions of one orchestrator pane. */
class FFeatureMenuModel
{
public:
	/** Every contribution, in registration order. */
	const TArray<FMenuContribution>& GetContributions() const { return Contributions; }

	/** Moves whenever the contributions change, so a menu that is generated once, such as a toolbar, knows to regenerate. */
	uint64 GetRevision() const { return Revision; }

	/** Whether anything is contributed to the menu. */
	bool HasContributions(FName Location) const
	{
		return Contributions.ContainsByPredicate([Location](const FMenuContribution& Contribution) { return Contribution.Location == Location; });
	}

	/** Adds a contribution, or replaces the one with its ID. */
	void Register(FMenuContribution Contribution)
	{
		if (Contribution.ContributionId.IsNone() || Contribution.Location.IsNone())
		{
			return;
		}

		const int32 Existing = Contributions.IndexOfByPredicate([&Contribution](const FMenuContribution& Other) { return Other.ContributionId == Contribution.ContributionId; });
		if (Existing != INDEX_NONE)
		{
			Contributions[Existing] = MoveTemp(Contribution);
		}
		else
		{
			Contributions.Add(MoveTemp(Contribution));
		}
		++Revision;
	}

	void Unregister(FName ContributionId)
	{
		if (Contributions.RemoveAll([ContributionId](const FMenuContribution& Contribution) { return Contribution.ContributionId == ContributionId; }) > 0)
		{
			++Revision;
		}
	}

	/** The pane's rows, for whoever extends its menus. */
	RowHandle ContextRow = InvalidRowHandle;
	RowHandle TargetRow = InvalidRowHandle;

private:
	TArray<FMenuContribution> Contributions;
	uint64 Revision = 0;
};

/** The menu bar a host's panes are generated as when its FFeatureOrchestratorHostScope names none. */
inline const FName DefaultMenuBarName("FeatureOrchestrator.MenuBar");

/**
 * Extends a given UToolMenu so that, when given a UFeatureOrchestratorMenuContext, the menu presents the
 * contributions of that associated Feature Orchestrator.
 */
UE_API void ExtendMenuWithContributions(FName Location);

}

/**
 * The context the orchestrator's menus and toolbars are generated with: which pane they are for, and its contributions.
 */
UCLASS(MinimalAPI)
class UFeatureOrchestratorMenuContext : public UObject
{
	GENERATED_BODY()

public:
	/** The contributions of the pane the menu is for. */
	TWeakPtr<UE::Editor::DataStorage::FeatureOrchestrator::FFeatureMenuModel> Menus;

	/** The pane, for its own menus (the Window menu). Null for a menu generated without one, such as a host's toolbar. */
	TWeakPtr<UE::Editor::DataStorage::FeatureOrchestrator::SFeatureOrchestratorPane> Pane;

	/** The menu bar the pane's menus are generated as, which the pane adds its Window menu to. */
	FName MenuBarName;
};

#undef UE_API
