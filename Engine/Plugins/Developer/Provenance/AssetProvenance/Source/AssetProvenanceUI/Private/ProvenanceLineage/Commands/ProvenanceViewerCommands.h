// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/Commands/Commands.h"
#include "Templates/SharedPointer.h"

class FUICommandInfo;

namespace UE::AssetProvenanceUI
{
/** The commands of the provenance viewer. Registered by the module for as long as it is loaded. */
class FProvenanceViewerCommands : public TCommands<FProvenanceViewerCommands>
{
public:

	FProvenanceViewerCommands();

	//~ Begin TCommands Interface
	virtual void RegisterCommands() override;
	//~ End TCommands Interface

	/** Shows the previously viewed provenance. Alt+Left, or the mouse's back button. */
	TSharedPtr<FUICommandInfo> GoBack;

	/** Shows the provenance Back left. Alt+Right, or the mouse's forward button. */
	TSharedPtr<FUICommandInfo> GoForward;
};
}
