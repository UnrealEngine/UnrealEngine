// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Manifest file (.loadorder) describing the order in which all dynamic modules should be loaded.
	/// For this reason, it's only relevant to modular builds on some platforms.
	/// 
	/// This file exists because on some non-Windows platforms dynamic modules (such as DLLs) don't support
	/// dependencies and it's our responsibility to load them in the right order (Windows DLLs know which other
	/// DLLs they rely on and these dependencies are guaranteed to be loaded first).
	/// If we fail respect this order, we're likely to get crashes e.g. when global statics are being initialized
	/// because some dereferenced globals may not be available yet (null).
	/// </summary>
	[Serializable]
	class LoadOrderManifest
	{
		/// <summary>
		/// List of all project's dynamic modules in the order in which they should be loaded.
		/// All paths are relative to the main binary's directory.
		/// </summary>
		public List<string> Libraries = [];

		/// <summary>
		/// Gets a filename for a load order manifest for a build with the given platform/configuration.
		/// </summary>
		/// <param name="appName">The modular app name being built</param>
		/// <param name="configuration">The target configuration</param>
		/// <param name="platform">The target platform</param>
		/// <param name="buildArchitectures">The architecture of the target platform</param>
		/// <returns>Filename for the app receipt</returns>
		public static string GetStandardFileName(string appName, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, UnrealArchitectures buildArchitectures)
		{
			string baseName = appName;
			if (configuration != UnrealTargetConfiguration.Development)
			{
				baseName += String.Format("-{0}-{1}", platform.ToString(), configuration.ToString());
			}
			if (UnrealArchitectureConfig.ForPlatform(platform).RequiresArchitectureFilenames(buildArchitectures))
			{
				baseName += buildArchitectures.ToString();
			}
			return String.Format("{0}.loadorder", baseName);
		}

		/// <summary>
		/// Read the load order manifest from a file.
		/// </summary>
		/// <param name="fileName">Filename to read from</param>
		/// <returns>The receipt that was read</returns>
		public static LoadOrderManifest Read(FileReference fileName)
		{
			using (StreamReader reader = new(fileName.FullName))
			{
				LoadOrderManifest manifest = new();

				while (!reader.EndOfStream)
				{
					string? library = reader.ReadLine();

					if (library != null)
					{
						manifest.Libraries.Add(library.Trim());
					}
				}

				return manifest;
			}
		}

		/// <summary>
		/// Write the load order manifest to a file.
		/// </summary>
		/// <param name="fileName">Filename to write to</param>
		public void Write(FileReference fileName)
		{
			DirectoryReference.CreateDirectory(fileName.Directory);
			using (StreamWriter writer = new(fileName.FullName))
			{
				Write(writer);
			}
		}

		/// <summary>
		/// Write the load order manifest to a text writer.
		/// </summary>
		/// <param name="writer">The writer to output to</param>
		public void Write(TextWriter writer)
		{
			foreach (string library in Libraries)
			{
				writer.WriteLine(library);
			}
		}
	}
}
