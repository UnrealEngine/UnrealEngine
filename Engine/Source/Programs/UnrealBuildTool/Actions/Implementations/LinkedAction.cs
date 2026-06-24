// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.Diagnostics;
using System.Linq;
using System.Threading;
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
	public int IsHighPriority;

	/// <summary>
	/// If set, will be output whenever the group differs to the last executed action. Set when executing multiple targets at once.
	/// </summary>
	public SortedSet<string> GroupNames = [];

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
	public bool bCanExecuteRemotely => Inner.bCanExecuteRemotely;
	public bool bCanExecuteRemotelyWithSNDBS => Inner.bCanExecuteRemotelyWithSNDBS;
	public bool bCanExecuteRemotelyWithXGE => Inner.bCanExecuteRemotelyWithXGE;
	public bool bCanExecuteInUBA => Inner.bCanExecuteInUBA;
	public bool bCanExecuteInUBACrossArchitecture => Inner.bCanExecuteInUBACrossArchitecture;
	public bool bIsClangCompiler => Inner.bIsClangCompiler;
	public bool bDeleteProducedItemsOnError => Inner.bDeleteProducedItemsOnError;
	public bool bForceWarningsAsError => Inner.bForceWarningsAsError;
	public bool bShouldOutputStatusDescription => Inner.bShouldOutputStatusDescription;
	public bool bShouldOutputLog => Inner.bShouldOutputLog;
	public bool bProducesImportLibrary => Inner.bProducesImportLibrary;
	public bool bUseActionHistory => Inner.bUseActionHistory;
	public bool bIsHighPriority => IsHighPriority != 0;
	public double Weight => Inner.Weight;
	public uint CacheBucket => Inner.CacheBucket;

	#endregion

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="Inner">The inner action instance</param>
	/// <param name="Target"></param>
	public LinkedAction(IExternalAction Inner, TargetDescriptor? Target)
	{
		this.Inner = Inner;
		this.Target = Target;
		IsHighPriority = Inner.bIsHighPriority ? 1 : 0;
	}

	/// <summary>
	/// Increment the number of dependents, recursively
	/// </summary>
	/// <param name="VisitedActions">Set of visited actions</param>
	/// <param name="bIsHighPriority">Propagate high priority to this and prerequisite actions</param>
	public void IncrementDependentCount(HashSet<LinkedAction> VisitedActions, bool bIsHighPriority)
	{
		if (VisitedActions.Add(this))
		{
			if (bIsHighPriority)
			{
				Interlocked.Exchange(ref IsHighPriority, 1);
			}

			Interlocked.Increment(ref NumTotalDependentActions);
			foreach (LinkedAction PrerequisiteAction in PrerequisiteActions)
			{
				PrerequisiteAction.IncrementDependentCount(VisitedActions, bIsHighPriority);
			}
		}
	}

	/// <summary>
	/// Compares two actions based on total number of sort index, priority and dependent items, descending.
	/// </summary>
	/// <param name="A">Action to compare</param>
	/// <param name="B">Action to compare</param>
	public static int Compare(LinkedAction A, LinkedAction B)
	{
		if (A.SortIndex != B.SortIndex)
		{
			return Math.Sign(A.SortIndex - B.SortIndex);
		}

		if (A.IsHighPriority != B.IsHighPriority)
		{
			return B.IsHighPriority - A.IsHighPriority;
		}

		// Primary sort criteria is total number of dependent files, up to max depth.
		if (B.NumTotalDependentActions != A.NumTotalDependentActions)
		{
			return Math.Sign(B.NumTotalDependentActions - A.NumTotalDependentActions);
		}

		// Secondary sort criteria is directory name of first produced item.
		// This will sort actions from same module closer to each other
		// Also sort in alphabetic order since when building with unity files it is likely that the last unity file is the fastest to compile
		// and we want longer actions to run earlier
		int Result = String.Compare(A.ProducedItems.FirstOrDefault()?.FullName, B.ProducedItems.FirstOrDefault()?.FullName, StringComparison.Ordinal);
		if (Result != 0)
		{
			return Math.Sign(Result);
		}

		// Third sort criteria is number of pre-requisites.
		return Math.Sign(B.PrerequisiteItems.Count() - A.PrerequisiteItems.Count());
	}
}
