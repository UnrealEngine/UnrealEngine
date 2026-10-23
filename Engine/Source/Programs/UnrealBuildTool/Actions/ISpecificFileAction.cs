// Copyright Epic Games, Inc. All Rights Reserved.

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
}
