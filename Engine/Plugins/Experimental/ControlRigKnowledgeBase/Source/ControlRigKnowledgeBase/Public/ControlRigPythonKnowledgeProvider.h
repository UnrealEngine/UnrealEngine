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

/**
 * One entry per Control Rig asset -- modular rig, rig module or graph rig -- keyed by its asset path. Searching reads
 * only asset registry data; a single-entry read loads the asset and adds the Python script that rebuilds it as a new
 * asset, as the rig's editor writes it (GeneratePythonContextCommands, then GeneratePythonCommands).
 */
class CONTROLRIGKNOWLEDGEBASE_API FControlRigPythonKnowledgeProvider : public UE::KnowledgeBase::IKnowledgeBaseProvider
{
public:
	static const FName Alias;

	/** Appended to the source package's name to make the path the script creates its asset at. */
	static const TCHAR* const TargetPathSuffix;

	FControlRigPythonKnowledgeProvider();
	virtual ~FControlRigPythonKnowledgeProvider() override;

	// The registry subscription is bound to this instance; a copy would unbind it when destroyed.
	UE_NONCOPYABLE(FControlRigPythonKnowledgeProvider)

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

	/** The full script for one asset, or empty with OutError set. Loads the asset; game thread only. */
	static FString GenerateScript(const FString& InAssetPath, FString& OutError);

private:
	void OnAssetChanged(const FAssetData& InAssetData);
	void OnAssetRenamed(const FAssetData& InAssetData, const FString& InOldObjectPath);

	FDelegateHandle AssetAddedHandle;
	FDelegateHandle AssetUpdatedHandle;
	FDelegateHandle AssetRemovedHandle;
	FDelegateHandle AssetRenamedHandle;

	/** Written by Build and read by IsBuildStale, both under the registry lock. */
	bool bBuiltOffGameThread = false;
};
