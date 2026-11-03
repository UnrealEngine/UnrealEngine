// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

class FUICommandList;
class SWidget;
class UToolMenu;

namespace UE::Doodle
{

class SEditorOverlay;

/** Toolbar menu for the editor toolbox */
class FEditorToolbox : public TSharedFromThis<FEditorToolbox>
{
public:
	/** Called at initialization time to set the overlay owning the toolbox */
	void Initialize(TSharedRef<SEditorOverlay> InOwner);

	TSharedPtr<SEditorOverlay> GetEditorOverlay() const
	{
		return OwnerWeak.Pin();
	}

	/** Generates the toolbox widget */
	TSharedRef<SWidget> GenerateWidget(const TSharedRef<FUICommandList>& InCommandList) const;

private:
	/** Populates the entries of the toolbox */
	void PopulateToolbox(UToolMenu* InToolMenu) const;

	/** Populates the section showing the active mode, with a menu to switch to another mode */
	void PopulateModeSection(UToolMenu* InToolMenu) const;

	/** Populates the modes the overlay supports in the menu */
	void PopulateModes(UToolMenu* InToolMenu) const;

	/** Maps the share target command info, if any, to the command list of the toolbox context */
	void MapShareTargetActions(UToolMenu* InToolMenu) const;

	/** Populates the share target entries in the menu */
	void PopulateShareTargets(UToolMenu* InToolMenu) const;

	/** Overlay widget owning the toolbox instance */
	TWeakPtr<SEditorOverlay> OwnerWeak;
};

} // UE::Doodle
