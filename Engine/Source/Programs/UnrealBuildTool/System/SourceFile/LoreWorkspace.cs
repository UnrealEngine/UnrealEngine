// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Lore workspace checks for UBT modes that would otherwise run "p4 edit"; Lore working files only need to be writable.
	/// </summary>
	internal static class LoreWorkspace
	{
		/// <summary>
		/// True when the engine root is a Lore repository (has a .lore directory) or LORE_WORKSPACE is set, as in UAT's auto-detection.
		/// </summary>
		public static bool IsLore { get; } = DirectoryReference.Exists(DirectoryReference.Combine(Unreal.RootDirectory, ".lore")) || !String.IsNullOrEmpty(Environment.GetEnvironmentVariable("LORE_WORKSPACE"));

		/// <summary>Clears the read-only attribute so the mode can write the file.</summary>
		public static void MakeWritable(FileReference File)
		{
			FileReference.MakeWriteable(File);
		}
	}
}
