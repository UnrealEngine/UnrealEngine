// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Interface that is used when -SingleFile=xx is used on the cmd line to make specific files compile
/// Actions that has this interface can be used to create real actions that can compile the specific files
/// </summary>
internal interface ISpecificFileAction
{
	/// <summary>
	/// The directory this action can create actions for
	/// </summary>
	DirectoryReference RootDirectory { get; }

	/// <summary>
	/// Creates an action for a specific file. It can return null if for example file extension is not handled
	/// </summary>
	IExternalAction? CreateAction(FileItem sourceFile, ILogger logger);

	/// <summary>
	/// Gets an output subdirectory unique to the file's source directory
	/// </summary>
	/// <param name="sourceFile">File to compile</param>
	/// <returns>Subdirectory such as "SF/1a2b"</returns>
	static string GetOutputSubdirectory(FileItem sourceFile)
	{
		return $"SF/{IoHash.Compute(sourceFile.Location.Directory.FullName).ToString()[..4]}";
	}

	/// <summary>
	/// Writes a .cpp file that includes the header
	/// </summary>
	/// <param name="header">Header to include</param>
	/// <param name="rootPaths">Root paths to spell the include with</param>
	/// <param name="location">Path to write</param>
	/// <returns>The written file</returns>
	static FileItem WriteHeaderCpp(FileItem header, CppRootPaths rootPaths, FileReference location)
	{
		List<string> generatedHeaderCppContents = UEBuildModuleCPP.GenerateHeaderCpp(header.Name, UEToolChain.NormalizeDefaultCommandLinePath(header.Location, rootPaths));
		FileItem headerCpp = FileItem.GetItemByFileReference(location);
		File.WriteAllLines(headerCpp.FullName, generatedHeaderCppContents);
		return headerCpp;
	}
}
