// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Immutable;

namespace UnrealBuildTool.DependencyGraphs;

internal record class DependencyGraph<TObject, TNode>(
	ImmutableArray<TNode> Nodes,
	ImmutableDictionary<TObject, TNode> ObjectToNode,
	ImmutableDictionary<TNode, TObject> NodeToObject
)
	where TObject : notnull
	where TNode : notnull, DependencyGraphNode;
