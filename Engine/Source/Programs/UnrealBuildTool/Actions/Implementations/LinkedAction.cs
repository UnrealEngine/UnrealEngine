// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Immutable;
using System.Diagnostics;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Information about an action queued to be executed
/// </summary>
[DebuggerDisplay("{StatusDescription}")]
internal class LinkedAction : IExternalAction
{
	/// <summary>
	/// The inner action instance
	/// </summary>
	public IExternalAction Inner;

	/// <summary>
	/// A target that this action contributes to
	/// </summary>
	public TargetDescriptor? Target;

	/// <summary>
	/// Set of other actions that this action depends on. This set is built when the action graph is linked.
	/// </summary>
	public HashSet<LinkedAction> PrerequisiteActions = null!;

	/// <summary>
	/// Total number of actions depending on this one.
	/// </summary>
	public int NumTotalDependentActions = 0;

	/// <summary>
	/// Additional field used for sorting that can be used to control sorting of link actions from outside
	/// </summary>
	public int SortIndex = 0;

	/// <summary>
	/// True if this action should be scheduled early. Some actions can take a long time (pch) and need to start very early
	/// If set to 1 it will propagate high priority to all its prerequisite tasks. (Note it is an int to be able to do interlocked operations)
	/// </summary>
	public int HighPriority;

	/// <summary>
	/// If set, will be output whenever the group differs to the last executed action. Set when executing multiple targets at once.
	/// </summary>
	public SortedSet<string> GroupNames = [];

	/// <summary>
	/// True if this action is up to date and only runs to restore no-write placeholders that an outdated action reads
	/// </summary>
	public bool RestoresPlaceholders;

	#region Wrapper implementation of IAction

	public ActionType ActionType => Inner.ActionType;
	public ArtifactMode ArtifactMode => Inner.ArtifactMode;
	public IEnumerable<FileItem> PrerequisiteItems => Inner.PrerequisiteItems;
	public IEnumerable<FileItem> ProducedItems => Inner.ProducedItems;
	public IEnumerable<FileItem> DeleteItems => Inner.DeleteItems;
	public CppRootPaths RootPaths => Inner.RootPaths;
	public FileItem? DependencyListFile => Inner.DependencyListFile;
	public DirectoryReference WorkingDirectory => Inner.WorkingDirectory;
	public FileReference CommandPath => Inner.CommandPath;
	public string CommandArguments => Inner.CommandArguments;
	public ImmutableArray<string> ResponseFileContents => Inner.ResponseFileContents;
	public string CommandVersion => Inner.CommandVersion;
	public string CommandDescription => Inner.CommandDescription;
	public string StatusDescription => Inner.StatusDescription;
	public bool CanExecuteRemotely => Inner.CanExecuteRemotely;
	public bool CanExecuteRemotelyWithSNDBS => Inner.CanExecuteRemotelyWithSNDBS;
	public bool CanExecuteRemotelyWithXGE => Inner.CanExecuteRemotelyWithXGE;
	public bool CanExecuteInUBA => Inner.CanExecuteInUBA;
	public bool CanExecuteInUBACrossArchitecture => Inner.CanExecuteInUBACrossArchitecture;
	public bool UBACompressOutputs => Inner.UBACompressOutputs;
	public bool UBANoWriteOutputs => Inner.UBANoWriteOutputs;
	public bool IsClangCompiler => Inner.IsClangCompiler;
	public bool DeleteProducedItemsOnError => Inner.DeleteProducedItemsOnError;
	public bool ForceWarningsAsError => Inner.ForceWarningsAsError;
	public string? FailureOutputPattern => Inner.FailureOutputPattern;
	public bool ShouldOutputStatusDescription => Inner.ShouldOutputStatusDescription;
	public bool ShouldOutputLog => Inner.ShouldOutputLog;
	public bool ProducesImportLibrary => Inner.ProducesImportLibrary;
	public bool UseActionHistory => Inner.UseActionHistory;
	public bool IsHighPriority => HighPriority != 0;
	public double Weight => Inner.Weight;
	public ActionCacheBucket CacheBucket => Inner.CacheBucket;

	public IEnumerable<ActionOutputLine> ProcessOutput(IEnumerable<ActionOutputLine> output) => Inner.ProcessOutput(output);

	#endregion

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="inner">The inner action instance</param>
	/// <param name="target"></param>
	public LinkedAction(IExternalAction inner, TargetDescriptor? target)
	{
		Inner = inner;
		Target = target;
		HighPriority = inner.IsHighPriority ? 1 : 0;
	}

	/// <summary>
	/// Increment the number of dependents, recursively
	/// </summary>
	/// <param name="visitedActions">Set of visited actions</param>
	/// <param name="isHighPriority">Propagate high priority to this and prerequisite actions</param>
	public void IncrementDependentCount(HashSet<LinkedAction> visitedActions, bool isHighPriority)
	{
		if (visitedActions.Add(this))
		{
			if (isHighPriority)
			{
				Interlocked.Exchange(ref HighPriority, 1);
			}

			Interlocked.Increment(ref NumTotalDependentActions);
			foreach (LinkedAction prerequisiteAction in PrerequisiteActions)
			{
				prerequisiteAction.IncrementDependentCount(visitedActions, isHighPriority);
			}
		}
	}
}
