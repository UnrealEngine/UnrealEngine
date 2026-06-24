// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Extension methods for IActionGraphBuilder classes
/// </summary>
static class ActionGraphBuilderExtensions
{
	/// <summary>
	/// Creates a new action to be built as part of this target
	/// </summary>
	/// <param name="Graph">Graph to add the action to</param>
	/// <param name="Type">Type of action to create</param>
	/// <returns>New action</returns>
	public static Action CreateAction(this IActionGraphBuilder Graph, ActionType Type)
	{
		Action Action = new Action(Type);
		Graph.AddAction(Action);
		return Action;
	}

	/// <summary>
	/// Creates an action which copies a file from one location to another
	/// </summary>
	/// <param name="Graph">The action graph</param>
	/// <param name="SourceFile">The source file location</param>
	/// <param name="TargetFile">The target file location</param>
	/// <returns>File item for the output file</returns>
	public static Action CreateCopyAction(this IActionGraphBuilder Graph, FileItem SourceFile, FileItem TargetFile)
	{
		Action CopyAction = Graph.CreateAction(ActionType.BuildProject);
		CopyAction.CommandDescription = "Copy";
		CopyAction.CommandPath = BuildHostPlatform.Current.Shell;
		if (BuildHostPlatform.Current.ShellType == ShellType.Cmd)
		{
			CopyAction.CommandArguments = String.Format("/C \"copy /Y \"{0}\" \"{1}\" 1>nul\"", SourceFile.AbsolutePath, TargetFile.AbsolutePath);
		}
		else
		{
			CopyAction.CommandArguments = String.Format("-c \"cp -f \\\"{0}\\\" \\\"{1}\\\"\"", SourceFile.AbsolutePath, TargetFile.AbsolutePath);
		}
		CopyAction.WorkingDirectory = Unreal.EngineSourceDirectory;
		CopyAction.PrerequisiteItems.Add(SourceFile);
		CopyAction.ProducedItems.Add(TargetFile);
		CopyAction.DeleteItems.Add(TargetFile);
		CopyAction.StatusDescription = TargetFile.Location.GetFileName();
		CopyAction.bCanExecuteRemotely = false;
		return CopyAction;
	}

	/// <summary>
	/// Creates an action which copies a file from one location to another
	/// </summary>
	/// <param name="Graph">Graph of actions to be executed. Additional actions will be added to this graph.</param>
	/// <param name="SourceFile">The source file location</param>
	/// <param name="TargetFile">The target file location</param>
	/// <returns>File item for the output file</returns>
	public static FileItem CreateCopyAction(this IActionGraphBuilder Graph, FileReference SourceFile, FileReference TargetFile)
	{
		FileItem SourceFileItem = FileItem.GetItemByFileReference(SourceFile);
		FileItem TargetFileItem = FileItem.GetItemByFileReference(TargetFile);

		Graph.CreateCopyAction(SourceFileItem, TargetFileItem);

		return TargetFileItem;
	}

	/// <summary>
	/// Creates an action which calls UBT recursively
	/// </summary>
	/// <param name="Graph">The action graph</param>
	/// <param name="Type">Type of the action</param>
	/// <param name="Arguments">Arguments for the action</param>
	/// <returns>New action instance</returns>
	public static Action CreateRecursiveAction<T>(this IActionGraphBuilder Graph, ActionType Type, string Arguments) where T : IToolMode<T>, new()
	{
		Action NewAction = Graph.CreateAction(Type);
		NewAction.CommandPath = Unreal.DotnetPath;
		NewAction.WorkingDirectory = Unreal.EngineSourceDirectory;
		NewAction.CommandArguments = $"\"{Unreal.UnrealBuildToolDllPath}\" -Session=\"{UnrealBuildTool.SessionIdentifier}\" -Mode={T.Name} {Arguments}";
		NewAction.CommandDescription = T.Name;
		NewAction.bCanExecuteRemotely = false;
		NewAction.bCanExecuteRemotelyWithSNDBS = false;
		NewAction.bCanExecuteInUBA = false;
		return NewAction;
	}

	/// <summary>
	/// Creates a text file with the given contents.  If the contents of the text file aren't changed, it won't write the new contents to
	/// the file to avoid causing an action to be considered outdated.
	/// </summary>
	/// <param name="Graph">The action graph</param>
	/// <param name="AbsolutePath">Path to the intermediate file to create</param>
	/// <param name="Contents">Contents of the new file</param>
	/// <param name="AllowAsync">Allows the backend to write the file in a separate task.</param>
	/// <returns>File item for the newly created file</returns>
	public static FileItem CreateIntermediateTextFile(this IActionGraphBuilder Graph, FileReference AbsolutePath, string Contents, bool AllowAsync = true)
	{
		FileItem FileItem = FileItem.GetItemByFileReference(AbsolutePath);
		Graph.CreateIntermediateTextFile(FileItem, Contents, AllowAsync);
		return FileItem;
	}

	/// <summary>
	/// Creates a text file with the given contents.  If the contents of the text file aren't changed, it won't write the new contents to
	/// the file to avoid causing an action to be considered outdated.
	/// </summary>
	/// <param name="Graph">The action graph</param>
	/// <param name="AbsolutePath">Path to the intermediate file to create</param>
	/// <param name="ContentLines">Contents of the new file</param>
	/// <param name="AllowAsync">Allows the backend to write the file in a separate task.</param>
	/// <returns>File item for the newly created file</returns>
	public static FileItem CreateIntermediateTextFile(this IActionGraphBuilder Graph, FileReference AbsolutePath, IEnumerable<string> ContentLines, bool AllowAsync = true)
	{
		FileItem FileItem = UnrealBuildBase.FileItem.GetItemByFileReference(AbsolutePath);
		Graph.CreateIntermediateTextFile(FileItem, ContentLines, AllowAsync);
		return FileItem;
	}
}
