// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

namespace UE::AssetProvenanceEditorWorkflows
{
/** Records provenance as part of ordinary editor workflows, such as importing an asset. */
class IAssetProvenanceEditorWorkflowsModule : public IModuleInterface
{
public:

	/**
	 * Singleton-like access to this module's interface.
	 * @note Beware of calling this during the shutdown phase. Your module might have been unloaded already (@see GetPtr).
	 *
	 * @return Returns the singleton instance, loading the module on demand if needed.
	 */
	static IAssetProvenanceEditorWorkflowsModule& Get()
	{
		static const FName ModuleName = "AssetProvenanceEditorWorkflows";
		return FModuleManager::LoadModuleChecked<IAssetProvenanceEditorWorkflowsModule>(ModuleName);
	}

	/**
	 * Singleton-like access to this module's interface.
	 *
	 * @return Returns singleton instance, or null if the module isn't loaded or has been unloaded.
	 */
	static IAssetProvenanceEditorWorkflowsModule* GetPtr()
	{
		static const FName ModuleName = "AssetProvenanceEditorWorkflows";
		return FModuleManager::GetModulePtr<IAssetProvenanceEditorWorkflowsModule>(ModuleName);
	}
};
}
