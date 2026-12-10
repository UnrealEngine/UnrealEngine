// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Delegates/IDelegateInstance.h"
#include "KnowledgeBaseProvider.h"
#include "Types/KnowledgeBaseEntry.h"
#include "UObject/NameTypes.h"

class URigVMSchema;
struct FAssetData;
struct FRigVMFunction;
struct FRigVMGraphFunctionHeader;
struct FRigVMRegistryHandle;
struct FRigVMTemplate;

/**
 * A knowledge base over the nodes a Control Rig graph can place: every RigVM template, every function no
 * template owns, and every public graph function, filtered by the Control Rig schema and by the execute
 * context a node was declared for.
 *
 * One entry per template rather than per permutation, or a query about addition returns forty flavours
 * of Add. Deprecated nodes are excluded by default because several share a display name with their
 * replacement; bIncludeDeprecated adds them, tagged "deprecated". Private graph functions are left out,
 * since which ones are reachable depends on what is loaded.
 *
 * An entry whose execute context is known carries a "layer" field and "layer:<value>" tag naming the node
 * pool it comes from, "rigvm-core" or "controlrig". Control Rig sees its own layer and every layer below
 * it, so the base holds core maths and array nodes too. A pure graph function has no context and no layer.
 */
class CONTROLRIGKNOWLEDGEBASE_API FControlRigNodeKnowledgeProvider : public UE::KnowledgeBase::IKnowledgeBaseProvider
{
public:
	static const FName Alias;

	/** InAlias names a second base built with different flags; the registry allows one provider per alias. */
	explicit FControlRigNodeKnowledgeProvider(bool bInIncludeDeprecated = false, FName InAlias = Alias);
	virtual ~FControlRigNodeKnowledgeProvider() override;

	// The registry subscription is bound to this instance; a copy would unbind it when destroyed.
	UE_NONCOPYABLE(FControlRigNodeKnowledgeProvider)

	virtual FName GetAlias() const override
	{
		return ProviderAlias;
	}

	virtual FString GetDescription() const override;

	virtual void Build(TArray<UE::KnowledgeBase::FKnowledgeBaseEntry>& OutEntries) override;

private:
	/** The schema CDO: its constructor sets the execute context, so it filters without a graph behind it. */
	static const URigVMSchema* GetSchema();

	/** Compiled-in nodes change with FRigVMRegistry::OnRigVMRegistryChanged, which does not fire for graph functions. */
	void OnRegistryChanged();

	/** Graph functions change with their asset: the same asset tag URigVMBuildData reads them from. */
	void OnAssetChanged(const FAssetData& InAssetData);

	/** A rename is its own event, and the entries carry the host path. */
	void OnAssetRenamed(const FAssetData& InAssetData, const FString& InOldObjectPath);

	/** Skips a deprecated template unless bIncludeDeprecated; the schema filter has already been applied. */
	void AddTemplateEntry(const FRigVMTemplate& Template, const FRigVMRegistryHandle& Registry, TArray<UE::KnowledgeBase::FKnowledgeBaseEntry>& OutEntries) const;

	/** Only functions no template owns; the rest are covered by their template's entry. */
	void AddFunctionEntry(const FRigVMFunction& Function, const FRigVMRegistryHandle& Registry, TArray<UE::KnowledgeBase::FKnowledgeBaseEntry>& OutEntries) const;

	/** Skips a function with an execute pin the schema cannot host. */
	void AddGraphFunctionEntry(const FRigVMGraphFunctionHeader& Header, TArray<UE::KnowledgeBase::FKnowledgeBaseEntry>& OutEntries) const;

	void AddGraphFunctions(TArray<UE::KnowledgeBase::FKnowledgeBaseEntry>& OutEntries) const;

	bool bIncludeDeprecated;
	FName ProviderAlias;
	FDelegateHandle RegistryChangedHandle;
	FDelegateHandle AssetAddedHandle;
	FDelegateHandle AssetUpdatedHandle;
	FDelegateHandle AssetRemovedHandle;
	FDelegateHandle AssetRenamedHandle;
};
