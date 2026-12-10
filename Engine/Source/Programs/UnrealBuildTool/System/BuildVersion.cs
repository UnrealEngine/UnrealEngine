// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Holds information about the current engine version
	/// </summary>
	[Serializable]
	[EpicGames.SourceGenerators.Annotations.ReadOnlyWrapper]
	public partial class BuildVersion
	{
		/// <summary>
		/// The major engine version (5 for UE5)
		/// </summary>
		public int MajorVersion { get; set; }

		/// <summary>
		/// The minor engine version
		/// </summary>
		public int MinorVersion { get; set; }

		/// <summary>
		/// The hotfix/patch version
		/// </summary>
		public int PatchVersion { get; set; }

		/// <summary>
		/// The changelist that the engine is being built from
		/// </summary>
		public int Changelist { get; set; }

		/// <summary>
		/// The changelist that the engine maintains compatibility with
		/// </summary>
		public int CompatibleChangelist { get; set; }

		/// <summary>
		/// Whether the changelist numbers are a licensee changelist
		/// </summary>
		public bool IsLicenseeVersion { get; set; }

		/// <summary>
		/// Whether the current build is a promoted build, that is, built strictly from a clean sync of the given changelist
		/// </summary>
		public bool IsPromotedBuild { get; set; }

		/// <summary>
		/// Name of the current branch, with '/' characters escaped as '+'
		/// </summary>
		public string? BranchName { get; set; }

		/// <summary>
		/// The current build id. This will be generated automatically whenever engine binaries change if not set in the default Engine/Build/Build.version.
		/// </summary>
		public string? BuildId { get; set; }

		/// <summary>
		/// The build version string
		/// </summary>
		public string? BuildVersionString { get; set; }

		/// <summary>
		/// Optional URL for a continuous integration job associated with this build version. (e.g. the job that build a set of binaries)
		/// </summary>
		public string? BuildURL { get; set; }

		/// <summary>
		/// Returns the value which can be used as the compatible changelist. Requires that the regular changelist is also set, and defaults to the 
		/// regular changelist if a specific compatible changelist is not set.
		/// </summary>
		public int EffectiveCompatibleChangelist => (Changelist != 0 && CompatibleChangelist != 0) ? CompatibleChangelist : Changelist;

		/// <summary>
		/// Try to read a version file from disk
		/// </summary>
		/// <param name="fileName">Path to the version file</param>
		/// <param name="version">The version information</param>
		/// <returns>True if the version was read successfully, false otherwise</returns>
		public static bool TryRead(FileReference fileName, [NotNullWhen(true)] out BuildVersion? version)
		{
			JsonObject? jsonObject;
			if (!JsonObject.TryRead(fileName, out jsonObject))
			{
				version = null;
				return false;
			}
			return TryParse(jsonObject, out version);
		}

		/// <summary>
		/// Get the default path to the build.version file on disk
		/// </summary>
		/// <returns>Path to the Build.version file</returns>
		public static FileReference GetDefaultFileName()
		{
			return FileReference.Combine(Unreal.EngineDirectory, "Build", "Build.version");
		}

		/// <summary>
		/// Get the default path for a target's version file.
		/// </summary>
		/// <param name="outputDirectory">The output directory for the executable. For MacOS, this is the directory containing the app bundle.</param>
		/// <param name="targetName">Name of the target being built</param>
		/// <param name="platform">Platform the target is being built for</param>
		/// <param name="configuration">The configuration being built</param>
		/// <param name="architectures">Architecture of the target being built</param>
		/// <returns>Path to the target's version file</returns>
		public static FileReference GetFileNameForTarget(DirectoryReference outputDirectory, string targetName, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, UnrealArchitectures architectures)
		{
			// Get the architecture suffix. Platforms have the option of overriding whether to include this string in filenames.
			string architectureSuffix = "";
			if (UnrealArchitectureConfig.ForPlatform(platform).RequiresArchitectureFilenames(architectures))
			{
				architectureSuffix = architectures.ToString();
			}

			// Build the output filename
			if (String.IsNullOrEmpty(architectureSuffix) && configuration == UnrealTargetConfiguration.Development)
			{
				return FileReference.Combine(outputDirectory, String.Format("{0}.version", targetName));
			}
			else
			{
				return FileReference.Combine(outputDirectory, String.Format("{0}-{1}-{2}{3}.version", targetName, platform.ToString(), configuration.ToString(), architectureSuffix));
			}
		}

		/// <summary>
		/// Parses a build version from a JsonObject
		/// </summary>
		/// <param name="jsonObject">The object to read from</param>
		/// <param name="version">The resulting version field</param>
		/// <returns>True if the build version could be read, false otherwise</returns>
		public static bool TryParse(JsonObject jsonObject, [NotNullWhen(true)] out BuildVersion? version)
		{
			BuildVersion newVersion = new();

			// Properties can't be passed as 'out' arguments, so read each field into a local first and then assign.
			if (!jsonObject.TryGetIntegerField("MajorVersion", out int majorVersion) || !jsonObject.TryGetIntegerField("MinorVersion", out int minorVersion) || !jsonObject.TryGetIntegerField("PatchVersion", out int patchVersion))
			{
				version = null;
				return false;
			}
			newVersion.MajorVersion = majorVersion;
			newVersion.MinorVersion = minorVersion;
			newVersion.PatchVersion = patchVersion;

			jsonObject.TryGetIntegerField("Changelist", out int changelist);
			newVersion.Changelist = changelist;

			jsonObject.TryGetIntegerField("CompatibleChangelist", out int compatibleChangelist);
			newVersion.CompatibleChangelist = compatibleChangelist;

			int isLicenseeVersionInt;
			jsonObject.TryGetIntegerField("IsLicenseeVersion", out isLicenseeVersionInt);
			newVersion.IsLicenseeVersion = isLicenseeVersionInt != 0;

			int isPromotedBuildInt;
			jsonObject.TryGetIntegerField("IsPromotedBuild", out isPromotedBuildInt);
			newVersion.IsPromotedBuild = isPromotedBuildInt != 0;

			jsonObject.TryGetStringField("BranchName", out string? branchName);
			newVersion.BranchName = branchName;

			jsonObject.TryGetStringField("BuildId", out string? buildId);
			newVersion.BuildId = buildId;

			jsonObject.TryGetStringField("BuildVersion", out string? buildVersionString);
			newVersion.BuildVersionString = buildVersionString;

			jsonObject.TryGetStringField("BuildURL", out string? buildURL);
			newVersion.BuildURL = buildURL;

			version = newVersion;
			return true;
		}

		/// <summary>
		/// Exports this object as Json
		/// </summary>
		/// <param name="fileName">The filename to write to</param>
		public void Write(FileReference fileName)
		{
			using (StreamWriter writer = new(fileName.FullName))
			{
				Write(writer);
			}
		}

		/// <summary>
		/// Exports this object as Json
		/// </summary>
		/// <param name="fileName">The filename to write to</param>
		/// <param name="logger">Logger for output</param>
		public void WriteIfModified(FileReference fileName, ILogger logger)
		{
			using StringWriter writer = new();
			Write(writer);
			Utils.WriteFileIfChanged(fileName, writer.ToString(), logger);
		}

		/// <summary>
		/// Exports this object as Json
		/// </summary>
		/// <param name="writer">Writer for output text</param>
		public void Write(TextWriter writer)
		{
			using (JsonWriter otherWriter = new(writer))
			{
				otherWriter.WriteObjectStart();
				WriteProperties(otherWriter);
				otherWriter.WriteObjectEnd();
			}
		}

		/// <summary>
		/// Exports this object as Json
		/// </summary>
		/// <param name="writer">The json writer to receive the version settings</param>
		/// <returns>True if the build version could be read, false otherwise</returns>
		public void WriteProperties(JsonWriter writer)
		{
			writer.WriteValue("MajorVersion", MajorVersion);
			writer.WriteValue("MinorVersion", MinorVersion);
			writer.WriteValue("PatchVersion", PatchVersion);
			writer.WriteValue("Changelist", Changelist);
			writer.WriteValue("CompatibleChangelist", CompatibleChangelist);
			writer.WriteValue("IsLicenseeVersion", IsLicenseeVersion ? 1 : 0);
			writer.WriteValue("IsPromotedBuild", IsPromotedBuild ? 1 : 0);
			writer.WriteValue("BranchName", BranchName);
			if (!String.IsNullOrEmpty(BuildId))
			{
				writer.WriteValue("BuildId", BuildId);
			}
			if (!String.IsNullOrEmpty(BuildVersionString))
			{
				writer.WriteValue("BuildVersion", BuildVersionString);
			}
			if (!String.IsNullOrEmpty(BuildURL))
			{
				writer.WriteValue("BuildURL", BuildURL);
			}
		}
	}

	/// <summary>
	/// Read-only wrapper for a BuildVersion instance
	/// </summary>
	public partial class ReadOnlyBuildVersion
	{
		/// <summary>
		/// Cached copy of the current build version
		/// </summary>
		private static ReadOnlyBuildVersion? s_currentCached;

		/// <summary>
		/// Gets the current build version
		/// </summary>
		public static ReadOnlyBuildVersion Current
		{
			get
			{
				if (s_currentCached == null)
				{
					FileReference file = BuildVersion.GetDefaultFileName();
					if (!FileReference.Exists(file))
					{
						throw new BuildException("Version file is missing ({0})", file);
					}

					BuildVersion? version;
					if (!BuildVersion.TryRead(file, out version))
					{
						throw new BuildException("Unable to read version file ({0}). Check that this file is present and well-formed JSON.", file);
					}

					s_currentCached = new ReadOnlyBuildVersion(version);
				}
				return s_currentCached;
			}
		}
	}
}
