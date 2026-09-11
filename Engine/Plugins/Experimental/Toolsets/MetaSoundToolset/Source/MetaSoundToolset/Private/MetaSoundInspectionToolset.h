// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaSoundToolsetTypes.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "MetaSoundInspectionToolset.generated.h"

/**
 * What is on a MetaSound builder right now. Read-only.
 *
 * Topology, node ids and graph-input defaults are per page. Tools reading them take a Page, empty for
 * the targeted one; reads never move the builder. Graph outputs and interfaces are document-wide.
 */
UCLASS(BlueprintType, MinimalAPI)
class UMetaSoundInspectionToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/** The whole document in one call: interfaces, graph I/O with defaults, nodes, edges. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static UE::MetaSoundToolset::FMetaSoundToolsetDocument DescribeGraph(const FString& BuilderName,
		const FString& Page = TEXT(""));

	/**
	 * Every node on Page, interface and graph-I/O nodes included.
	 *
	 * Read DisplayName and AssetPath to tell what a node is: a nested patch or source registers its
	 * class name off the asset's GUID, so ClassName alone does not name it.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static TArray<UE::MetaSoundToolset::FMetaSoundToolsetNode> FindAllNodes(const FString& BuilderName,
		const FString& Page = TEXT(""));

	/**
	 * Every edge on Page, addressed by node ref.
	 * Edges whose pin names do not resolve against the document are dropped, not reported.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static TArray<UE::MetaSoundToolset::FMetaSoundToolsetConnection> FindAllConnections(const FString& BuilderName,
		const FString& Page = TEXT(""));

	/**
	 * A node's input and output pins, with the value on each. Re-read refs per page: a duplicated page
	 * keeps the ids it was copied from, an independently built one does not.
	 * Errors when the ref names no node; a node that resolves but declares no pins reads back empty.
	 *
	 * Each input reports the class's Default and the Value authored onto this node, so an inherited
	 * value is distinguishable from one that was set. A pin with bIsConnected uses neither -- the edge
	 * feeding it wins -- so read connections before concluding a value is what the graph runs on.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static UE::MetaSoundToolset::FMetaSoundToolsetNodeInterface GetNodeInterface(const FString& BuilderName,
		const FString& Node, const FString& Page = TEXT(""));

	/** Graph inputs as Name / DataType, with the default set on Page. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static TArray<UE::MetaSoundToolset::FMetaSoundToolsetGraphMember> FindGraphInputs(const FString& BuilderName,
		const FString& Page = TEXT(""));

	/** Graph outputs as Name / DataType. Outputs carry no default, so Default is empty. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static TArray<UE::MetaSoundToolset::FMetaSoundToolsetGraphMember> FindGraphOutputs(const FString& BuilderName);

	/** Interfaces declared on this builder. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static TArray<FMetasoundFrontendVersion> FindBuilderInterfaces(const FString& BuilderName);

	/** Ids of the input nodes an interface contributes on the build page; empty when undeclared. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static TArray<FGuid> FindInterfaceInputNodes(const FString& BuilderName, const FString& InterfaceName);

	/** Ids of the output nodes an interface contributes on the build page; empty when undeclared. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static TArray<FGuid> FindInterfaceOutputNodes(const FString& BuilderName, const FString& InterfaceName);

	// ---------- Pages ----------

	/**
	 * Pages this asset carries, naming which one mutations target.
	 * For the wider set a page can be added from, call FindRegisteredPages.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static TArray<UE::MetaSoundToolset::FMetaSoundToolsetPageInfo> FindGraphPages(const FString& BuilderName);

	/** Graph-input defaults on Page. Inputs with no default there are omitted. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static TArray<UE::MetaSoundToolset::FMetaSoundToolsetDefaultInfo> FindGraphInputDefaults(
		const FString& BuilderName, const FString& Page = TEXT(""));

	/**
	 * Compares two pages across topology and paged input defaults. Every array empty means they match.
	 *
	 * Matches by class, not id, so independently built pages compare usefully. Counts are significant:
	 * ten wave players against four reports six extras -- how many differ, not which.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static UE::MetaSoundToolset::FMetaSoundToolsetPageDiff DiffPages(const FString& BuilderName,
		const FString& PageA, const FString& PageB);
};
