// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace EpicGames.Horde.Artifacts
{
	/// <summary>
	/// Naming convention for the top-level wrapper directory used inside a step-output
	/// (temp-storage) artifact's content tree.
	/// </summary>
	public static class ArtifactBlockLayout
	{
		/// <summary>
		/// Prefix used for a block's wrapper directory name.
		/// </summary>
		public const string BlockDirectoryPrefix = "block";

		/// <summary>
		/// Gets the wrapper directory name used to store data for the given output block.
		/// </summary>
		/// <param name="blockName">Name of the output block, or empty/null for the default block.</param>
		public static string GetBlockDirectoryName(string blockName)
		{
			if (String.IsNullOrEmpty(blockName))
			{
				return BlockDirectoryPrefix;
			}
			else
			{
				return $"{BlockDirectoryPrefix}-{blockName}";
			}
		}

		/// <summary>
		/// Determines whether a directory name matches the block wrapper naming convention.
		/// </summary>
		/// <param name="name">Directory name to test.</param>
		public static bool IsBlockDirectoryName(string name)
		{
			return name == BlockDirectoryPrefix || name.StartsWith($"{BlockDirectoryPrefix}-", StringComparison.Ordinal);
		}
	}
}
