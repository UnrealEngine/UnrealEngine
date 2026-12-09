// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

class FUICommandList;

namespace UE::AssetProvenanceUI
{
class FProvenanceNavigationViewModel;
struct FProvenanceViewerViewModels;

/** Binds FProvenanceViewerCommands to the provenance viewer's view models. */
class FProvenanceViewerCommandBinder : public FNoncopyable
{
public:

	/** FProvenanceViewerCommands must be registered. */
	explicit FProvenanceViewerCommandBinder(const FProvenanceViewerViewModels& InViewModels);

	const TSharedRef<FUICommandList>& GetCommandList() const { return CommandList; }

private:

	const TSharedRef<FProvenanceNavigationViewModel> NavigationViewModel;

	const TSharedRef<FUICommandList> CommandList;
};
}
