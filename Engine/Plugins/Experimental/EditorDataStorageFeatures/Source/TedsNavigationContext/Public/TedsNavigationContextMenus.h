// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "TedsNavigationContextController.h"
#include "TedsNavigationTargetProvider.h"
#include "UObject/Object.h"

#include "TedsNavigationContextMenus.generated.h"

/**
 * The UToolMenus context object provided to breadcrumb context menus.
 *
 * Right-clicking a breadcrumb opens the menu named by the navigation context's FNavigationBreadcrumbMenuColumn, or the
 * default menu (GetDefaultMenuName()) when the context has none. A custom menu can keep the default entries by being
 * registered with the default menu as its parent. Entries fetch this from the FToolMenuContext with
 * FindContext<UTedsNavigationBreadcrumbMenuContext>().
 */
UCLASS(MinimalAPI, Transient)
class UTedsNavigationBreadcrumbMenuContext : public UObject
{
	GENERATED_BODY()

public:
	/** The menu shown for breadcrumbs of a navigation context that doesn't name its own. */
	static FName GetDefaultMenuName()
	{
		return TEXT("TedsNavigationContext.BreadcrumbContextMenu");
	}

	/** The default menu's section holding Copy Path and Close. */
	static inline const FName TargetSectionName = TEXT("Target");

	/** Whether the data storage and the rows this context refers to are still available. */
	TEDSNAVIGATIONCONTEXT_API bool IsValid() const;

	/** A controller for the navigation context that owns the breadcrumb. */
	UE::Editor::DataStorage::NavigationContext::FNavigationController GetNavigationController() const
	{
		return UE::Editor::DataStorage::NavigationContext::FNavigationController(DataStorage, NavigationContextRow);
	}

	UE::Editor::DataStorage::ICoreProvider* DataStorage = nullptr;

	/** The navigation context row that owns the breadcrumb. */
	UE::Editor::DataStorage::RowHandle NavigationContextRow = UE::Editor::DataStorage::InvalidRowHandle;

	/** The target row the breadcrumb represents. */
	UE::Editor::DataStorage::RowHandle TargetRow = UE::Editor::DataStorage::InvalidRowHandle;

	/** The view row connecting the navigation context to the target. */
	UE::Editor::DataStorage::RowHandle ViewRow = UE::Editor::DataStorage::InvalidRowHandle;

	/** The resolved path the breadcrumb displays. */
	UE::Editor::DataStorage::NavigationContext::FPathInfo PathInfo;
};
