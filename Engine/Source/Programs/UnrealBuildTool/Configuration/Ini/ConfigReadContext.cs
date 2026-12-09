// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool;

/// <summary>
/// How the config hierarchy of a key is read, besides its custom config
/// </summary>
enum ConfigReadContext
{
	/// <summary>
	/// With the command line of the current process
	/// </summary>
	ProcessCommandLine,

	/// <summary>
	/// With the arguments stored with the key
	/// </summary>
	Arguments,
}
