// Copyright Epic Games, Inc. All Rights Reserved.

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
		/// <param name="FileName">Path to the version file</param>
		/// <param name="Version">The version information</param>
		/// <returns>True if the version was read successfully, false otherwise</returns>
		public static bool TryRead(FileReference FileName, [NotNullWhen(true)] out BuildVersion? Version)
		{
			JsonObject? jsonObject;
			if (!JsonObject.TryRead(FileName, out jsonObject))
			{
				Version = null;
				return false;
			}
			return TryParse(jsonObject, out Version);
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
		/// <param name="OutputDirectory">The output directory for the executable. For MacOS, this is the directory containing the app bundle.</param>
		/// <param name="TargetName">Name of the target being built</param>
		/// <param name="Platform">Platform the target is being built for</param>
		/// <param name="Configuration">The configuration being built</param>
		/// <param name="Architectures">Architecture of the target being built</param>
		/// <returns>Path to the target's version file</returns>
		public static FileReference GetFileNameForTarget(DirectoryReference OutputDirectory, string TargetName, UnrealTargetPlatform Platform, UnrealTargetConfiguration Configuration, UnrealArchitectures Architectures)
		{
			// Get the architecture suffix. Platforms have the option of overriding whether to include this string in filenames.
			string architectureSuffix = "";
			if (UnrealArchitectureConfig.ForPlatform(Platform).RequiresArchitectureFilenames(Architectures))
			{
				architectureSuffix = Architectures.ToString();
			}

			// Build the output filename
			if (String.IsNullOrEmpty(architectureSuffix) && Configuration == UnrealTargetConfiguration.Development)
			{
				return FileReference.Combine(OutputDirectory, String.Format("{0}.version", TargetName));
			}
			else
			{
				return FileReference.Combine(OutputDirectory, String.Format("{0}-{1}-{2}{3}.version", TargetName, Platform.ToString(), Configuration.ToString(), architectureSuffix));
			}
		}

		/// <summary>
		/// Parses a build version from a JsonObject
		/// </summary>
		/// <param name="Object">The object to read from</param>
		/// <param name="Version">The resulting version field</param>
		/// <returns>True if the build version could be read, false otherwise</returns>
		public static bool TryParse(JsonObject Object, [NotNullWhen(true)] out BuildVersion? Version)
		{
			BuildVersion newVersion = new();

			// Properties can't be passed as 'out' arguments, so read each field into a local first and then assign.
			if (!Object.TryGetIntegerField("MajorVersion", out int majorVersion) || !Object.TryGetIntegerField("MinorVersion", out int minorVersion) || !Object.TryGetIntegerField("PatchVersion", out int patchVersion))
			{
				Version = null;
				return false;
			}
			newVersion.MajorVersion = majorVersion;
			newVersion.MinorVersion = minorVersion;
			newVersion.PatchVersion = patchVersion;

			Object.TryGetIntegerField("Changelist", out int changelist);
			newVersion.Changelist = changelist;

			Object.TryGetIntegerField("CompatibleChangelist", out int compatibleChangelist);
			newVersion.CompatibleChangelist = compatibleChangelist;

			int isLicenseeVersionInt;
			Object.TryGetIntegerField("IsLicenseeVersion", out isLicenseeVersionInt);
			newVersion.IsLicenseeVersion = isLicenseeVersionInt != 0;

			int isPromotedBuildInt;
			Object.TryGetIntegerField("IsPromotedBuild", out isPromotedBuildInt);
			newVersion.IsPromotedBuild = isPromotedBuildInt != 0;

			Object.TryGetStringField("BranchName", out string? branchName);
			newVersion.BranchName = branchName;

			Object.TryGetStringField("BuildId", out string? buildId);
			newVersion.BuildId = buildId;

			Object.TryGetStringField("BuildVersion", out string? buildVersionString);
			newVersion.BuildVersionString = buildVersionString;

			Object.TryGetStringField("BuildURL", out string? buildURL);
			newVersion.BuildURL = buildURL;

			Version = newVersion;
			return true;
		}

		/// <summary>
		/// Exports this object as Json
		/// </summary>
		/// <param name="FileName">The filename to write to</param>
		public void Write(FileReference FileName)
		{
			using (StreamWriter writer = new(FileName.FullName))
			{
				Write(writer);
			}
		}

		/// <summary>
		/// Exports this object as Json
		/// </summary>
		/// <param name="FileName">The filename to write to</param>
		/// <param name="Logger">Logger for output</param>
		public void WriteIfModified(FileReference FileName, ILogger Logger)
		{
			using StringWriter writer = new();
			Write(writer);
			Utils.WriteFileIfChanged(FileName, writer.ToString(), Logger);
		}

		/// <summary>
		/// Exports this object as Json
		/// </summary>
		/// <param name="Writer">Writer for output text</param>
		public void Write(TextWriter Writer)
		{
			using (JsonWriter otherWriter = new(Writer))
			{
				otherWriter.WriteObjectStart();
				WriteProperties(otherWriter);
				otherWriter.WriteObjectEnd();
			}
		}

		/// <summary>
		/// Exports this object as Json
		/// </summary>
		/// <param name="Writer">The json writer to receive the version settings</param>
		/// <returns>True if the build version could be read, false otherwise</returns>
		public void WriteProperties(JsonWriter Writer)
		{
			Writer.WriteValue("MajorVersion", MajorVersion);
			Writer.WriteValue("MinorVersion", MinorVersion);
			Writer.WriteValue("PatchVersion", PatchVersion);
			Writer.WriteValue("Changelist", Changelist);
			Writer.WriteValue("CompatibleChangelist", CompatibleChangelist);
			Writer.WriteValue("IsLicenseeVersion", IsLicenseeVersion ? 1 : 0);
			Writer.WriteValue("IsPromotedBuild", IsPromotedBuild ? 1 : 0);
			Writer.WriteValue("BranchName", BranchName);
			if (!String.IsNullOrEmpty(BuildId))
			{
				Writer.WriteValue("BuildId", BuildId);
			}
			if (!String.IsNullOrEmpty(BuildVersionString))
			{
				Writer.WriteValue("BuildVersion", BuildVersionString);
			}
			if (!String.IsNullOrEmpty(BuildURL))
			{
				Writer.WriteValue("BuildURL", BuildURL);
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
