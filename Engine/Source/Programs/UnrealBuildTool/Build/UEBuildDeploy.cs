// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Base class to handle deploy of a target for a given platform
	/// </summary>
	abstract class UEBuildDeploy
	{
		protected readonly ILogger Logger;

		public UEBuildDeploy(ILogger inLogger)
		{
			Logger = inLogger;
		}

		protected bool CopyFilesRecursively(string fromDir, string toDir)
		{
			DirectoryInfo fromDirInfo = new(fromDir);

			if (!fromDirInfo.Exists)
			{
				Logger.LogError("Cannot copy files, source directory not found: {FromDir}", fromDirInfo.FullName);
				return false;
			}

			DirectoryInfo[] dirsToCopy = fromDirInfo.GetDirectories();

			Directory.CreateDirectory(toDir);

			foreach (FileInfo fromFile in fromDirInfo.GetFiles())
			{
				try
				{
					// Ensure we can overrwrite dest file as non-read only.
					string toDestFile = Path.Combine(toDir, fromFile.Name);
					if (File.Exists(toDestFile))
					{
						File.SetAttributes(toDestFile, File.GetAttributes(toDestFile) & ~FileAttributes.ReadOnly);
					}

					fromFile.CopyTo(toDestFile, true);
				}
				catch (Exception ex)
				{
					Logger.LogError(ex, "Error while copying {FromFile} from {FromDir} to {ToDir}: {Ex}", fromFile, fromDir, toDir, ex);
					return false;
				}
			}

			foreach (DirectoryInfo subDir in dirsToCopy)
			{
				CopyFilesRecursively(subDir.FullName, Path.Combine(toDir, subDir.Name));
			}
			return true;
		}

		/// <summary>
		/// Prepare the target for deployment
		/// </summary>
		/// <param name="receipt">Receipt for the target being deployed</param>
		/// <returns>True if successful, false if not</returns>
		public virtual bool PrepTargetForDeployment(TargetReceipt receipt)
		{
			bool result = true;
			if (receipt.IsTestTarget && receipt.Launch != null)
			{
				foreach (ReceiptProperty testResourcesFolder in receipt.AdditionalProperties.FindAll(prop => prop.Name == "ResourcesFolder"))
				{
					DirectoryInfo resourceDirectoryInfo = new(testResourcesFolder.Value);
					if (resourceDirectoryInfo.Exists)
					{
						result &= CopyFilesRecursively(testResourcesFolder.Value, Path.Combine(receipt.Launch.Directory.FullName, resourceDirectoryInfo.Name));
					}
				}
			}
			return result;
		}
	}
}
