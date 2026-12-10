// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace DotnetDepends;

/// <summary>
/// Exit codes of the tool, which the scripts that build AutomationTool and UnrealBuildTool act on. They're ordered by
/// how serious they are, so that the larger of two results is the one to report.
/// </summary>
internal enum ExitCode
{
	/// <summary>
	/// The project is up to date, or every record was written
	/// </summary>
	Success = 0,

	/// <summary>
	/// The project is out of date, or not every record was written
	/// </summary>
	Failure = 1,

	/// <summary>
	/// For check with --also, the project --also names is out of date as well as the one checked
	/// </summary>
	BothOutOfDate = 2,

	/// <summary>
	/// Invalid arguments or an error. It's 255 because macOS and Linux keep only the low 8 bits of an exit code.
	/// </summary>
	Error = 255,
}
