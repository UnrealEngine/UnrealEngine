// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;

namespace EpicGames.Core
{

	/// <summary>
	/// This interface exists to allow the CsProjBuilder in EpicGames.MsBuild to call back out
	/// into EpicGames.Build.  It is EXTREMELY important that any type definitions that must be 
	/// referenced or implemented in EpicGames.Build for use by EpicGame.MsBuild *NOT* be defined
	/// in EpicGames.MsBuild.  If they are, there is a strong chance of running into an issue 
	/// gathering types (Assembly.GetTypes()) on EpicGames.Build.  
	/// </summary>
	public interface ICsProjBuildHook : IMsBuildRegistration
	{
		/// <summary>
		/// Test the cache for a given file to get the last write time of the given file 
		/// </summary>
		/// <param name="basePath">Base path of the file.</param>
		/// <param name="relativeFilePath">Relative path of the file</param>
		/// <returns>Last write time of the file.</returns>
		DateTime GetLastWriteTime(DirectoryReference basePath, string relativeFilePath);

		/// <summary>
		/// Test the cache for a given file to get the last write time of the given file 
		/// </summary>
		/// <param name="basePath">Base path of the file.</param>
		/// <param name="relativeFilePath">Relative path of the file</param>
		/// <returns>Last write time of the file.</returns>
		DateTime GetLastWriteTime(string basePath, string relativeFilePath);

		/// <summary>
		/// Test the cache for a given file to get the content hash (XxHash3) of the given file
		/// </summary>
		/// <param name="basePath">Base path of the file.</param>
		/// <param name="relativeFilePath">Relative path of the file</param>
		/// <returns>Content hash of the file.</returns>
		ulong GetFileHash(string basePath, string relativeFilePath);

		/// <summary>
		/// Content hash (XxHash3) of the running host's deps.json, if the project is a script module or UBT plugin, which
		/// leaves the host's assemblies out of its output and deps.json
		/// </summary>
		/// <param name="projectFile">Project file</param>
		/// <returns>The hash, or null if the project is not a plugin or the host has no deps.json</returns>
		ulong? GetHostDepsFileHash(FileReference projectFile);

		/// <summary>
		/// Return the build record directory for the given base path (i.e. engine dir or project dir)
		/// </summary>
		/// <param name="basePath">The base path for the directory</param>
		/// <returns>Directory for the build records</returns>
		DirectoryReference GetBuildRecordDirectory(DirectoryReference basePath);

		/// <summary>
		/// Validate the given build records for the given projects
		/// </summary>
		/// <param name="buildRecords">Build records being validated.  This also includes build records for dependencies.</param>
		/// <param name="projectPaths">Paths of the projects</param>
		void ValidateRecursively(Dictionary<FileReference, CsProjBuildRecordEntry> buildRecords, IReadOnlyCollection<FileReference> projectPaths);

		/// <summary>
		/// (Optional) Sets of existing build records that are valid
		/// </summary>
		/// <param name="records">The records to set</param>
		void SetValidBuildRecords(IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> records);

		/// <summary>
		/// (Optional) Collection of existing build records for projects already been registered as valid, which could be skipped when building
		/// </summary>
		IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> ValidBuildRecords { get; }

		/// <summary>
		/// (Optional) Collection of existing build records that are invalid only because a referenced project
		/// is not valid; their structure can be reused without evaluating the project, but the project must
		/// still be rebuilt
		/// </summary>
		IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> ReusableBuildRecords { get; }

		/// <summary>
		/// (Optional) Collection of existing build records that were invalid in their own right. These projects
		/// must be rebuilt even if a freshly generated record validates, because a fresh record is derived from
		/// the current on-disk state and cannot see that the existing target was built from different sources
		/// </summary>
		IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> InvalidBuildRecords { get; }

		/// <summary>
		/// Unreal engine directory
		/// </summary>
		DirectoryReference EngineDirectory { get; }

		/// <summary>
		/// Directory for files generated while building. An installed engine's directory is read-only, so for one this
		/// is a per-user directory, shared by every installed engine.
		/// </summary>
		DirectoryReference WritableEngineDirectory { get; }
	}
}
