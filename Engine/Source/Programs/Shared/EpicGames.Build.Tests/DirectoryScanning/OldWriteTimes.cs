// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.IO;
using EpicGames.Core;

namespace EpicGames.Build.Tests.DirectoryScanning;

/// <summary>
/// Gives directories write times from before the test process started, as if nothing had changed in them since.
/// </summary>
/// <remarks>
/// A time relative to the process start rather than now, since a test host can run for longer than any fixed margin.
/// </remarks>
internal static class OldWriteTimes
{
	/// <summary>
	/// Sets a directory's write time.
	/// </summary>
	/// <param name="directory">The directory</param>
	public static void Set(DirectoryReference directory) => Directory.SetLastWriteTimeUtc(directory.FullName, s_time.Value);

	/// <summary>
	/// Sets the write time of a directory and every directory under it.
	/// </summary>
	/// <param name="directory">The directory</param>
	public static void SetTree(DirectoryReference directory)
	{
		foreach (DirectoryReference subDirectory in DirectoryReference.EnumerateDirectories(directory, "*", SearchOption.AllDirectories))
		{
			Set(subDirectory);
		}
		Set(directory);
	}

	/// <summary>
	/// An hour before the test process started
	/// </summary>
	private static readonly Lazy<DateTime> s_time = new(() =>
	{
		using Process process = Process.GetCurrentProcess();
		return process.StartTime.ToUniversalTime() - TimeSpan.FromHours(1);
	});
}
