// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;

namespace UnrealToolbox.Tests
{
	internal static class TestDirectories
	{
		// The macOS temp folder is under the /var link, which managed tool storage rejects.
		internal static string GetTempPath()
			=> OperatingSystem.IsMacOS()
				? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "UnrealToolbox.Tests")
				: Path.GetTempPath();
	}
}
