// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
