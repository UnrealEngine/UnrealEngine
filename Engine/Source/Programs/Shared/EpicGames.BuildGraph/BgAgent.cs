// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using EpicGames.Core;

namespace EpicGames.BuildGraph;

/// <summary>
/// Stores a list of nodes which can be executed on a single agent
/// </summary>
public class BgAgent
{
	/// <summary>
	/// Name of this agent. Used for display purposes in a build system.
	/// </summary>
	public string Name { get; }

	/// <summary>
	/// Array of valid agent types that these nodes may run on. When running in the build system, this determines the class of machine that should
	/// be selected to run these nodes. The first defined agent type for this branch will be used.
	/// </summary>
	public List<string> PossibleTypes { get; } = [];

	/// <summary>
	/// List of nodes in this agent group.
	/// </summary>
	public List<BgNode> Nodes { get; internal set; } = [];

	/// <summary>
	/// Diagnostics to output if executing this agent
	/// </summary>
	public List<BgDiagnostic> Diagnostics { get; } = [];

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="name">Name of this agent group</param>
	/// <param name="type">Agent type to select. When running in the build system, this determines the class of machine to run on.</param>
	public BgAgent(string name, string type)
	{
		Name = name;
		PossibleTypes.Add(type);
	}

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="name">Name of this agent group</param>
	/// <param name="types">Agent types to select from, in order of preference</param>
	public BgAgent(string name, params string[] types)
	{
		Name = name;
		PossibleTypes.AddRange(types);
	}
	
	
#pragma warning disable IDE2001 // Embedded statements must be on their own line
#pragma warning disable SA1107 // Code should not contain multiple statements on one line
	/// <summary>
	/// Creates a void node (produces no tagged outputs) on this agent.
	/// </summary>
	/// <param name="name">Name of the node. Must be unique within the graph.</param>
	/// <param name="func">Function to execute for the node</param>
	/// <returns>The created node</returns>
	public BgNode AddNode(string name, Func<Task> func)
		=> new(this, name, async () => { await func(); return []; }, 0);

	/// <summary>
	/// Creates a node producing a single tagged output (a <see cref="FileSet"/>) on this agent.
	/// </summary>
	public BgNode AddNode(string name, Func<Task<FileSet>> func)
		=> new(this, name, async () => [await func()], 1);

	/// <summary>
	/// Creates a node producing 2 tagged outputs on this agent.
	/// </summary>
	public BgNode AddNode(string name, Func<Task<(FileSet, FileSet)>> func)
		=> new(this, name, async () => { (FileSet o1, FileSet o2) = await func(); return [o1, o2]; }, 2);

	/// <summary>
	/// Creates a node producing 3 tagged outputs on this agent.
	/// </summary>
	public BgNode AddNode(string name, Func<Task<(FileSet, FileSet, FileSet)>> func)
		=> new(this, name, async () => { (FileSet o1, FileSet o2, FileSet o3) = await func(); return [o1, o2, o3]; }, 3);

	/// <summary>
	/// Creates a node producing 4 tagged outputs on this agent.
	/// </summary>
	public BgNode AddNode(string name, Func<Task<(FileSet, FileSet, FileSet, FileSet)>> func)
		=> new(this, name, async () => { (FileSet o1, FileSet o2, FileSet o3, FileSet o4) = await func(); return [o1, o2, o3, o4]; }, 4);

	/// <summary>
	/// Creates a node producing 5 tagged outputs on this agent.
	/// </summary>
	public BgNode AddNode(string name, Func<Task<(FileSet, FileSet, FileSet, FileSet, FileSet)>> func)
		=> new(this, name, async () => { (FileSet o1, FileSet o2, FileSet o3, FileSet o4, FileSet o5) = await func(); return [o1, o2, o3, o4, o5]; }, 5);

	/// <summary>
	/// Creates a node producing 6 tagged outputs on this agent.
	/// </summary>
	public BgNode AddNode(string name, Func<Task<(FileSet, FileSet, FileSet, FileSet, FileSet, FileSet)>> func)
		=> new(this, name, async () => { (FileSet o1, FileSet o2, FileSet o3, FileSet o4, FileSet o5, FileSet o6) = await func(); return [o1, o2, o3, o4, o5, o6]; }, 6);

	/// <summary>
	/// Creates a node producing 7 tagged outputs on this agent.
	/// </summary>
	public BgNode AddNode(string name, Func<Task<(FileSet, FileSet, FileSet, FileSet, FileSet, FileSet, FileSet)>> func)
		=> new(this, name, async () => { (FileSet o1, FileSet o2, FileSet o3, FileSet o4, FileSet o5, FileSet o6, FileSet o7) = await func(); return [o1, o2, o3, o4, o5, o6, o7]; }, 7);

	/// <summary>
	/// Creates a node producing 8 tagged outputs on this agent. This is the maximum supported; a node
	/// needing more outputs almost certainly wants to be split into multiple nodes.
	/// </summary>
	public BgNode AddNode(string name, Func<Task<(FileSet, FileSet, FileSet, FileSet, FileSet, FileSet, FileSet, FileSet)>> func)
		=> new(this, name, async () => { (FileSet o1, FileSet o2, FileSet o3, FileSet o4, FileSet o5, FileSet o6, FileSet o7, FileSet o8) = await func(); return [o1, o2, o3, o4, o5, o6, o7, o8]; }, 8);
#pragma warning restore SA1107
#pragma warning restore IDE2001

	/// <summary>
	/// Rejects node functions returning an unsupported <see cref="Task{T}"/>. Without this overload,
	/// such functions silently bind to the <see cref="Func{TResult}"/>-of-<see cref="Task"/> overload
	/// via the Task&lt;T&gt; → Task reference conversion and their result is discarded. Never selected
	/// for supported return types: the non-generic overloads win overload resolution when parameter
	/// types match exactly.
	/// </summary>
	[Obsolete("Node functions must return Task, Task<FileSet>, or a tuple of FileSets; this function's return value would be silently discarded. To run it as a void node, wrap it in a named method returning Task.", error: true)]
	public BgNode AddNode<T>(string name, Func<Task<T>> func)
		=> throw new NotSupportedException();
}