// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"

namespace UE::AnimGenOffline
{
	class FAnimGenOfflineRuntimeModule final : public IModuleInterface
	{
	public:
		//~ Begin IModuleInterface overrides.
		virtual void StartupModule() override;
		virtual void ShutdownModule() override;
		//~ End IModuleInterface overrides.
	};
} // namespace UE::AnimGenOffline
