// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Framework/Docking/TabManager.h"
#include "Templates/Function.h"
#include "TedsFeatureOrchestratorSpaces.h"

/**
 * What the orchestrator does with a Feature Space's layout, which is an ordinary tab manager layout. The tab states of a
 * layout are changed on a copy made through the layout's own JSON form, as FLayout has no way to change them in place.
 */
namespace UE::Editor::DataStorage::FeatureOrchestrator::SpaceLayout
{

/** The state of every tab of every area of the layout, floating ones included. */
TMap<FName, ETabState::Type> GetTabStates(const FTabManager::FLayout& Layout);

/** Whether every tab the space requires is registered. */
bool IsAvailable(const FFeatureSpaceDefinition& Space, const TSet<FName>& RegisteredTabs);

/** A copy of the layout, with each tab's state replaced by what the function returns for it. */
TSharedRef<FTabManager::FLayout> WithTabStates(const FTabManager::FLayout& Layout, TFunctionRef<ETabState::Type(FName TabId, ETabState::Type State)> GetState);

/** The layout to restore for a space: tabs that aren't registered, and contextual ones, closed where they are. */
TSharedRef<FTabManager::FLayout> MakeAppliedLayout(const FFeatureSpaceDefinition& Space, const TSet<FName>& RegisteredTabs);

/**
 * The layout to keep for a space from the live one. A tab that is only closed because it isn't registered, or because
 * it is contextual, keeps the state the space gave it, so the space opens it again once it is available.
 */
TSharedRef<FTabManager::FLayout> MakeUpdatedLayout(const FTabManager::FLayout& Live, const FFeatureSpaceDefinition& Space, const TSet<FName>& RegisteredTabs);

/** The tabs the space requires: those its layout opens, but for the optional and contextual ones. */
TSet<FName> GetRequiredTabs(const FFeatureSpaceDefinition& Space);

/**
 * The optional tabs of a layout saved over a space, so saving never makes the space require more: every tab it opens that
 * the space doesn't require, but for its contextual ones.
 */
TSet<FName> MakeSavedOptionalTabs(const FTabManager::FLayout& Saved, const FFeatureSpaceDefinition& SavedOver);

/** Whether two definitions lay the tabs out the same way. */
bool HasSameLayout(const FFeatureSpaceDefinition& A, const FFeatureSpaceDefinition& B);

}
