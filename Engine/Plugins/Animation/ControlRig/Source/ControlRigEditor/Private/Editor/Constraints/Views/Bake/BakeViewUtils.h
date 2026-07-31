// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

class SWidget;

namespace UE::ControlRigEditor
{
class FBakeConstraintsViewModel;

/** Builds the menu shown by the Quick Bake button's dropdown: the quick-bake settings, wrapped in menu chrome. */
TSharedRef<SWidget> CreateQuickBakeMenu(const TSharedRef<FBakeConstraintsViewModel>& InViewModel);

/** Builds the details view editing InViewModel's quick-bake settings. */
TSharedRef<SWidget> CreateQuickBakeSettingsView(const TSharedRef<FBakeConstraintsViewModel>& InViewModel);
}
