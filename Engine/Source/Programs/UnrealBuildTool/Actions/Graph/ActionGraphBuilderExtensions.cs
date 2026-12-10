// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	/// <param name="graph">Graph to add the action to</param>
	/// <param name="type">Type of action to create</param>
	/// <returns>New action</returns>
	public static Action CreateAction(this IActionGraphBuilder graph, ActionType type)
	{
		Action action = new(type);
		graph.AddAction(action);
		return action;
	}

	/// <summary>
	/// Creates an action which copies a file from one location to another
	/// </summary>
	/// <param name="graph">The action graph</param>
	/// <param name="sourceFile">The source file location</param>
	/// <param name="targetFile">The target file location</param>
	/// <returns>File item for the output file</returns>
	public static Action CreateCopyAction(this IActionGraphBuilder graph, FileItem sourceFile, FileItem targetFile)
	{
		Action copyAction = graph.CreateAction(ActionType.BuildProject);
		copyAction.CommandDescription = "Copy";
		copyAction.CommandPath = BuildHostPlatform.Current.Shell;
		if (BuildHostPlatform.Current.ShellType == ShellType.Cmd)
		{
			copyAction.CommandArguments = String.Format("/C \"copy /Y \"{0}\" \"{1}\" 1>nul\"", sourceFile.AbsolutePath, targetFile.AbsolutePath);
		}
		else
		{
			copyAction.CommandArguments = String.Format("-c \"cp -f \\\"{0}\\\" \\\"{1}\\\"\"", sourceFile.AbsolutePath, targetFile.AbsolutePath);
		}
		copyAction.WorkingDirectory = Unreal.EngineSourceDirectory;
		copyAction.PrerequisiteItems.Add(sourceFile);
		copyAction.ProducedItems.Add(targetFile);
		copyAction.DeleteItems.Add(targetFile);
		copyAction.StatusDescription = targetFile.Location.GetFileName();
		copyAction.CanExecuteRemotely = false;
		return copyAction;
	}

	/// <summary>
	/// Creates an action which copies a file from one location to another
	/// </summary>
	/// <param name="graph">Graph of actions to be executed. Additional actions will be added to this graph.</param>
	/// <param name="sourceFile">The source file location</param>
	/// <param name="targetFile">The target file location</param>
	/// <returns>File item for the output file</returns>
	public static FileItem CreateCopyAction(this IActionGraphBuilder graph, FileReference sourceFile, FileReference targetFile)
	{
		FileItem sourceFileItem = FileItem.GetItemByFileReference(sourceFile);
		FileItem targetFileItem = FileItem.GetItemByFileReference(targetFile);

		graph.CreateCopyAction(sourceFileItem, targetFileItem);

		return targetFileItem;
	}

	/// <summary>
	/// Creates an action which calls UBT recursively
	/// </summary>
	/// <param name="graph">The action graph</param>
	/// <param name="type">Type of the action</param>
	/// <param name="arguments">Arguments for the action</param>
	/// <param name="dependsOnUnrealBuildTool">Whether the action reruns when UBT changes</param>
	/// <returns>New action instance</returns>
	public static Action CreateRecursiveAction<T>(this IActionGraphBuilder graph, ActionType type, string arguments, bool dependsOnUnrealBuildTool = true) where T : IToolMode<T>, new()
	{
		Action newAction = graph.CreateAction(type);
		newAction.CommandPath = Unreal.DotnetPath;
		newAction.WorkingDirectory = Unreal.EngineSourceDirectory;
		// Passed by environment so the command line is stable across runs
		newAction.CommandArguments = $"\"{Unreal.UnrealBuildToolDllPath}\" -Recursive -Mode={T.Name} {arguments}";
		if (dependsOnUnrealBuildTool)
		{
			newAction.PrerequisiteItems.Add(FileItem.GetItemByFileReference(Unreal.UnrealBuildToolDllPath));
		}
		newAction.CommandDescription = T.Name;
		newAction.CanExecuteRemotely = false;
		newAction.CanExecuteRemotelyWithSNDBS = false;
		newAction.CanExecuteInUBA = false;
		return newAction;
	}

	/// <summary>
	/// Creates a text file with the given contents.  If the contents of the text file aren't changed, it won't write the new contents to
	/// the file to avoid causing an action to be considered outdated.
	/// </summary>
	/// <param name="graph">The action graph</param>
	/// <param name="absolutePath">Path to the intermediate file to create</param>
	/// <param name="contents">Contents of the new file</param>
	/// <param name="allowAsync">Allows the backend to write the file in a separate task.</param>
	/// <returns>File item for the newly created file</returns>
	public static FileItem CreateIntermediateTextFile(this IActionGraphBuilder graph, FileReference absolutePath, string contents, bool allowAsync = true)
	{
		FileItem fileItem = FileItem.GetItemByFileReference(absolutePath);
		graph.CreateIntermediateTextFile(fileItem, contents, allowAsync);
		return fileItem;
	}

	/// <summary>
	/// Creates a text file with the given contents.  If the contents of the text file aren't changed, it won't write the new contents to
	/// the file to avoid causing an action to be considered outdated.
	/// </summary>
	/// <param name="graph">The action graph</param>
	/// <param name="absolutePath">Path to the intermediate file to create</param>
	/// <param name="contentLines">Contents of the new file</param>
	/// <param name="allowAsync">Allows the backend to write the file in a separate task.</param>
	/// <returns>File item for the newly created file</returns>
	public static FileItem CreateIntermediateTextFile(this IActionGraphBuilder graph, FileReference absolutePath, IEnumerable<string> contentLines, bool allowAsync = true)
	{
		FileItem fileItem = UnrealBuildBase.FileItem.GetItemByFileReference(absolutePath);
		graph.CreateIntermediateTextFile(fileItem, contentLines, allowAsync);
		return fileItem;
	}
}
