// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections;
using System.Collections.Generic;

#pragma warning disable CA2227 // Collection properties should be read only
#pragma warning disable CA1034 // Nested types should not be visible

namespace EpicGames.Core
{

	/// <summary>
	/// The list of references projects needs to be both the path to the project and the
	/// target build time from that project.
	/// </summary>
	public class CsProjBuildRecordRef
	{
		/// <summary>
		/// Name of the referenced project
		/// </summary>
		public string ProjectPath { get; set; } = String.Empty;

		/// <summary>
		/// The time that the target assembly was built (read from the file after the build)
		/// </summary>
		public DateTime TargetBuildTime { get; set; } = DateTime.Now;

		/// <summary>
		/// Content hash (XxHash3) of the referenced project's target assembly, used to accept the
		/// reference when the build time differs but the assembly is unchanged, and to tell whether
		/// this project's copy of the assembly is out of date.
		/// </summary>
		public ulong? TargetHash { get; set; }

		/// <summary>
		/// Content hash (XxHash3) of the referenced project's reference assembly that this project was last built against,
		/// so that this project need not be rebuilt for a change that leaves the referenced project's public API alone
		/// </summary>
		public ulong? RefAssemblyHash { get; set; }
	}

	/// <summary>
	/// Acceleration structure:
	/// used to encapsulate a full set of dependencies for an msbuild project - explicit and globbed
	/// These files are written to Intermediate/ScriptModules
	/// </summary>
	public class CsProjBuildRecord
	{
		/// <summary>
		/// Version number making it possible to quickly invalidate written records.
		/// </summary>
		public static readonly int CurrentVersion = 16;

		/// <summary>
		/// Build configuration for valid written records
		/// </summary>
		public static readonly string CurrentConfiguration
#if DEBUG
		= "Debug";
#else
		= "Development";
#endif

		/// <summary>
		/// Version number for this record
		/// </summary>
		public int Version { get; set; } = -1;

		/// <summary>
		/// .NET runtime version when the target assembly was built
		/// </summary>
		public Version RuntimeVersion { get; set; } = Environment.Version;

		/// <summary>
		/// Path to the .csproj project file, relative to the location of the build record .json file
		/// </summary>
		public string? ProjectPath { get; set; }

		/// <summary>
		/// The time that the target assembly was built (read from the file after the build)
		/// </summary>
		public DateTime TargetBuildTime { get; set; }

		/// <summary>
		/// Content hash (XxHash3) of the target assembly, used to accept the target when the build
		/// time differs but the assembly is unchanged
		/// </summary>
		public ulong? TargetHash { get; set; }

		/// <summary>
		/// The build configuration for the target assembly when built
		/// </summary>
		public string TargetConfiguration { get; set; } = CurrentConfiguration;

		/// <summary>
		/// Whether the project is a plugin.
		/// </summary>
		public bool IsPluginProject { get; set; }

		/// <summary>
		/// Content hash (XxHash3) of the deps.json of the host the project was last built by, whose assemblies are left out
		/// of the outputs of script modules and UBT plugins (see <see cref="ICsProjBuildHook.GetHostDepsFileHash"/>). Null
		/// for other projects, and until a build succeeds.
		/// </summary>
		public ulong? HostDepsFileHash { get; set; }

		/// <summary>
		/// Content hash (XxHash3) of the deps.json the last build left beside a script module or UBT plugin's target, which
		/// lists the files its dependencies load from. Null for other projects, and until a build succeeds.
		/// </summary>
		public ulong? DepsFileHash { get; set; }

		/// <summary>
		/// Environment variables the project reads while it is evaluated, such as a platform SDK's location, with the values it
		/// was last built with, empty for one that wasn't set. Each value is null until a build succeeds.
		/// </summary>
		public Dictionary<string, string?> EnvironmentVariables { get; set; } = [];

		// all following paths are relative to the project directory, the directory containing ProjectPath 

		/// <summary>
		/// assembly (dll) location
		/// </summary>
		public string? TargetPath { get; set; }

		/// <summary>
		/// Location of the reference assembly that projects referencing this one compile against, or null if it produces none
		/// </summary>
		public string? RefAssemblyPath { get; set; }

		/// <summary>
		/// Projects this one references directly, stored as relative paths.
		/// </summary>
		public List<string> DirectProjectReferences { get; set; } = [];

		/// <summary>
		/// Every project this one references directly or transitively, along with build time and content hash.
		/// </summary>
		public List<CsProjBuildRecordRef> AllProjectReferences { get; set; } = [];

		/// <summary>
		/// file dependencies. Any globs are resolved
		/// </summary>
		public HashSet<string> Dependencies { get; set; } = [];

		/// <summary>
		/// Content hash (XxHash3) per dependency, used to accept a dependency whose timestamp is
		/// newer than the target but whose content is unchanged (e.g. a re-sync or touch)
		/// </summary>
		public Dictionary<string, ulong> DependencyHashes { get; set; } = [];

		/// <summary>
		/// A glob pattern
		/// </summary>
		public class Glob
		{
			/// <summary>
			/// Type of item, or Import for the path of an import with a wildcard
			/// </summary>
			public string? ItemType { get; set; }

			/// <summary>
			/// Paths to include
			/// </summary>
			public List<string>? Include { get; set; }

			/// <summary>
			/// Patterns from the Exclude attribute beside the Include. Files they match are left out of this glob only.
			/// </summary>
			public List<string>? Exclude { get; set; }

			/// <summary>
			/// Patterns from the Remove items of the same type that follow the Include, such as Gauntlet's
			/// <c>Compile Remove="Tests/**/*.cs"</c>. Unlike Exclude, they take files out after they've been added,
			/// whichever item element added them.
			/// </summary>
			public List<string>? Remove { get; set; }
		}

		/// <summary>
		/// List of globs
		/// </summary>
		public List<Glob> Globs { get; set; } = [];

		/// <summary>
		/// Files evaluation tested for, such as each Directory.Build.props in a search of the parent directories, with
		/// whether each existed. A directory doesn't count as one.
		/// </summary>
		public Dictionary<string, bool> FileProbes { get; set; } = [];

		/// <summary>
		/// Files or directories evaluation tested for, such as with Exists() in a condition, with whether each existed.
		/// </summary>
		public Dictionary<string, bool> PathProbes { get; set; } = [];

		/// <summary>
		/// Get an environment variable's value case-insensitively to match MSBuild.
		/// </summary>
		/// <param name="name">Name of the variable</param>
		public static string GetEnvironmentVariable(string name)
		{
			string? value = Environment.GetEnvironmentVariable(name);

			// Environment variables are case-insensitive on Windows.
			if (value == null && !OperatingSystem.IsWindows())
			{
				foreach (DictionaryEntry variable in Environment.GetEnvironmentVariables())
				{
					if (String.Equals((string)variable.Key, name, StringComparison.OrdinalIgnoreCase))
					{
						value = (string?)variable.Value;
						break;
					}
				}
			}
			return value ?? String.Empty;
		}
	}

	/// <summary>
	/// Represents the status of a build record.  When read from disk, the status will start
	/// as being unknown.  Then through the validation process, it will either become valid
	/// or invalid.
	/// </summary>
	public enum CsProjBuildRecordStatus
	{
		/// <summary>
		/// Status of the build record is unknown
		/// </summary>
		Unknown,

		/// <summary>
		/// The build record is valid and doesn't require rebuild
		/// </summary>
		Valid,

		/// <summary>
		/// The build record is invalid
		/// </summary>
		Invalid,

		/// <summary>
		/// The build record is invalid only because a referenced project is not valid; the record's
		/// own structure (dependencies, globs, target path) is still accurate and can be reused,
		/// skipping an msbuild evaluation of the project. The project itself must still be rebuilt.
		/// </summary>
		InvalidReference,
	};

	/// <summary>
	/// Represents a runtime build record entry that isn't persisted.  Aside from the build record, it 
	/// contains the project file and build record file reference.  Also the "need to build" status
	/// of the record.
	/// </summary>
	public class CsProjBuildRecordEntry
	{

		/// <summary>
		/// Location of the csproj file
		/// </summary>
		public FileReference ProjectFile { get; }

		/// <summary>
		/// Location of the build record
		/// </summary>
		public FileReference BuildRecordFile { get; }

		/// <summary>
		/// The persisted build record
		/// </summary>
		public CsProjBuildRecord BuildRecord { get; }

		/// <summary>
		/// Status of the build record
		/// </summary>
		public CsProjBuildRecordStatus Status { get; set; } = CsProjBuildRecordStatus.Unknown;

		/// <summary>
		/// When the status is invalid, the reason the build record was invalidated
		/// </summary>
		public string? InvalidReason { get; set; }

		/// <summary>
		/// Construct a new entry
		/// </summary>
		/// <param name="projectFile">Project file reference</param>
		/// <param name="buildRecordFile">Build record file reference</param>
		/// <param name="buildRecord">Persisted build record</param>
		public CsProjBuildRecordEntry(FileReference projectFile, FileReference buildRecordFile, CsProjBuildRecord buildRecord)
		{
			ProjectFile = projectFile;
			BuildRecordFile = buildRecordFile;
			BuildRecord = buildRecord;
		}
	}
}
