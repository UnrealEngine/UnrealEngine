// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

class FNavigationEventReadModel;
class UToolMenu;

/**
 * The "Navigation" dropdown on the Rewind Debugger toolbar, next to Camera Mode. It lists the navmeshes in use, busiest
 * first, and picks one the same way the Details dropdown does; nothing draws until one is picked.
 */
class FNavigationRewindToolbar
{
public:
	explicit FNavigationRewindToolbar(TSharedRef<FNavigationEventReadModel> InModel);
	~FNavigationRewindToolbar();

	/** The text of the toolbar button. Always "Navigation"; the picked navmesh shows as the checked menu entry. */
	static FText GetLabel();
	/** Reads the Navigation Insights setting each call, so a changed or reloaded value applies without a restart. */
	static bool IsEntryVisible();
	FText GetToolTip() const;
	/** False while no navmesh is in use (no tiles, pathfinds or rebuilds recorded), which greys the button out. */
	bool HasData() const;

private:
	void AddToToolBar();
	void MakeMenu(UToolMenu* Menu);

	TSharedRef<FNavigationEventReadModel> Model;
};
