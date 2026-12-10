// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace UnrealBuildTool.Tests;

[TestClass]
public class ActionGraphTests
{
	/// <summary>
	/// Object file that the library is linked from.
	/// </summary>
	private const string LibraryObjectName = "Lib.o";

	/// <summary>
	/// Library file name without its extension.
	/// </summary>
	private const string LibraryName = "Lib";

	/// <summary>
	/// Debug info generated from the library.
	/// </summary>
	private const string DebugInfoName = "Lib.debug";

	/// <summary>
	/// Object file that the executable is linked from.
	/// </summary>
	private const string ExecutableObjectName = "Main.o";

	/// <summary>
	/// Executable linked against the library.
	/// </summary>
	private const string ExecutableName = "Main";

	/// <summary>
	/// Time added to a file's last write time to make it newer than every other file in the graph.
	/// </summary>
	private static readonly TimeSpan s_newerOffset = TimeSpan.FromHours(1);

	/// <summary>
	/// A library object that is newer than the library outdates the library link and its debug info, but not the executable link against the library.
	/// </summary>
	/// <param name="libraryExtension">Extension of the library file</param>
	[TestMethod]
	[DataRow(".dylib")]
	[DataRow(".so")]
	public void NewerLibraryObjectOutdatesLibraryLinkAndDebugInfo(string libraryExtension)
	{
		List<string> expected = [LibraryName + libraryExtension, DebugInfoName];
		CollectionAssert.AreEquivalent(expected, GetOutdatedProducedFileNames(libraryExtension, LibraryObjectName));
	}

	/// <summary>
	/// A library that is newer than its debug info outdates the debug info, but not the executable link against the library.
	/// </summary>
	/// <param name="libraryExtension">Extension of the library file</param>
	[TestMethod]
	[DataRow(".dylib")]
	[DataRow(".so")]
	public void NewerLibraryOutdatesDebugInfo(string libraryExtension)
	{
		List<string> expected = [DebugInfoName];
		CollectionAssert.AreEquivalent(expected, GetOutdatedProducedFileNames(libraryExtension, LibraryName + libraryExtension));
	}

	/// <summary>
	/// Links a library that produces an import library, generates debug info from it and links an executable against it, makes one file newer than the others and runs the outdated check with outdated import libraries ignored.
	/// </summary>
	/// <param name="libraryExtension">Extension of the library file</param>
	/// <param name="newerFileName">Name of the file to make newer than the others</param>
	/// <returns>Names of the files produced by the outdated actions</returns>
	private static List<string> GetOutdatedProducedFileNames(string libraryExtension, string newerFileName)
	{
		DirectoryReference root = DirectoryReference.Combine(new DirectoryReference(Path.GetTempPath()), Guid.NewGuid().ToString());
		DirectoryReference.CreateDirectory(root);
		try
		{
			string libraryFileName = LibraryName + libraryExtension;

			// Written in build order, so that each produced file is not older than the files it is made from
			string[] fileNames = [LibraryObjectName, libraryFileName, DebugInfoName, ExecutableObjectName, ExecutableName];
			foreach (string fileName in fileNames)
			{
				FileReference.WriteAllText(FileReference.Combine(root, fileName), fileName);
			}
			FileReference.SetLastWriteTimeUtc(FileReference.Combine(root, newerFileName), DateTime.UtcNow + s_newerOffset);

			Action libraryLink = CreateAction(ActionType.Link, root, [LibraryObjectName], libraryFileName);
			libraryLink.ProducesImportLibrary = true;
			LinkedAction linkedLibraryLink = new(libraryLink, null) { PrerequisiteActions = [] };
			LinkedAction linkedDebugInfo = new(CreateAction(ActionType.GenerateDebugInfo, root, [libraryFileName], DebugInfoName), null) { PrerequisiteActions = [linkedLibraryLink] };
			LinkedAction linkedExecutableLink = new(CreateAction(ActionType.Link, root, [ExecutableObjectName, libraryFileName], ExecutableName), null) { PrerequisiteActions = [linkedLibraryLink] };

			List<LinkedAction> outdatedActions = ActionGraph.GetActionsToExecute([linkedLibraryLink, linkedDebugInfo, linkedExecutableLink], new CppDependencyCache(), new ActionHistory(), ignoreOutdatedImportLibraries: true, NullLogger.Instance);
			return [.. outdatedActions.SelectMany(x => x.ProducedItems).Select(x => x.Location.GetFileName())];
		}
		finally
		{
			DirectoryReference.Delete(root, true);
		}
	}

	/// <summary>
	/// Creates an action that reads and writes files in the given directory.
	/// </summary>
	/// <param name="actionType">Type of the action</param>
	/// <param name="root">Directory that holds the files</param>
	/// <param name="prerequisiteFileNames">Names of the files that the action reads</param>
	/// <param name="producedFileName">Name of the file that the action writes</param>
	/// <returns>The new action</returns>
	private static Action CreateAction(ActionType actionType, DirectoryReference root, string[] prerequisiteFileNames, string producedFileName)
	{
		Action action = new(actionType)
		{
			CommandPath = FileReference.Combine(root, "Tool"),
			CommandArguments = producedFileName,
		};
		action.PrerequisiteItems.UnionWith(prerequisiteFileNames.Select(x => FileItem.GetItemByFileReference(FileReference.Combine(root, x))));
		action.ProducedItems.Add(FileItem.GetItemByFileReference(FileReference.Combine(root, producedFileName)));
		return action;
	}
}
