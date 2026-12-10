// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;

namespace EpicGames.BuildGraph;

/// <summary>
/// Defines a aggregate within a graph, which give the combined status of one or more job steps, and allow building several steps at once.
/// </summary>
public class BgAggregate
{
	/// <summary>
	/// Name of this badge
	/// </summary>
	public string Name { get; }

	/// <summary>
	/// Set of nodes that must be run for this label to be shown.
	/// </summary>
	public HashSet<BgNode> RequiredNodes { get; } = [];

	/// <summary>
	/// Optional label applied to this aggregate's nodes (authoring-time convenience).
	/// </summary>
	public BgLabel? Label { get; set; }

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="name">Name of this aggregate</param>
	/// <param name="node">Node required for the aggregate</param>
	/// <param name="label">Optional label to apply to the aggregate's nodes</param>
	public BgAggregate(string name, BgNode node, BgLabel? label = null)
	{
		Name = name;
		RequiredNodes.Add(node);
		Label = label;
	}
		
	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="name">Name of this aggregate</param>
	/// <param name="nodes">Nodes required for the aggregate</param>
	/// <param name="label">Optional label to apply to the aggregate's nodes</param>
	public BgAggregate(string name, IEnumerable<BgNode> nodes, BgLabel? label = null)
	{
		Name = name;
		RequiredNodes.UnionWith(nodes);
		Label = label;
	}

	/// <summary>
	/// Get the name of this label
	/// </summary>
	/// <returns>The name of this label</returns>
	public override string ToString()
	{
		return Name;
	}
}