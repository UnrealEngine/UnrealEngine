// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using EpicGames.Core;
using Microsoft.Build.Locator;

namespace EpicGames.MsBuild;

/// <summary>
/// Support for loading MSBuild assemblies from a dotnet install.
/// </summary>
public static class MsBuildSupport
{
	private static bool s_hasRegisteredMsBuildPath = false;
	private static readonly Lock s_lock = new();

	/// <summary>
	/// Register our bundled dotnet installation to be used by Microsoft.Build
	/// This needs to happen in a function called before the first use of any Microsoft.Build types
	/// </summary>
	public static void RegisterMsBuildPath(IMsBuildRegistration hook)
	{
		if (s_hasRegisteredMsBuildPath)
		{
			return;
		}

		lock (s_lock)
		{
			if (s_hasRegisteredMsBuildPath)
			{
				return;
			}

			MSBuildLocator.RegisterMSBuildPath(FindSdkDirectory(hook.DotnetDirectory).FullName);

			s_hasRegisteredMsBuildPath = true;
		}
	}

	/// <summary>
	/// Finds the SDK of a dotnet install that has only one, as the engine's bundled install does.
	/// </summary>
	/// <remarks>
	/// A directory counts as an SDK only if it holds dotnet.dll, as with dotnet --list-sdks, since
	/// a sync can leave an old SDK's empty directories behind.
	/// </remarks>
	/// <param name="dotnetDirectory">Directory of the dotnet install</param>
	/// <returns>The SDK's directory</returns>
	/// <exception cref="InvalidOperationException">The install has no SDK, or more than one</exception>
	internal static DirectoryReference FindSdkDirectory(DirectoryReference dotnetDirectory)
	{
		DirectoryReference sdksDirectory = DirectoryReference.Combine(dotnetDirectory, "sdk");
		List<DirectoryReference> sdkDirectories;
		try
		{
			IEnumerable<DirectoryReference> sdkCandidates = DirectoryReference.EnumerateDirectories(sdksDirectory);
			sdkDirectories = [.. sdkCandidates.Where(static x => FileReference.Exists(FileReference.Combine(x, "dotnet.dll")))];
		}
		catch (DirectoryNotFoundException)
		{
			sdkDirectories = [];
		}

		if (sdkDirectories.Count != 1)
		{
			string found = sdkDirectories.Count == 0
				? "none"
				: String.Join(", ", sdkDirectories.Select(x => x.GetDirectoryName()).Order(StringComparer.Ordinal));
			throw new InvalidOperationException($"Expected only one sdk installed for bundled dotnet in {sdksDirectory}; found {found}");
		}
		return sdkDirectories[0];
	}
}
