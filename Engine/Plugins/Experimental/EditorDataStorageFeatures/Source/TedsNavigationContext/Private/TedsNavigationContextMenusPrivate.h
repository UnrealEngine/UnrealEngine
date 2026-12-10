// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

namespace UE::Editor::DataStorage::NavigationContext
{
	/**
	 * Registers the breadcrumb context menu and its default entries.
	 * Must be called from a UToolMenus startup callback with an owner scope active.
	 */
	void RegisterBreadcrumbContextMenu();
}
