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
	/**
	 * Registered node classes, best match first, collapsed to one result per node.
	 *
	 * Every term must match somewhere -- class triple, display name, description, keywords or
	 * category -- and results rank by how strongly they matched, with a query that simply is a
	 * node's name ranked above anything that merely contains the same words. Keywords and categories
	 * rank a result without being returned on it.
	 *
	 * Results that answer the query equally well are then ordered by namespace: UE first, Experimental
	 * last. This only separates equals, so it never moves a better match down.
	 *
	 * Classes differing only in the variant segment of their triple are the same node offered over
	 * several data types or channel configurations, so they come back as one group carrying a list of
	 * variant names rather than one result each. Pick a variant by its name -- "Mono", "Audio by
	 * Float" -- and the group's Namespace and Name are the rest of the triple. Only the highest
	 * registered version of a class is listed, and that is the one describing and adding resolve, so
	 * the group's MajorVersion is there to read rather than to pass back.
	 *
	 * Some nodes leave the variant unused and spend their name on the configuration instead, one class
	 * per channel count and input count -- "Audio Mixer (Mono, 2)". Those group on the name's stem and
	 * fill Suffixes instead of Variants, and their triple is the group's Name and one suffix joined by
	 * a space, with no variant. Exactly one of the two lists is ever populated.
	 *
	 * Neither pins nor per-variant descriptions are included, since a wide query returns mostly
	 * candidates to discard and either is payload spent to rule them out. Call DescribeNodeClass for
	 * the pin interface of the variant you settle on, and do that before wiring it rather than
	 * guessing pin names.
	 *
	 * Only classes that can be added to a graph are returned; the generated Input / Output /
	 * Literal / Variable / Template scaffolding needs bIncludeNonAddable. Asset MetaSounds appear
	 * only while their asset is loaded, and deprecated classes never appear at all -- the underlying
	 * listing drops them, so bIncludeNonAddable does not bring them back.
	 *
	 * @param Pattern Whitespace-separated terms. Empty matches everything.
	 * @param Accepts Keep classes taking these input types. Entries AND, "|" within an entry ORs,
	 *                e.g. ["Audio", "Float|Int32"]. Exact case-insensitive, so "Float" does not
	 *                match "Float:Array". Filters before grouping, so a group lists only the variants
	 *                that passed. Does not affect rank.
	 * @param Returns Same, over output pin types.
	 * @param bIncludeNonAddable Include the generated scaffolding.
	 * @param MaxResults How many groups to return. 0 or less returns everything from FirstResult on.
	 * @param FirstResult How many groups to skip. The order depends only on the query, so the same
	 *                    slice comes back on every call.
	 * @param MaxPerGroup How many variants or suffixes to list per group, applied only where it at
	 *                    least halves the list -- a group a little over is listed whole rather than
	 *                    cut to an unrepresentative sample of itself. TotalClasses reports how many
	 *                    matched either way, so a cut is visible rather than silent. 0 or less lists
	 *                    every one, which for a node registered per data type is a long list.
	 * @param bRefresh Rebuild the per-process listing after a plugin registers new classes.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundDiscoveryToolset")
	static UE::MetaSoundToolset::FMetaSoundNodeClassSearchResult FindNodeClasses(
		const FString& Pattern,
		const TArray<FString>& Accepts,
		const TArray<FString>& Returns,
		bool bIncludeNonAddable = false,
		int32 MaxResults = 20,
		int32 FirstResult = 0,
		int32 MaxPerGroup = 8,
		bool bRefresh = false);

	/**
	 * A registered class's default pins, without adding a node. For a class triple already in hand.
	 *
	 * Resolves the highest registered version, which is the one FindNodeClasses lists and the one to
	 * add, so there is no version to state. Errors when no class of that name is registered.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundDiscoveryToolset")
	static UE::MetaSoundToolset::FMetaSoundNodeInterface DescribeNodeClass(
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
	static TArray<UE::MetaSoundToolset::FMetaSoundDataTypeInfo> FindDataTypes(const FString& Pattern);

	/**
	 * Page names the project declares, Default first -- the set AddGraphPage draws from. A name means
	 * the same page on every MetaSound. For the pages one asset carries, read Pages off a graph record.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundDiscoveryToolset")
	static TArray<FName> FindRegisteredPages();
};
