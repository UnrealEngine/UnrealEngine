// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.MsBuild;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Loads MSBuild from the SDK of the engine's dotnet install, for <see cref="MSBuildFile"/>
/// </summary>
internal sealed class MSBuildRegistration : IMsBuildRegistration
{
	/// <summary>
	/// The registration
	/// </summary>
	static readonly MSBuildRegistration s_instance = new();

	/// <inheritdoc/>
	public DirectoryReference DotnetDirectory => Unreal.DotnetDirectory;

	/// <inheritdoc/>
	public FileReference DotnetPath => Unreal.DotnetPath;

	/// <summary>
	/// Registers MSBuild. Must run before the first method that uses an MSBuild type is compiled.
	/// </summary>
	public static void Register() => MsBuildSupport.RegisterMsBuildPath(s_instance);
}
