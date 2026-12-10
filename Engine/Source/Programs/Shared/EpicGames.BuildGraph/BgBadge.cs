// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;

namespace EpicGames.BuildGraph;

/// <summary>
/// Defines a badge which gives an at-a-glance summary of part of the build, and can be displayed in UGS
/// </summary>
public class BgBadge
{
	/// <summary>
	/// Name of this badge
	/// </summary>
	public string Name { get; }

	/// <summary>
	/// Depot path to the project that this badge applies to. Used for filtering in UGS.
	/// </summary>
	public string Project { get; }

	/// <summary>
	/// The changelist to post the badge for
	/// </summary>
	public int Change { get; }

	/// <summary>
	/// Set of nodes that this badge reports the status of
	/// </summary>
	public HashSet<BgNode> Nodes { get; } = [];

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="name">Name of this report</param>
	/// <param name="project">Depot path to the project that this badge applies to</param>
	/// <param name="change">The changelist to post the badge for</param>
	public BgBadge(string name, string project, int change)
	{
		Name = name;
		Project = project;
		Change = change;
	}

	/// <summary>
	/// Get the name of this badge
	/// </summary>
	/// <returns>The name of this badge</returns>
	public override string ToString()
	{
		return Name;
	}
}