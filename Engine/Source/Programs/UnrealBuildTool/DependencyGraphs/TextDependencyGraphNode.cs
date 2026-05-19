// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.DependencyGraphs;

internal class TextDependencyGraphNode(string name) : DependencyGraphNode
{
	public override string Name => name;
}
