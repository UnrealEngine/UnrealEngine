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
	/** The whole graph in one call: interfaces, graph I/O with defaults, nodes, edges. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static UE::MetaSoundToolset::FMetaSoundGraph DescribeGraph(const FString& BuilderName,
		const FString& Page = TEXT(""));

	/** Every node on Page, interface and graph-I/O nodes included. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static TArray<UE::MetaSoundToolset::FMetaSoundNode> FindAllNodes(const FString& BuilderName,
		const FString& Page = TEXT(""));

	/**
	 * Every edge on Page, addressed by node ref.
	 * Edges whose pin names do not resolve against the document are dropped, not reported.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static TArray<UE::MetaSoundToolset::FMetaSoundConnection> FindAllConnections(const FString& BuilderName,
		const FString& Page = TEXT(""));

	/**
	 * A node's input and output pins. Re-read refs per page: a duplicated page keeps the ids it was
	 * copied from, an independently built one does not.
	 * Errors when the ref names no node; a node that resolves but declares no pins reads back empty.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static UE::MetaSoundToolset::FMetaSoundNodeInterface GetNodeInterface(const FString& BuilderName,
		const FString& Node, const FString& Page = TEXT(""));

	/** Graph inputs as Name / DataType, with the default set on Page. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static TArray<UE::MetaSoundToolset::FMetaSoundGraphMember> FindGraphInputs(const FString& BuilderName,
		const FString& Page = TEXT(""));

	/** Graph outputs as Name / DataType. Outputs carry no default, so Default is empty. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static TArray<UE::MetaSoundToolset::FMetaSoundGraphMember> FindGraphOutputs(const FString& BuilderName);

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
	static TArray<UE::MetaSoundToolset::FMetaSoundPageInfo> FindGraphPages(const FString& BuilderName);

	/** Graph-input defaults on Page. Inputs with no default there are omitted. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static TArray<UE::MetaSoundToolset::FMetaSoundDefaultInfo> FindGraphInputDefaults(
		const FString& BuilderName, const FString& Page = TEXT(""));

	/**
	 * Compares two pages across topology and paged input defaults. Every array empty means they match.
	 *
	 * Matches by class, not id, so independently built pages compare usefully. Counts are significant:
	 * ten wave players against four reports six extras -- how many differ, not which.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "MetaSoundInspectionToolset")
	static UE::MetaSoundToolset::FMetaSoundPageDiff DiffPages(const FString& BuilderName,
		const FString& PageA, const FString& PageB);
};
