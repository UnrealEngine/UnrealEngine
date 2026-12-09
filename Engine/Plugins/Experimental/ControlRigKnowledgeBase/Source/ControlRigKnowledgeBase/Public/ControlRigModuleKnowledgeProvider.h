// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "Delegates/IDelegateInstance.h"
#include "KnowledgeBaseProvider.h"
#include "Types/KnowledgeBaseEntry.h"
#include "UObject/NameTypes.h"

struct FAssetData;
struct FPropertyChangedEvent;
class UObject;

/**
 * One entry per rig module asset, keyed by its asset path: what a modular rig needs to use the module. Searching reads
 * only asset registry data; a single-entry read loads the module and adds its interface -- connectors, promised
 * elements, public variables -- as JSON, plus the Python that adds it to a modular rig and connects and configures it.
 */
class CONTROLRIGKNOWLEDGEBASE_API FControlRigModuleKnowledgeProvider : public UE::KnowledgeBase::IKnowledgeBaseProvider
{
public:
	static const FName Alias;

	FControlRigModuleKnowledgeProvider();
	virtual ~FControlRigModuleKnowledgeProvider() override;

	// The registry subscription is bound to this instance; a copy would unbind it when destroyed.
	UE_NONCOPYABLE(FControlRigModuleKnowledgeProvider)

	virtual FName GetAlias() const override
	{
		return Alias;
	}

	virtual FString GetDescription() const override;
	virtual void Build(TArray<UE::KnowledgeBase::FKnowledgeBaseEntry>& OutEntries) override;
	virtual bool LazyEnrichEntry(const FString& InEntryId, UE::KnowledgeBase::FKnowledgeBaseEntry& InOutEntry) override;

	/** True on the game thread after a build elsewhere, which could list saved assets only. */
	virtual bool IsBuildStale() const override
	{
		return bBuiltOffGameThread && IsInGameThread();
	}

private:
	void OnAssetChanged(const FAssetData& InAssetData);
	void OnAssetRenamed(const FAssetData& InAssetData, const FString& InOldObjectPath);
	void OnSettingChanged(UObject* InSettings, FPropertyChangedEvent& InEvent);

	FDelegateHandle AssetAddedHandle;
	FDelegateHandle AssetUpdatedHandle;
	FDelegateHandle AssetRemovedHandle;
	FDelegateHandle AssetRenamedHandle;

	/** Written by Build and read by IsBuildStale, both under the registry lock. */
	bool bBuiltOffGameThread = false;
	FDelegateHandle SettingChangedHandle;
};
