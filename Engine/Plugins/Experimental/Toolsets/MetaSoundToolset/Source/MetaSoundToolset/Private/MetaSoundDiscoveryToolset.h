// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaSoundToolsetTypes.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "MetaSoundDiscoveryToolset.generated.h"

/**
 * What a MetaSound graph can be built from -- node classes, interfaces, data types and pages.
 *
 * Read-only and builder-agnostic: callable before any builder exists.
 */
UCLASS(BlueprintType, MinimalAPI)
class UMetaSoundDiscoveryToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	//~ Begin UToolsetDefinition interface
	virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End UToolsetDefinition interface

	/**
	 * Registered node classes matching Pattern, best first, one group per node. Highest versions only;
	 * no deprecated classes. No pins: describe the chosen class before wiring it.
	 *
	 * The session's first call waits on the asset scan, so an empty result means nothing matched.
	 *
	 * Every term must match the class triple, display name, description, keywords or category.
	 * Ranked by match strength, an exact name first; ties rank UE before Experimental. Asset
	 * MetaSounds are listed loaded or not, and match by asset name.
	 *
	 * @param Pattern Whitespace-separated terms. Empty matches all.
	 * @param Inputs Keep classes with these input types. Entries AND; "|" ORs within one, e.g.
	 *               ["Audio", "Float|Int32"]. Exact, case-insensitive: "Float" misses "Float:Array".
	 * @param Outputs Same, for outputs.
	 * @param bIncludeNonAddable Include what cannot be added to a graph: Input / Output / Literal /
	 *                           Variable / Template scaffolding, non-Referenceable MetaSounds.
	 * @param MaxResults Groups to return. 0 or less returns all.
	 * @param FirstResult Groups to skip.
	 * @param MaxPerGroup Variants or suffixes to list per group, applied only where it at least
	 *                    halves the list. 0 or less lists all.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundDiscoveryToolset")
	static UMetaSoundNodeClassSearchAsyncResult* FindNodeClasses(
		const FString& Pattern,
		const TArray<FString>& Inputs,
		const TArray<FString>& Outputs,
		bool bIncludeNonAddable = false,
		int32 MaxResults = 20,
		int32 FirstResult = 0,
		int32 MaxPerGroup = 8);

	/**
	 * A registered class's default pins, without adding a node. Resolves the highest version. Errors
	 * when no class has that name.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundDiscoveryToolset")
	static FMetaSoundNodeClassPins DescribeNodeClass(
		const FString& Namespace,
		const FString& Name,
		const FString& Variant);

	/** Every registered MetaSound interface, at its highest registered version. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundDiscoveryToolset")
	static TArray<FMetasoundFrontendVersion> FindInterfaces();

	/**
	 * Registered MetaSound data types matching Pattern, exact name first.
	 *
	 * TypeName is the spelling every data-type argument on this surface expects.
	 *
	 * @param Pattern Whitespace-separated terms, each of which must appear in the type's name or
	 *                display name. Terms AND, matched as case-insensitive substrings, so "wave" gives
	 *                WaveAsset and WaveAsset:Array both. Empty returns every registered type.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundDiscoveryToolset")
	static TArray<UE::MetaSoundToolset::FMetaSoundToolsetDataTypeInfo> FindDataTypes(const FString& Pattern);

	/**
	 * Page names the project declares, Default first -- the set AddGraphPage draws from. A name means
	 * the same page on every MetaSound. For the pages one asset carries, read Pages off a graph record.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundDiscoveryToolset")
	static TArray<FName> FindRegisteredPages();
};
