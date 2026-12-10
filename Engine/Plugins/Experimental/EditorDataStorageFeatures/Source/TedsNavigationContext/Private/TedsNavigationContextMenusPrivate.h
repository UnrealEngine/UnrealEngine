// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::Editor::DataStorage::NavigationContext
{
	/**
	 * Registers the breadcrumb context menu and its default entries.
	 * Must be called from a UToolMenus startup callback with an owner scope active.
	 */
	void RegisterBreadcrumbContextMenu();
}
