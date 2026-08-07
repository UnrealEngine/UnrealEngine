// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

class SWidget;

namespace UE::ControlRigEditor
{
class FBakeConstraintsViewModel;

/** Builds the menu shown by the Bake button's dropdown: the bake settings, wrapped in menu chrome. */
TSharedRef<SWidget> CreateBakeSettingsMenu(const TSharedRef<FBakeConstraintsViewModel>& InViewModel);

/** Builds the details view editing InViewModel's bake settings. */
TSharedRef<SWidget> CreateBakeSettingsView(const TSharedRef<FBakeConstraintsViewModel>& InViewModel);
}
