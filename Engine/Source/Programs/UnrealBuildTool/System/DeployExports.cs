// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// General deploy support functions, exported for UAT
	/// </summary>
	public static class DeployExports
	{
		/// <summary>
		/// The max length of the deploy folder name.
		/// </summary>
		public const int DeployFolderMaxLength = 50;

		/// <summary>
		/// Gets the default deploy folder name on the format ShortProjectName-RootDirectoryName-UserName,
		/// truncated to DeployFolderMaxLength characters, with dots '.' and whitespace ' ' stripped.
		/// </summary>
		/// <param name="shortProjectName">Project to deploy</param>
		/// <returns>The default deploy folder name.</returns>
		public static string GetDefaultDeployFolder(string shortProjectName)
		{
			string deployFolder = String.Format("{0}-{1}-{2}",
				shortProjectName,
				Unreal.RootDirectory.GetDirectoryName(),
				Environment.UserName);

			deployFolder = deployFolder.Replace(" ", "", StringComparison.Ordinal);
			deployFolder = deployFolder.Replace(".", "", StringComparison.Ordinal);

			if (deployFolder.Length > DeployFolderMaxLength)
			{
				deployFolder = deployFolder.Substring(0, DeployFolderMaxLength);
				char[] charsToTrim = ['-'];
				deployFolder = deployFolder.Trim(charsToTrim);
			}

			return deployFolder;
		}
	}
}
