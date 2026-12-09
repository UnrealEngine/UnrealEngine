// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "IAssetProvenanceModule.h"
#include "Misc/ScopeRWLock.h"
#include "Modules/ModuleManager.h"
#include "Provenance/Interface/Asset/UnrealAssetProvenanceManager.h"
#include "Provenance/Settings/ProvenanceSettingsSynchronizer.h"
#include "Provenance/Signing/SigningSetupWorkflow.h"
#include "Sensitivity/SensitiveDataServiceRegistry.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

namespace UE::AssetProvenance
{
class FAssetProvenanceModule : public IAssetProvenanceModule
{
public:

	/** On the game thread, loads the module on demand, like IAssetProvenanceModule::Get. Off it, the module must be loaded. */
	static FAssetProvenanceModule& GetChecked();

	//~ Begin IModuleInterface Interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface Interface

	//~ Begin IAssetProvenanceModule Interface
	virtual void RegisterProvenanceStandard(FName InIdentifier, const FProvenanceStandardRegistration& InRegistration) override;
	virtual void UnregisterProvenanceStandard(FName InIdentifier) override;
	virtual ISigningSetupWorkflow& GetSigningSetupWorkflow() override { return *SigningSetupWorkflow; }
	virtual TArray<FProvenanceStandardRef> GetStandards() const override;
	virtual TOptional<FProvenanceStandardRef> GetDefaultStandard() const override;
	virtual IUnrealAssetProvenanceManager& GetProvenanceAccess() override { return *ProvenanceAccess; }
	virtual FProvenanceSettingsSnapshot GetSettingsSnapshot() const override { return SettingsSynchronizer->GetSnapshot(); }
	virtual Sensitivity::ISensitiveDataServiceRegistry& GetSensitiveDataServiceRegistry() override { return SensitiveDataServiceRegistry; }
	//~ End IAssetProvenanceModule Interface

private:

	/** The standards registered to this module, each wrapped in an FProxyProvenanceStandard. Guarded by RegisteredStandardsLock. */
	TArray<FProvenanceStandardRef> RegisteredStandards;

	/**
	 * Guards RegisteredStandards. RegisterProvenanceStandard and UnregisterProvenanceStandard write-lock it on the game thread.
	 * GetStandards and GetDefaultStandard read-lock it.
	 */
	mutable FRWLock RegisteredStandardsLock;

	Sensitivity::FSensitiveDataServiceRegistry SensitiveDataServiceRegistry;

	/** Shared with every proxy, which may outlive the module during shutdown. */
	const TSharedRef<FSigningSetupWorkflow> SigningSetupWorkflow = MakeShared<FSigningSetupWorkflow>();

	/** Publishes UProvenanceSettings to other threads. Valid between StartupModule and ShutdownModule. */
	TUniquePtr<FProvenanceSettingsSynchronizer> SettingsSynchronizer;

	/** Lives exactly as long as the module does, because it watches engine-wide delegates while it exists. */
	TUniquePtr<FUnrealAssetProvenanceManager> ProvenanceAccess;

	/** Adds the asset registry tag that says an asset's provenance records generative AI. */
	FDelegateHandle GenerativeAIAssetTagHandle;
};
}

