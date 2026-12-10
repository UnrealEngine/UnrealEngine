// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Runtime.InteropServices;
using EpicGames.Core;

namespace EpicGames.MsBuild.Tests;

/// <summary>
/// The dotnet install running the tests, for tests that load MSBuild from it.
/// </summary>
internal sealed class RunningDotnet : IMsBuildRegistration
{
	/// <inheritdoc/>
	public DirectoryReference DotnetDirectory { get; } = DirectoryReference.Combine(new DirectoryReference(RuntimeEnvironment.GetRuntimeDirectory()), "..", "..", "..");

	/// <inheritdoc/>
	public FileReference DotnetPath => FileReference.Combine(DotnetDirectory, OperatingSystem.IsWindows() ? "dotnet.exe" : "dotnet");
}
