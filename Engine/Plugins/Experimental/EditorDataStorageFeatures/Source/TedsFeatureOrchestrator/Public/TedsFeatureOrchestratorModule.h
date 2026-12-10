// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TedsFeatureOrchestrator.h"
#include "Modules/ModuleInterface.h"

#define UE_API TEDSFEATUREORCHESTRATOR_API

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

class FTedsFeatureOrchestratorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	UE_API static FTedsFeatureOrchestratorModule& Get();
};

} // namespace UE::Editor::DataStorage::FeatureOrchestrator

#undef UE_API
