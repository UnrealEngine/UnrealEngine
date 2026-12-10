// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "UObject/NameTypes.h"

namespace UE::Editor::RevisionControl
{
	// Returns true when the active source-control provider should use lazy.
	// Lazy is driven by the items in the scroll view of the scene outliner.
	//
	// Lazy is the DEFAULT and is only disabled for URC/Skein/Lore. 
	//
	inline bool ShouldUseLazySCCMonitoring()
	{
		return ISourceControlModule::Get().GetProvider().GetName() != FName("Lore");
	}

	// When ISourceControlModule::Get().RegisterProviderChanged is broadcasted, the new provider
	// is not yet connected. 
	// This is used to distinguish between a non lore and a null/disconnected provider.
	//
	inline bool IsLazySCCProviderActive()
	{
		const FName ProviderName = ISourceControlModule::Get().GetProvider().GetName();
		return ProviderName != FName("None") && ProviderName != FName("Lore");
	}
}
