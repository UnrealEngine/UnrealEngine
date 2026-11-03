// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Commands/Commands.h"
#include "Templates/SharedPointer.h"

namespace UE::AnimGenOffline
{
	// Editor commands for the AnimGenOffline plugin, so its actions carry default key chords and
	// stay rebindable through the editor keyboard shortcut settings.
	class FAnimGenOfflineCommands final : public TCommands<FAnimGenOfflineCommands>
	{
	public:
		FAnimGenOfflineCommands();

		//~ Begin TCommands<> overrides.
		virtual void RegisterCommands() override;
		//~ End TCommands<> overrides.

		// Generates the animations for all the outdated generator sections in the open sequence.
		TSharedPtr<FUICommandInfo> GenerateAllAnimations;
	};
} // namespace UE::AnimGenOffline
