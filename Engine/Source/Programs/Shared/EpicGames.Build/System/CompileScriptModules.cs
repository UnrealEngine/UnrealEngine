// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.IO.Hashing;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.ExceptionServices;
using System.Text.Json;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.MsBuild;
using Microsoft.Extensions.FileSystemGlobbing;
using Microsoft.Extensions.FileSystemGlobbing.Abstractions;
using Microsoft.Extensions.Logging;

namespace UnrealBuildBase
{
	public static class CompileScriptModule
	{
		[Flags]
		public enum BuildFlags
		{
			/// <summary>
			/// No build flags specified
			/// </summary>
			None = 0,

			/// <summary>
			/// Do not allow compiles of any projects
			/// </summary>
			NoCompile = 1 << 0,

			/// <summary>
			/// If not compiling, generate error if target does not exist
			/// </summary>
			ErrorOnMissingTarget = 1 << 1,

			/// <summary>
			/// When NoCompile options are specified, this flag will test to see if the build records
			/// are valid.  But the results of that test are currently ignored.  Only the existence of the
			/// target path is considered.
			/// 
			/// When NoCompile options are not specified, then the validity of the build records will be used
			/// to test to see if project files need building.  If ForceCompile is specified, then this flag
			/// serves no useful purpose.  If this flag is not specified, then ForceCompile is assumed.
			/// </summary>
			UseBuildRecords = 1 << 2,

			/// <summary>
			/// Force compile when the NoCompile options aren't specified regardless of the 
			/// state of the build records.
			/// </summary>
			ForceCompile = 1 << 3,
		}

		internal class Hook : ICsProjBuildHook
		{
			private readonly ILogger _logger;
			private readonly ConcurrentDictionary<string, DateTime> _writeTimes = [];
			private readonly ConcurrentDictionary<string, ulong> _fileHashes = [];
			/// <summary>
			/// Gets the directory holding the build records of the projects under a base directory
			/// </summary>
			private readonly Func<DirectoryReference, DirectoryReference> _getBuildRecordDirectory;

			/// <summary>
			/// Gets the hash of the deps.json of the host whose assemblies a project's build leaves out, if any
			/// </summary>
			private readonly Func<FileReference, ulong?> _getHostDepsFileHash;

			private Dictionary<FileReference, CsProjBuildRecordEntry> _validBuildRecords = [];
			private Dictionary<FileReference, CsProjBuildRecordEntry> _reusableBuildRecords = [];
			private Dictionary<FileReference, CsProjBuildRecordEntry> _invalidBuildRecords = [];

			// The running host's deps.json, which CsProjBuilder lists the host's assemblies from
			private static readonly Lazy<ulong?> s_hostDepsFileHash = new(() =>
			{
				string? hostLocation = Assembly.GetEntryAssembly()?.Location;
				if (String.IsNullOrEmpty(hostLocation))
				{
					return null;
				}
				string depsFile = Path.ChangeExtension(hostLocation, ".deps.json");
				return File.Exists(depsFile) ? XxHash3.HashToUInt64(File.ReadAllBytes(depsFile)) : (ulong?)null;
			});

			public Hook(ILogger inLogger, Rules.RulesFileType inRulesFileType)
			{
				_logger = inLogger;
				string buildRecordDirectory;
				switch (inRulesFileType)
				{
					case Rules.RulesFileType.AutomationModule:
						buildRecordDirectory = "ScriptModules";
						break;
					case Rules.RulesFileType.UbtPlugin:
						buildRecordDirectory = "ScriptModules.UBT";
						break;
					default:
						throw new ArgumentException("Unexpected rules file type");
				}
				_getBuildRecordDirectory = basePath => DirectoryReference.Combine(basePath, "Intermediate", buildRecordDirectory);
				_getHostDepsFileHash = GetPluginHostDepsFileHash;
			}

			/// <summary>
			/// Initializes a new instance of the <see cref="Hook"/> class for projects built outside a script module
			/// build, whose build records are all in one directory.
			/// </summary>
			/// <param name="logger">Logger for output</param>
			/// <param name="buildRecordDirectory">Directory holding the build records</param>
			public Hook(ILogger logger, DirectoryReference buildRecordDirectory)
			{
				_logger = logger;
				_getBuildRecordDirectory = _ => buildRecordDirectory;

				// Only a script module build gives UnrealEngine.CSharp.targets a host whose assemblies to leave out
				_getHostDepsFileHash = _ => null;
			}

			public DateTime GetLastWriteTime(DirectoryReference basePath, string relativeFilePath)
			{
				return GetLastWriteTime(basePath.FullName, relativeFilePath);
			}

			public DateTime GetLastWriteTime(string basePath, string relativeFilePath)
			{
				string normalizedPath = Path.GetFullPath(relativeFilePath, basePath);
				return _writeTimes.GetOrAdd(normalizedPath, File.GetLastWriteTime);
			}

			public ulong GetFileHash(string basePath, string relativeFilePath)
			{
				string normalizedPath = Path.GetFullPath(relativeFilePath, basePath);
				return _fileHashes.GetOrAdd(normalizedPath, static x =>
				{
					using FileStream stream = File.OpenRead(x);
					XxHash3 hasher = new();
					hasher.Append(stream);
					return hasher.GetCurrentHashAsUInt64();
				});
			}

			public ulong? GetHostDepsFileHash(FileReference projectFile)
			{
				return _getHostDepsFileHash(projectFile);
			}

			/// <summary>
			/// Gets the hash of the running host's deps.json for a project a script module build builds as a plugin.
			/// </summary>
			/// <param name="projectFile">The project file</param>
			/// <returns>The hash, or null if the project isn't a plugin or the host has no deps.json</returns>
			private static ulong? GetPluginHostDepsFileHash(FileReference projectFile)
			{
				// The projects UnrealEngine.CSharp.targets marks IsUnrealPluginProject, the ones it leaves the host's assemblies out of
				bool isPluginProject = projectFile.FullName.EndsWith(".automation.csproj", StringComparison.OrdinalIgnoreCase)
					|| projectFile.FullName.EndsWith(".ubtplugin.csproj", StringComparison.OrdinalIgnoreCase);
				return isPluginProject ? s_hostDepsFileHash.Value : null;
			}

			public DirectoryReference GetBuildRecordDirectory(DirectoryReference basePath)
			{
				return _getBuildRecordDirectory(basePath);
			}

			public void ValidateRecursively(Dictionary<FileReference, CsProjBuildRecordEntry> buildRecords, IReadOnlyCollection<FileReference> projectPaths)
			{
				ValidateBuildRecords(buildRecords, projectPaths, this, _logger);
			}

			public void SetValidBuildRecords(IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> records)
			{
				_validBuildRecords = new(records.Where(x => x.Value.Status == CsProjBuildRecordStatus.Valid));
				_reusableBuildRecords = new(records.Where(x => x.Value.Status == CsProjBuildRecordStatus.InvalidReference));
				_invalidBuildRecords = new(records.Where(x => x.Value.Status == CsProjBuildRecordStatus.Invalid));
			}

			IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> ICsProjBuildHook.ValidBuildRecords => _validBuildRecords;

			IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> ICsProjBuildHook.ReusableBuildRecords => _reusableBuildRecords;

			IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> ICsProjBuildHook.InvalidBuildRecords => _invalidBuildRecords;

			DirectoryReference ICsProjBuildHook.EngineDirectory => Unreal.EngineDirectory;

			DirectoryReference ICsProjBuildHook.WritableEngineDirectory => Unreal.WritableEngineDirectory;

			DirectoryReference IMsBuildRegistration.DotnetDirectory => Unreal.DotnetDirectory;

			FileReference IMsBuildRegistration.DotnetPath => Unreal.DotnetPath;
		}

		/// <summary>
		/// Return the target paths from the collection of build records
		/// </summary>
		/// <param name="buildRecords">Input build records</param>
		/// <returns>Set of target files</returns>
		public static HashSet<FileReference> GetTargetPaths(IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> buildRecords)
		{
			return [.. buildRecords.Select(GetTargetPath)];
		}

		/// <summary>
		/// Return the target path for the given build record
		/// </summary>
		/// <param name="buildRecord">Build record</param>
		/// <returns>File reference for the target</returns>
		public static FileReference GetTargetPath(KeyValuePair<FileReference, CsProjBuildRecordEntry> buildRecord)
		{
			return FileReference.Combine(buildRecord.Key.Directory, buildRecord.Value.BuildRecord.TargetPath!);
		}

		/// <summary>
		/// Locates script modules, builds them if necessary, returns set of .dll files
		/// </summary>
		/// <param name="rulesFileType"></param>
		/// <param name="scriptsForProjectFileName"></param>
		/// <param name="additionalScriptsFolders"></param>
		/// <param name="automationProjectIncludeFilter"></param>
		/// <param name="forceCompile"></param>
		/// <param name="noCompile"></param>
		/// <param name="useBuildRecords"></param>
		/// <param name="buildSuccess"></param>
		/// <param name="logger"></param>
		/// <returns>Collection of all the projects.  They will have been compiled.</returns>
		public static HashSet<FileReference> InitializeScriptModules(Rules.RulesFileType rulesFileType,
			string? scriptsForProjectFileName, List<string>? additionalScriptsFolders, List<string>? automationProjectIncludeFilter, bool forceCompile, bool noCompile, bool useBuildRecords,
			out bool buildSuccess, ILogger logger)
		{
			if (!TryFindScriptModuleProjects(rulesFileType, scriptsForProjectFileName, additionalScriptsFolders, automationProjectIncludeFilter, noCompile,
				out HashSet<FileReference> foundProjects, out List<DirectoryReference> baseDirectories, logger))
			{
				buildSuccess = false;
				return [];
			}

			BuildFlags buildFlags = BuildFlags.None;
			if (forceCompile)
			{
				buildFlags |= BuildFlags.ForceCompile;
			}
			if (noCompile)
			{
				buildFlags |= BuildFlags.NoCompile;
			}
			if (useBuildRecords)
			{
				buildFlags |= BuildFlags.UseBuildRecords;
			}

			Dictionary<FileReference, CsProjBuildRecordEntry> buildResults;
			if (Unreal.IsEngineInstalled())
			{
				// Warn if not using build records or force compiling
				if (buildFlags.HasFlag(BuildFlags.ForceCompile))
				{
					logger.LogWarning("ForceCompile not supported if Unreal.IsEngineInstalled() == true");
				}
				if (!buildFlags.HasFlag(BuildFlags.UseBuildRecords))
				{
					logger.LogWarning("Disabling UseBuildRecords not supported if Unreal.IsEngineInstalled() == true");
				}
				BuildFlags engineBuildFlags = buildFlags | BuildFlags.UseBuildRecords | BuildFlags.NoCompile | BuildFlags.ErrorOnMissingTarget;

				bool engineBuildSuccess = false;
				Dictionary<FileReference, CsProjBuildRecordEntry> engineBuildResults = Build(
					rulesFileType,
					[.. foundProjects.Where(x => x.IsUnderDirectory(Unreal.EngineDirectory))],
					[.. baseDirectories.Where(x => x.IsUnderDirectory(Unreal.EngineDirectory))],
					null,
					engineBuildFlags,
					out engineBuildSuccess,
					logger);

				bool projectBuildSuccess = false;
				BuildFlags projectBuildFlags = buildFlags | BuildFlags.UseBuildRecords;
				// ForceCompile not supported for installed builds
				if (projectBuildFlags.HasFlag(BuildFlags.ForceCompile))
				{
					projectBuildFlags &= ~BuildFlags.ForceCompile;
				}
				Dictionary<FileReference, CsProjBuildRecordEntry> projectBuildResults = Build(
					rulesFileType,
					[.. foundProjects.Where(x => !x.IsUnderDirectory(Unreal.EngineDirectory))],
					baseDirectories,
					null,
					projectBuildFlags,
					out projectBuildSuccess,
					logger);

				buildSuccess = engineBuildSuccess && projectBuildSuccess;
				buildResults = new(engineBuildResults);
				foreach (KeyValuePair<FileReference, CsProjBuildRecordEntry> item in projectBuildResults)
				{
					if (!buildResults.ContainsKey(item.Key))
					{
						buildResults.Add(item.Key, item.Value);
					}
				}
			}
			else
			{
				buildResults = Build(rulesFileType, foundProjects, baseDirectories, null, buildFlags, out buildSuccess, logger);
			}

			return GetTargetPaths(buildResults);
		}

		/// <summary>
		/// Deletes the build output and intermediate files of the script modules that <see cref="InitializeScriptModules"/>
		/// would build, and of every project they reference.
		/// </summary>
		/// <param name="rulesFileType">Type of script modules to clean</param>
		/// <param name="scriptsForProjectFileName"></param>
		/// <param name="additionalScriptsFolders"></param>
		/// <param name="automationProjectIncludeFilter"></param>
		/// <param name="protectedDirectories">Directories that cannot be deleted (including their ancestors)</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>True if every requested project was found and evaluated, and everything to be deleted was actually deleted</returns>
		public static bool CleanScriptModules(
			Rules.RulesFileType rulesFileType,
			string? scriptsForProjectFileName,
			List<string>? additionalScriptsFolders,
			List<string>? automationProjectIncludeFilter,
			IEnumerable<DirectoryReference> protectedDirectories,
			ILogger logger)
		{
			if (Unreal.IsEngineInstalled())
			{
				logger.LogError("Script modules cannot be cleaned in an installed engine, whose own script modules are precompiled and cannot be rebuilt");
				return false;
			}

			if (!TryFindScriptModuleProjects(
				rulesFileType,
				scriptsForProjectFileName,
				additionalScriptsFolders,
				automationProjectIncludeFilter,
				noCompile: false,
				out HashSet<FileReference> foundProjects,
				out _,
				logger))
			{
				return false;
			}

			// A build record left behind is harmless, since a record whose target has been deleted is invalid, and
			// the next build deletes it.
			logger.LogInformation("Cleaning {Count} script modules and the projects they reference...", foundProjects.Count);
			return Clean(foundProjects, new Hook(logger, rulesFileType), protectedDirectories, logger);
		}

		/// <summary>
		/// Finds the script module projects to build, and the base directories whose Intermediate folders hold their build
		/// records. Without compiling, the records alone decide which script modules load, so projects are only searched for
		/// when one the include filter names has no record they would load it from, to report it if it doesn't exist.
		/// </summary>
		/// <returns>False if a project named by the include filter was not found</returns>
		private static bool TryFindScriptModuleProjects(
			Rules.RulesFileType rulesFileType,
			string? scriptsForProjectFileName,
			List<string>? additionalScriptsFolders,
			List<string>? automationProjectIncludeFilter,
			bool noCompile,
			out HashSet<FileReference> foundProjects,
			out List<DirectoryReference> baseDirectories,
			ILogger logger)
		{
			Stopwatch timer = Stopwatch.StartNew();
			List<DirectoryReference> gameDirectories = GetGameDirectories(scriptsForProjectFileName, logger);
			List<DirectoryReference> additionalDirectories = GetAdditionalDirectories(additionalScriptsFolders);
			List<DirectoryReference> gameBuildDirectories = GetAdditionalBuildDirectories(gameDirectories);

			// List of directories used to locate Intermediate/ScriptModules dirs for writing build records
			baseDirectories =
			[
				Unreal.EngineDirectory,
				.. gameDirectories,
				.. additionalDirectories,
			];
			baseDirectories = [.. baseDirectories.Distinct()];
			logger.LogDebug("Find {Count} directories time: {TimeSeconds:0.00} s", baseDirectories.Count, timer.Elapsed.TotalSeconds);
			HashSet<string> loadableNames = new(StringComparer.OrdinalIgnoreCase);
			if (noCompile)
			{
				if (automationProjectIncludeFilter != null)
				{
					loadableNames = GetProjectsLoadableWithoutCompiling(rulesFileType, baseDirectories, automationProjectIncludeFilter, logger);
				}
				if (automationProjectIncludeFilter == null || automationProjectIncludeFilter.All(loadableNames.Contains))
				{
					foundProjects = [];
					return true;
				}
			}

			timer.Restart();
			foundProjects =
				[.. Rules.FindAllRulesSourceFiles(rulesFileType,
				// Project scripts require source engine builds
				gameFolders: Unreal.IsEngineInstalled() ? gameDirectories : [],
				foreignPlugins: null, additionalSearchPaths: [.. additionalDirectories, .. gameBuildDirectories])];
			bool foundIncludedProjects = true;
			if (automationProjectIncludeFilter != null && automationProjectIncludeFilter.Count > 0)
			{
				foundProjects = [.. foundProjects.Where(x => (automationProjectIncludeFilter.Contains(x.GetFileNameWithoutAnyExtensions(), StringComparer.OrdinalIgnoreCase)))];

				HashSet<string> foundProjectNames = new(foundProjects.Select(x => x.GetFileNameWithoutAnyExtensions()), StringComparer.OrdinalIgnoreCase);
				foreach (string projectName in automationProjectIncludeFilter.Where(x => !foundProjectNames.Contains(x) && !loadableNames.Contains(x)))
				{
					logger.LogError("Script module project \"{ProjectName}\" was requested but not found", projectName);
					foundIncludedProjects = false;
				}
			}
			logger.LogDebug("Find {Count} projects time: {TimeSeconds:0.00} s", foundProjects.Count, timer.Elapsed.TotalSeconds);
			return foundIncludedProjects;
		}

		/// <summary>
		/// Find the named projects that can be loaded without compiling.
		/// </summary>
		private static HashSet<string> GetProjectsLoadableWithoutCompiling(
			Rules.RulesFileType rulesFileType,
			List<DirectoryReference> baseDirectories,
			List<string> projectNames,
			ILogger logger)
		{
			HashSet<string> requestedNames = new(projectNames, StringComparer.OrdinalIgnoreCase);
			HashSet<string> loadableNames = new(StringComparer.OrdinalIgnoreCase);
			string recordExtension = GetBuildRecordExtension(rulesFileType);
			Hook hook = new(logger, rulesFileType);
			foreach (DirectoryReference recordDirectory in baseDirectories.Select(hook.GetBuildRecordDirectory).Where(DirectoryReference.Exists))
			{
				// A build record is named after its project's file, so only those of the named projects need reading
				IEnumerable<FileReference> relevantRecordFiles = DirectoryReference.EnumerateFiles(recordDirectory, "*.json")
					.Where(x => x.HasExtension(recordExtension) && requestedNames.Contains(x.GetFileNameWithoutAnyExtensions()));
				foreach (FileReference recordFile in relevantRecordFiles)
				{
					CsProjBuildRecord? record;
					try
					{
						record = JsonSerializer.Deserialize(FileReference.ReadAllText(recordFile), CsProjBuildRecordJsonSerializerContext.Default.CsProjBuildRecord);
					}
					catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException)
					{
						// Loading the records reports this one, and loads nothing from it
						continue;
					}

					if (record?.ProjectPath != null && record.TargetPath != null)
					{
						FileReference projectFile = new(Path.GetFullPath(record.ProjectPath, recordFile.Directory.FullName));
						if (FileReference.Exists(FileReference.Combine(projectFile.Directory, record.TargetPath)))
						{
							loadableNames.Add(projectFile.GetFileNameWithoutAnyExtensions());
						}
					}
				}
			}
			return loadableNames;
		}

		/// <summary>
		/// The extension of the build records of script modules of a rules file type, which tells them apart from the
		/// records of the projects they reference
		/// </summary>
		static string GetBuildRecordExtension(Rules.RulesFileType rulesFileType)
		{
			return rulesFileType switch
			{
				Rules.RulesFileType.AutomationModule => ".Automation.json",
				Rules.RulesFileType.UbtPlugin => ".ubtplugin.json",
				_ => throw new Exception("Unsupported rules file type"),
			};
		}

		/// <summary>
		/// Test to see if all the given projects are up-to-date
		/// </summary>
		/// <param name="rulesFileType">Type of script modules being tested</param>
		/// <param name="foundProjects">Collection of projects to test</param>
		/// <param name="baseDirectories">Base directories of the projects</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>True if all of the projects are up to date</returns>
		public static bool AreScriptModulesUpToDate(Rules.RulesFileType rulesFileType, HashSet<FileReference> foundProjects, List<DirectoryReference> baseDirectories, ILogger logger)
		{
			ICsProjBuildHook hook = new Hook(logger, rulesFileType);

			// Load existing build records, validating them only if (re)compiling script projects is an option
			Dictionary<FileReference, CsProjBuildRecordEntry> buildRecords = LoadExistingBuildRecords(hook, baseDirectories, logger);
			ValidateBuildRecords(buildRecords, foundProjects, hook, logger);

			// If all found records are valid, we can return their targets directly
			Dictionary<FileReference, CsProjBuildRecordEntry> validBuildRecords = new(buildRecords.Where(x => x.Value.Status == CsProjBuildRecordStatus.Valid));
			return foundProjects.All(x => validBuildRecords.ContainsKey(x));
		}

		/// <summary>
		/// Writes the build records of a project about to be built outside a script module build, and of every project
		/// it references, describing what the build will read, for <see cref="CompleteBuildRecords"/> to finish once
		/// the build succeeds.
		/// </summary>
		/// <param name="projectFile">Project about to be built</param>
		/// <param name="pendingDirectory">Directory to write the build records to until the build succeeds</param>
		/// <param name="globalProperties">Global properties the project is built with, such as Configuration</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>
		/// True if a record was written for the project and every project it references, false if one couldn't be
		/// evaluated, which has been logged
		/// </returns>
		public static bool WritePendingBuildRecords(
			FileReference projectFile,
			DirectoryReference pendingDirectory,
			IReadOnlyDictionary<string, string> globalProperties,
			ILogger logger)
		{
			if (DirectoryReference.Exists(pendingDirectory))
			{
				DirectoryReference.Delete(pendingDirectory, true);
			}
			return CsProjBuilder.WritePendingBuildRecords([projectFile], pendingDirectory, globalProperties, new Hook(logger, pendingDirectory), logger);
		}

		/// <summary>
		/// Writes the build records of a project about to be built outside a script module build, and of every project
		/// it references, from those <see cref="WritePendingBuildRecords"/> wrote for a project that references it, as
		/// <see cref="WritePendingBuildRecords"/> would with the same global properties, so that one evaluation
		/// prepares the builds of both.
		/// </summary>
		/// <param name="projectFile">Project about to be built</param>
		/// <param name="fromPendingDirectory">
		/// Directory holding the pending build records of a project that references it
		/// </param>
		/// <param name="pendingDirectory">Directory to write the build records to until the build succeeds</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>
		/// True if there was a record for the project and every project it references, false if not, when none is
		/// written
		/// </returns>
		/// <exception cref="ArgumentException">The two directories are the same</exception>
		public static bool CopyPendingBuildRecords(
			FileReference projectFile,
			DirectoryReference fromPendingDirectory,
			DirectoryReference pendingDirectory,
			ILogger logger)
		{
			// The directory written to is emptied first, which would take the records to copy with it
			if (fromPendingDirectory == pendingDirectory)
			{
				throw new ArgumentException($"Pending build records can't be copied into the directory they're in, {pendingDirectory}", nameof(pendingDirectory));
			}
			if (DirectoryReference.Exists(pendingDirectory))
			{
				DirectoryReference.Delete(pendingDirectory, true);
			}
			Dictionary<FileReference, CsProjBuildRecordEntry> pendingRecords = [];
			LoadBuildRecords(fromPendingDirectory, pendingRecords, logger);
			return CsProjBuilder.CopyPendingBuildRecords(pendingRecords, [projectFile], pendingDirectory, logger);
		}

		/// <summary>
		/// Finishes the build records <see cref="WritePendingBuildRecords"/> wrote once the project has been built
		/// successfully, and moves them to the directory
		/// <see cref="FindOutOfDateReason(FileReference, DirectoryReference, DirectoryReference, ILogger)"/> checks.
		/// </summary>
		/// <param name="projectFile">Project that was built</param>
		/// <param name="pendingDirectory">Directory holding the pending build records, which is deleted</param>
		/// <param name="buildRecordDirectory">Directory to write the finished build records to</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>True if there is a record for the project and every project it references</returns>
		public static bool CompleteBuildRecords(
			FileReference projectFile,
			DirectoryReference pendingDirectory,
			DirectoryReference buildRecordDirectory,
			ILogger logger)
		{
			Dictionary<FileReference, CsProjBuildRecordEntry> pendingRecords = [];
			LoadBuildRecords(pendingDirectory, pendingRecords, logger);
			bool complete = CsProjBuilder.CompleteBuildRecords(pendingRecords, [projectFile], buildRecordDirectory, new Hook(logger, buildRecordDirectory), logger);
			if (DirectoryReference.Exists(pendingDirectory))
			{
				DirectoryReference.Delete(pendingDirectory, true);
			}
			return complete;
		}

		/// <summary>
		/// Checks whether a project built outside a script module build, and every project it references, are still
		/// built from what the records <see cref="CompleteBuildRecords"/> wrote say. The records don't keep the global
		/// properties the build had, so builds with different ones need separate directories.
		/// </summary>
		/// <param name="projectFile">Project to check</param>
		/// <param name="buildRecordDirectory">Directory holding the build records</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>
		/// Why the project is out of date, or null if it isn't. In an installed engine, the records of projects under
		/// the engine directory are taken to be valid without being checked, as they are for script modules.
		/// </returns>
		public static string? FindOutOfDateReason(FileReference projectFile, DirectoryReference buildRecordDirectory, ILogger logger)
		{
			return FindOutOfDateReason(projectFile, buildRecordDirectory, publishDirectory: null, logger);
		}

		/// <summary>
		/// Checks whether a project built outside a script module build, and every project it references, are still
		/// built from what the records <see cref="CompleteBuildRecords"/> wrote say, and whether the directory the
		/// project was published to still holds what was published. The records don't keep the global properties the
		/// build had, so builds with different ones need separate directories.
		/// </summary>
		/// <param name="projectFile">Project to check</param>
		/// <param name="buildRecordDirectory">Directory holding the build records</param>
		/// <param name="publishDirectory">
		/// Directory the project was published to, or null to check only the records
		/// </param>
		/// <param name="logger">Logger for output</param>
		/// <returns>
		/// Why the project is out of date, or null if it isn't. In an installed engine, the records of projects under
		/// the engine directory are taken to be valid without being checked, as they are for script modules.
		/// </returns>
		public static string? FindOutOfDateReason(
			FileReference projectFile,
			DirectoryReference buildRecordDirectory,
			DirectoryReference? publishDirectory,
			ILogger logger)
		{
			Dictionary<FileReference, CsProjBuildRecordEntry> buildRecords = [];
			LoadBuildRecords(buildRecordDirectory, buildRecords, logger);
			Hook hook = new(logger, buildRecordDirectory);
			CompareEvaluationInputs(FindReachableUnvalidatedRecords(buildRecords, [projectFile]), hook);
			ValidateBuildRecords(buildRecords, [projectFile], hook, logger);

			if (!buildRecords.TryGetValue(projectFile, out CsProjBuildRecordEntry? entry))
			{
				return $"{projectFile.GetFileName()} has no build record";
			}
			if (entry.Status == CsProjBuildRecordStatus.Valid)
			{
				return publishDirectory is null ? null : FindPublishProblem(entry, buildRecords, publishDirectory, hook);
			}

			// A record that fails its own checks is why those referencing it are out of date
			CsProjBuildRecordEntry cause = buildRecords.Values
				.Where(x => x.Status == CsProjBuildRecordStatus.Invalid)
				.OrderBy(x => x.ProjectFile.FullName, StringComparer.Ordinal)
				.FirstOrDefault() ?? entry;
			return $"{cause.ProjectFile.GetFileName()}: {cause.InvalidReason}";
		}

		/// <summary>
		/// Checks that the directory a project was published to holds the deps.json and runtimeconfig.json its build
		/// wrote, every file its deps.json lists, and the assembly of the project and of each project it references as
		/// their last build wrote it. Otherwise a publish that went wrong, as one can when another build of the same
		/// projects runs at once, would only be redone once a source file changed.
		/// </summary>
		/// <param name="entry">Build record of the project, which is valid</param>
		/// <param name="buildRecords">Build records of the project and of everything it references</param>
		/// <param name="publishDirectory">Directory the project was published to</param>
		/// <param name="hook">Hook object used to query file state</param>
		/// <returns>What is wrong with the published files, or null if nothing is</returns>
		private static string? FindPublishProblem(
			CsProjBuildRecordEntry entry,
			IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> buildRecords,
			DirectoryReference publishDirectory,
			ICsProjBuildHook hook)
		{
			string assemblyFileName = Path.GetFileName(entry.BuildRecord.TargetPath ?? entry.ProjectFile.FullName);
			string depsFileName = Path.ChangeExtension(assemblyFileName, ".deps.json");

			// The host reads these to start the program, and a deps.json from another build can leave out an assembly this
			// one needs. An installed engine may have no build output to compare with.
			if (entry.BuildRecord.TargetPath is not null)
			{
				DirectoryReference outputDirectory = FileReference.Combine(entry.ProjectFile.Directory, entry.BuildRecord.TargetPath).Directory;
				string? copyProblem = FindPublishedCopyProblem(depsFileName, outputDirectory, publishDirectory, hook)
					?? FindPublishedCopyProblem(Path.ChangeExtension(assemblyFileName, ".runtimeconfig.json"), outputDirectory, publishDirectory, hook);
				if (copyProblem is not null)
				{
					return copyProblem;
				}
			}

			byte[] depsFileData;
			try
			{
				depsFileData = FileReference.ReadAllBytes(FileReference.Combine(publishDirectory, depsFileName));
			}
			catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException)
			{
				return $"{depsFileName} not found in {publishDirectory}";
			}

			// Runtime and native assets go beside the project's assembly, and those for one runtime under their own path.
			// Loops rather than LINQ, which takes longer to compile in a short-lived process than these checks take to run.
			using JsonDocument deps = JsonDocument.Parse(depsFileData);
			string runtimeTarget = deps.RootElement.GetProperty("runtimeTarget").GetProperty("name").GetString() ?? String.Empty;
			foreach (JsonProperty library in deps.RootElement.GetProperty("targets").GetProperty(runtimeTarget).EnumerateObject())
			{
				string? missingAsset = FindMissingAsset(library.Value, "runtime", true, publishDirectory)
					?? FindMissingAsset(library.Value, "native", true, publishDirectory)
					?? FindMissingAsset(library.Value, "runtimeTargets", false, publishDirectory);
				if (missingAsset is not null)
				{
					return $"{missingAsset} not found in {publishDirectory}";
				}
			}

			// A published copy keeps the write time of the file it copied, so another build's copy has another time
			List<CsProjBuildRecord> records = [entry.BuildRecord];
			foreach (CsProjBuildRecordRef reference in entry.BuildRecord.AllProjectReferences)
			{
				// An installed engine takes its projects' records to be valid without looking for those they reference
				FileReference referenceFile = FileReference.Combine(entry.ProjectFile.Directory, reference.ProjectPath);
				if (!buildRecords.TryGetValue(referenceFile, out CsProjBuildRecordEntry? referenceEntry))
				{
					return $"{referenceFile.GetFileName()} has no build record";
				}
				records.Add(referenceEntry.BuildRecord);
			}
			foreach (CsProjBuildRecord record in records)
			{
				string assemblyName = Path.GetFileName(record.TargetPath ?? String.Empty);
				if (assemblyName.Length > 0
					&& FileReference.Exists(FileReference.Combine(publishDirectory, assemblyName))
					&& hook.GetLastWriteTime(publishDirectory, assemblyName) != record.TargetBuildTime
					&& hook.GetFileHash(publishDirectory.FullName, assemblyName) != record.TargetHash)
				{
					return $"{assemblyName} in {publishDirectory} isn't the one its last build wrote";
				}
			}
			return null;
		}

		/// <summary>
		/// Checks that a file the build of a project wrote beside its assembly was published as the build wrote it. A
		/// publish can write the file again rather than copy it, so a different write time is checked by hash.
		/// </summary>
		/// <param name="fileName">Name of the file</param>
		/// <param name="outputDirectory">Directory the build wrote the project's assembly to</param>
		/// <param name="publishDirectory">Directory the project was published to</param>
		/// <param name="hook">Hook object used to query file state</param>
		/// <returns>What is wrong with the published file, or null if nothing is or the build wrote none</returns>
		private static string? FindPublishedCopyProblem(
			string fileName,
			DirectoryReference outputDirectory,
			DirectoryReference publishDirectory,
			ICsProjBuildHook hook)
		{
			if (!FileReference.Exists(FileReference.Combine(outputDirectory, fileName)))
			{
				return null;
			}
			if (!FileReference.Exists(FileReference.Combine(publishDirectory, fileName)))
			{
				return $"{fileName} not found in {publishDirectory}";
			}
			if (hook.GetLastWriteTime(publishDirectory, fileName) != hook.GetLastWriteTime(outputDirectory, fileName)
				&& hook.GetFileHash(publishDirectory.FullName, fileName) != hook.GetFileHash(outputDirectory.FullName, fileName))
			{
				return $"{fileName} in {publishDirectory} isn't the one the build wrote";
			}
			return null;
		}

		/// <summary>
		/// Finds an asset in one section of a library's deps.json entry that isn't in the directory the project was
		/// published to.
		/// </summary>
		/// <param name="library">The library's entry under the deps.json's runtime target</param>
		/// <param name="section">Section listing the assets, such as runtime</param>
		/// <param name="isBesideAssembly">
		/// Whether the assets go beside the project's assembly rather than under their own path
		/// </param>
		/// <param name="publishDirectory">Directory the project was published to</param>
		/// <returns>The asset's path relative to the publish directory, or null if none is missing</returns>
		private static string? FindMissingAsset(
			JsonElement library,
			string section,
			bool isBesideAssembly,
			DirectoryReference publishDirectory)
		{
			if (library.TryGetProperty(section, out JsonElement assets))
			{
				foreach (JsonProperty asset in assets.EnumerateObject())
				{
					string assetPath = isBesideAssembly ? Path.GetFileName(asset.Name) : asset.Name;
					if (!FileReference.Exists(FileReference.Combine(publishDirectory, assetPath)))
					{
						return assetPath;
					}
				}
			}
			return null;
		}

		/// <summary>
		/// Marks invalid each build record whose project file or a file it imports differs from when the project was
		/// built, whatever its write time. MSBuild evaluates these on every build, so a change takes effect even when
		/// its write time is older than the build, as a sync of another revision can leave it, unlike a change to a
		/// source file.
		/// </summary>
		/// <param name="entries">Build records to check</param>
		/// <param name="hook">Hook object used to hash files</param>
		private static void CompareEvaluationInputs(IEnumerable<CsProjBuildRecordEntry> entries, ICsProjBuildHook hook)
		{
			Parallel.ForEach(entries, entry =>
			{
				foreach (string dependency in entry.BuildRecord.Dependencies.Where(IsEvaluationInput))
				{
					// A missing file is left for validation to report
					string directory = entry.ProjectFile.Directory.FullName;
					if (File.Exists(Path.GetFullPath(dependency, directory))
						&& (!entry.BuildRecord.DependencyHashes.TryGetValue(dependency, out ulong hash) || hook.GetFileHash(directory, dependency) != hash))
					{
						entry.Status = CsProjBuildRecordStatus.Invalid;
						entry.InvalidReason = $"{dependency} differs from when the project was built";
						return;
					}
				}
			});
		}

		/// <summary>
		/// Whether a build record's dependency is a project file or a file a project imports, going by its extension.
		/// MSBuild imports files of any extension, but the projects' own imports are project, .props and .targets
		/// files, and the .NET SDK's others, such as Microsoft.Common.tasks, only change with files of those kinds.
		/// </summary>
		/// <param name="dependency">Path of the dependency</param>
		/// <returns>True for a project, .props, .targets or .user file</returns>
		private static bool IsEvaluationInput(string dependency)
		{
			string extension = Path.GetExtension(dependency);
			return extension.EndsWith("proj", StringComparison.OrdinalIgnoreCase)
				|| extension.Equals(".props", StringComparison.OrdinalIgnoreCase)
				|| extension.Equals(".targets", StringComparison.OrdinalIgnoreCase)
				|| extension.Equals(".user", StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>
		/// Locates script modules, builds them if necessary, returns set of .dll files
		/// </summary>
		/// <param name="rulesFileType"></param>
		/// <param name="foundProjects">Projects to be compiled</param>
		/// <param name="baseDirectories">Base directories for all the projects</param>
		/// <param name="customGlobalProperties">Additional MSBuild global properties to set while building projects</param>
		/// <param name="buildFlags">Collection of flags to customize compilation</param>
		/// <param name="buildSuccess">Whether the build succeeded</param>
		/// <param name="logger">Logger to write relevant information to</param>
		/// <returns>Collection of all the projects. They will have been compiled.</returns>
		public static Dictionary<FileReference, CsProjBuildRecordEntry> Build(
			Rules.RulesFileType rulesFileType,
			HashSet<FileReference> foundProjects,
			IEnumerable<DirectoryReference> baseDirectories,
			IReadOnlyDictionary<string, IEnumerable<string>>? customGlobalProperties,
			BuildFlags buildFlags,
			out bool buildSuccess,
			ILogger logger)
		{
			ICsProjBuildHook hook = new Hook(logger, rulesFileType);

			// Load existing build records, validating them only if (re)compiling script projects is an option
			Dictionary<FileReference, CsProjBuildRecordEntry> buildRecords = LoadExistingBuildRecords(hook, baseDirectories, logger);

			// If we are not compiling, use every record whose target exists, valid or not
			if (buildFlags.HasFlag(BuildFlags.NoCompile))
			{
				string filterExtension = GetBuildRecordExtension(rulesFileType);
				Dictionary<FileReference, CsProjBuildRecordEntry> outRecords = new(buildRecords.Count);
				foreach (KeyValuePair<FileReference, CsProjBuildRecordEntry> record in buildRecords.Where(x => x.Value.BuildRecordFile.HasExtension(filterExtension)))
				{
					FileReference targetPath = FileReference.Combine(record.Key.Directory, record.Value.BuildRecord.TargetPath!);

					if (FileReference.Exists(targetPath))
					{
						outRecords.Add(record.Key, record.Value);
					}
					else
					{
						if (!buildFlags.HasFlag(BuildFlags.ErrorOnMissingTarget))
						{
							// when -NoCompile is on the command line, try to run with whatever is available
							logger.LogWarning("Script module \"{TargetPath}\" not found for record \"{BuildRecordPath}\"", targetPath, record.Value.BuildRecordFile);
						}
						else
						{
							// when the engine is installed, expect to find a built target assembly for every record that was found
							throw new Exception($"Script module \"{targetPath}\" not found for record \"{record.Value.BuildRecordFile}\"");
						}
					}
				}
				buildSuccess = true;
				return outRecords;
			}

			// Only validate the build records if requested
			if (buildFlags.HasFlag(BuildFlags.UseBuildRecords))
			{
				if (Unreal.IsEngineInstalled())
				{
					// Validate build records only for projects to be compiled
					ValidateBuildRecords(buildRecords, foundProjects, hook, logger);
				}
				else
				{
					// Validate build records for all existing records
					ValidateBuildRecords(buildRecords, buildRecords.Keys, hook, logger);
				}
			}
			else
			{
				// If not using build records, mark all existing records as invalid and force compile
				foreach (CsProjBuildRecordEntry record in buildRecords.Values)
				{
					record.Status = CsProjBuildRecordStatus.Invalid;
					record.InvalidReason = "build record usage is disabled";
				}
				buildFlags |= BuildFlags.ForceCompile;
			}

			// when the engine is not installed, delete any build record .json file that is not valid.
			// InvalidReference records are kept: their structure is reused and they are rewritten after the build
			foreach (CsProjBuildRecordEntry entry in buildRecords.Values.Where(x => x.Status == CsProjBuildRecordStatus.Invalid))
			{
				if (entry.BuildRecordFile != null)
				{
					logger.LogDebug("Deleting invalid build record \"{BuildRecordPath}\": {Reason}", entry.BuildRecordFile, entry.InvalidReason ?? "unknown reason");
					FileReference.Delete(entry.BuildRecordFile);
				}
			}

			if (!buildFlags.HasFlag(BuildFlags.ForceCompile))
			{
				// If all found records are valid, we can return their targets directly
				Dictionary<FileReference, CsProjBuildRecordEntry> validBuildRecords = new(buildRecords.Where(x => x.Value.Status == CsProjBuildRecordStatus.Valid));
				if (foundProjects.All(x => validBuildRecords.ContainsKey(x)))
				{
					buildSuccess = true;
					return new(validBuildRecords.Where(x => foundProjects.Contains(x.Key)));
				}
				hook.SetValidBuildRecords(buildRecords);
			}

			// Fall back to the slower approach: use msbuild to load csproj files & build as necessary
			return Build(foundProjects, buildFlags.HasFlag(BuildFlags.ForceCompile), out buildSuccess, hook, baseDirectories, customGlobalProperties, logger);
		}

		/// <summary>
		/// This method exists purely to prevent EpicGames.MsBuild from being loaded until the absolute last moment.
		/// If it is placed in the caller directly, then when the caller is invoked, the assembly will be loaded resulting
		/// in the possible Microsoft.Build.Framework load issue later on is this method isn't invoked.
		/// </summary>
		[MethodImpl(MethodImplOptions.NoInlining)]
		static Dictionary<FileReference, CsProjBuildRecordEntry> Build(HashSet<FileReference> foundProjects,
			bool forceCompile, out bool buildSuccess, ICsProjBuildHook hook, IEnumerable<DirectoryReference> baseDirectories,
			IReadOnlyDictionary<string, IEnumerable<string>>? customGlobalProperties, ILogger logger)
		{
			return CsProjBuilder.Build(foundProjects, forceCompile, out buildSuccess, hook, baseDirectories, customGlobalProperties ?? ImmutableDictionary<string, IEnumerable<string>>.Empty, logger);
		}

		/// <summary>
		/// This method exists purely to prevent EpicGames.MsBuild from being loaded until the absolute last moment.
		/// If it is placed in the caller directly, then when the caller is invoked, the assembly will be loaded resulting
		/// in the possible Microsoft.Build.Framework load issue later on is this method isn't invoked.
		/// </summary>
		[MethodImpl(MethodImplOptions.NoInlining)]
		static bool Clean(
			HashSet<FileReference> foundProjects,
			ICsProjBuildHook hook,
			IEnumerable<DirectoryReference> protectedDirectories,
			ILogger logger)
		{
			return CsProjCleaner.Clean(foundProjects, hook, ImmutableDictionary<string, IEnumerable<string>>.Empty, protectedDirectories, logger);
		}

		/// <summary>
		/// Find and load existing build record .json files from any Intermediate/ScriptModules found in the provided lists
		/// </summary>
		/// <param name="hook">Hook object used to query directory</param>
		/// <param name="baseDirectories"></param>
		/// <param name="logger"></param>
		/// <returns></returns>
		static Dictionary<FileReference, CsProjBuildRecordEntry> LoadExistingBuildRecords(ICsProjBuildHook hook, IEnumerable<DirectoryReference> baseDirectories, ILogger logger)
		{
			Dictionary<FileReference, CsProjBuildRecordEntry> loadedBuildRecords = [];

			foreach (DirectoryReference directory in baseDirectories)
			{
				LoadBuildRecords(hook.GetBuildRecordDirectory(directory), loadedBuildRecords, logger);
			}

			return loadedBuildRecords;
		}

		/// <summary>
		/// Loads the build record .json files in a directory, if it exists
		/// </summary>
		/// <param name="buildRecordDirectory">Directory holding the build records</param>
		/// <param name="loadedBuildRecords">
		/// Build records loaded so far, keyed by project file, to which these are added
		/// </param>
		/// <param name="logger">Logger for output</param>
		private static void LoadBuildRecords(DirectoryReference buildRecordDirectory, Dictionary<FileReference, CsProjBuildRecordEntry> loadedBuildRecords, ILogger logger)
		{
			if (!DirectoryReference.Exists(buildRecordDirectory))
			{
				return;
			}

			foreach (FileReference jsonFile in DirectoryReference.EnumerateFiles(buildRecordDirectory, "*.json"))
			{
				CsProjBuildRecord? buildRecord = default;

				// filesystem errors or json parsing might result in an exception. If that happens, we fall back to the
				// slower path - if compiling, buildrecord files will be re-generated; other filesystem errors may persist
				try
				{
					buildRecord = JsonSerializer.Deserialize(FileReference.ReadAllText(jsonFile), CsProjBuildRecordJsonSerializerContext.Default.CsProjBuildRecord);
					logger.LogTrace("Loaded script module build record {JsonFile}", jsonFile);
				}
				catch (Exception ex)
				{
					logger.LogWarning(ex, "[{JsonFile}] Failed to load build record: {Message}", jsonFile, ex.Message);
				}

				if (buildRecord != null && buildRecord.ProjectPath != null)
				{
					CsProjBuildRecordEntry entry = new(
						new(Path.GetFullPath(buildRecord.ProjectPath, jsonFile.Directory.FullName)),
						jsonFile,
						buildRecord);
					loadedBuildRecords.Add(entry.ProjectFile, entry);
				}
				else
				{
					// Delete the invalid build record
					logger.LogWarning("Deleting invalid build record {JsonFile}", jsonFile);
				}
			}
		}

		/// <summary>
		/// Checks that a project's globs find no file its build record doesn't list as a dependency.
		/// </summary>
		/// <param name="projectDirectory">Directory of the project</param>
		/// <param name="globs">Globs from the project's build record</param>
		/// <param name="dependencies">Dependencies from the project's build record</param>
		/// <param name="validationFailureMessage">Set to the files found that aren't dependencies, if any</param>
		/// <returns>True if every file found is a dependency</returns>
		internal static bool ValidateGlobbedFiles(
			DirectoryReference projectDirectory,
			List<CsProjBuildRecord.Glob> globs,
			HashSet<string> dependencies,
			out string validationFailureMessage)
		{
			string[] allFiles = [.. Directory.EnumerateFiles(projectDirectory.FullName, "*", SearchOption.AllDirectories)];

			// First, evaluate globs

			// Files are grouped by ItemType (e.g. Compile, EmbeddedResource) to ensure that Exclude and
			// Remove act as expected.
			Dictionary<string, HashSet<string>> files = [];
			HashSet<FileReference> outsideFiles = [];
			foreach (CsProjBuildRecord.Glob glob in globs)
			{
				HashSet<string>? typedFiles;
				if (!files.TryGetValue(glob.ItemType!, out typedFiles))
				{
					typedFiles = [];
					files.Add(glob.ItemType!, typedFiles);
				}

				// An include rooted outside the project directory, such as at the engine's platform directories, can't match
				// the files listed above, so it's expanded from where it's rooted
				Matcher matcher = new(FileSystemReference.Comparison);
				foreach (string include in glob.Include ?? [])
				{
					(DirectoryReference directory, string pattern) = SplitGlobPattern(include, projectDirectory);
					if (directory.IsUnderDirectory(projectDirectory))
					{
						matcher.AddInclude(include);
					}
					else
					{
						outsideFiles.UnionWith(FindFilesOutsideProject(directory, pattern, glob, projectDirectory));
					}
				}
				if (glob.Exclude?.Count > 0)
				{
					matcher.AddExcludePatterns(glob.Exclude);
				}

				// Not using GetResultsInFullPath, as internally it's super slow
				// Match returns filenames separated with '/'
				typedFiles.UnionWith(matcher.Match(projectDirectory.FullName, allFiles).Files.Select(x => x.Path));

				if (glob.Remove?.Count > 0)
				{
					// Matcher.Match() doesn't handle inconsistent path separators correctly - which is why globs
					// are normalized when they are added to CsProjBuildRecord
					Matcher removeMatcher = new(FileSystemReference.Comparison);
					removeMatcher.AddIncludePatterns(glob.Remove);
					typedFiles.RemoveWhere(f => removeMatcher.Match(f).HasMatches);
				}
			}

			// Then, validation that our evaluation matches what we're comparing against

			// Look for extra files that were found.
			// Compared as file references would be, since MSBuild records the fixed part of an include as written
			// rather than as it is on disk.
			HashSet<string> newFiles = new(files.Values.SelectMany(x => x), FileSystemReference.Comparer);
			newFiles.ExceptWith(dependencies);
			if (outsideFiles.Count > 0)
			{
				// Compared as paths, since a dependency outside the project directory is recorded in whatever form its
				// include pattern gave it
				outsideFiles.ExceptWith(dependencies.Select(x => FileReference.Combine(projectDirectory, x)));
				newFiles.UnionWith(outsideFiles.Select(x => x.MakeRelativeTo(projectDirectory).Replace(Path.DirectorySeparatorChar, '/')));
			}
			validationFailureMessage = newFiles.Count > 0
				? $"found {newFiles.Count} additional file(s): {String.Join(", ", newFiles.Order().Take(5))}{(newFiles.Count > 5 ? ", ..." : String.Empty)}"
				: String.Empty;

			return newFiles.Count == 0;
		}

		/// <summary>
		/// Finds the files an include pattern rooted outside the project directory matches, walking into only the
		/// directories that can match, and leaves out those its glob excludes or removes.
		/// </summary>
		/// <param name="directory">Fixed directory of the include pattern</param>
		/// <param name="pattern">The rest of the include pattern</param>
		/// <param name="glob">Glob the include pattern is from</param>
		/// <param name="projectDirectory">Directory of the project the glob is from</param>
		/// <returns>The files found</returns>
		private static IEnumerable<FileReference> FindFilesOutsideProject(
			DirectoryReference directory,
			string pattern,
			CsProjBuildRecord.Glob glob,
			DirectoryReference projectDirectory)
		{
			Matcher matcher = new(FileSystemReference.Comparison);
			matcher.AddInclude(pattern);
			List<string> excludes = [.. glob.Exclude ?? [], .. glob.Remove ?? []];
			foreach (FilePatternMatch match in matcher.Execute(new DirectoryInfoWrapper(new DirectoryInfo(directory.FullName))).Files)
			{
				FileReference file = FileReference.Combine(directory, match.Path);
				if (!excludes.Any(x => MatchesGlobPattern(x, file, projectDirectory)))
				{
					yield return file;
				}
			}
		}

		/// <summary>
		/// Tests whether a file matches a glob pattern, which applies only to the files under its fixed directory.
		/// </summary>
		/// <param name="pattern">Pattern relative to the project directory, or rooted</param>
		/// <param name="file">File to test</param>
		/// <param name="projectDirectory">Directory of the project the pattern is from</param>
		/// <returns>True if the file matches</returns>
		private static bool MatchesGlobPattern(string pattern, FileReference file, DirectoryReference projectDirectory)
		{
			(DirectoryReference directory, string rest) = SplitGlobPattern(pattern, projectDirectory);
			Matcher matcher = new(FileSystemReference.Comparison);
			matcher.AddInclude(rest);
			return file.IsUnderDirectory(directory) && matcher.Match(directory.FullName, file.FullName).HasMatches;
		}

		/// <summary>
		/// Splits a glob pattern into its fixed directory, the part before the first wildcard, and the pattern under it.
		/// </summary>
		/// <param name="pattern">Pattern relative to the project directory, or rooted</param>
		/// <param name="projectDirectory">Directory of the project the pattern is from</param>
		/// <returns>The fixed directory and the rest of the pattern</returns>
		private static (DirectoryReference Directory, string Pattern) SplitGlobPattern(string pattern, DirectoryReference projectDirectory)
		{
			int wildcard = pattern.IndexOfAny(['*', '?']);
			int separator = pattern.LastIndexOf('/', wildcard < 0 ? pattern.Length - 1 : wildcard);
			return separator < 0
				? (projectDirectory, pattern)
				: (new DirectoryReference(Path.GetFullPath(pattern[..(separator + 1)], projectDirectory.FullName)), pattern[(separator + 1)..]);
		}

		private static bool ValidateBuildRecord(
			CsProjBuildRecord buildRecord,
			FileReference projectFile,
			out string validationFailureMessage,
			ICsProjBuildHook hook,
			ConcurrentDictionary<(string Path, bool IsFile), bool> probeResults)
		{
			DirectoryReference projectDirectory = projectFile.Directory;

			if (buildRecord.Version != CsProjBuildRecord.CurrentVersion)
			{
				validationFailureMessage =
					$"version does not match: build record has version {buildRecord.Version}; current version is {CsProjBuildRecord.CurrentVersion}";
				return false;
			}

			if (buildRecord.RuntimeVersion != Environment.Version)
			{
				validationFailureMessage =
					$"runtime version does not match: build record has version {buildRecord.RuntimeVersion}; current version is {Environment.Version}";
				return false;
			}

			if (buildRecord.TargetConfiguration != CsProjBuildRecord.CurrentConfiguration)
			{
				validationFailureMessage =
					$"recorded target configuration ({buildRecord.TargetConfiguration}) does not match ({CsProjBuildRecord.CurrentConfiguration})";
				return false;
			}

			// The host's assemblies are left out of a plugin's output and deps.json through a file that is not a dependency
			ulong? hostDepsFileHash = hook.GetHostDepsFileHash(projectFile);
			if (buildRecord.HostDepsFileHash != hostDepsFileHash)
			{
				validationFailureMessage =
					$"recorded host deps.json hash ({buildRecord.HostDepsFileHash?.ToString("x16") ?? "none"}) does not match the running host's ({hostDepsFileHash?.ToString("x16") ?? "none"})";
				return false;
			}

			// A changed environment variable can point the project at a different SDK's files without changing any recorded
			// dependency. Values are recorded only after a successful build.
			foreach ((string name, string? value) in buildRecord.EnvironmentVariables)
			{
				string currentValue = CsProjBuildRecord.GetEnvironmentVariable(name);
				if (value == null || currentValue != value)
				{
					string recordedText = value == null ? "none" : value.Length == 0 ? "unset" : value;
					string currentText = currentValue.Length == 0 ? "unset" : currentValue;
					validationFailureMessage = $"recorded environment variable {name} ({recordedText}) does not match the current value ({currentText})";
					return false;
				}
			}

			string normalizedPath = Path.GetFullPath(buildRecord.TargetPath!, projectDirectory.FullName);
			string targetRelativePath = Path.GetRelativePath(Unreal.EngineDirectory.FullName, normalizedPath);
			if (!File.Exists(normalizedPath))
			{
				validationFailureMessage = $"{targetRelativePath} not found";
				return false;
			}

			// AutomationTool loads a script module's dependencies from its deps.json, which no recorded dependency covers. A
			// build deletes one that this check rejects, since the SDK wouldn't otherwise write it again.
			if (buildRecord.IsPluginProject)
			{
				string depsRelativePath = Path.ChangeExtension(targetRelativePath, ".deps.json");
				if (!File.Exists(Path.ChangeExtension(normalizedPath, ".deps.json")))
				{
					validationFailureMessage = $"{depsRelativePath} not found";
					return false;
				}
				if (buildRecord.DepsFileHash == null
					|| hook.GetFileHash(projectDirectory.FullName, Path.ChangeExtension(buildRecord.TargetPath!, ".deps.json")) != buildRecord.DepsFileHash)
				{
					validationFailureMessage = $"{depsRelativePath} isn't the one its last build recorded";
					return false;
				}
			}

			DateTime targetWriteTime = hook.GetLastWriteTime(projectDirectory, buildRecord.TargetPath!);
			if (buildRecord.TargetBuildTime != targetWriteTime)
			{
				// The target was rewritten; accept it if the content is unchanged (e.g. a re-sync or touch)
				if (buildRecord.TargetHash == null)
				{
					validationFailureMessage =
						$"recorded target build time ({buildRecord.TargetBuildTime}) does not match {targetRelativePath} ({targetWriteTime}); no recorded content hash";
					return false;
				}
				if (hook.GetFileHash(projectDirectory.FullName, buildRecord.TargetPath!) != buildRecord.TargetHash)
				{
					validationFailureMessage =
						$"recorded target build time ({buildRecord.TargetBuildTime}) does not match {targetRelativePath} ({targetWriteTime}) and the content hash differs";
					return false;
				}
			}

			foreach (string dependency in buildRecord.Dependencies)
			{
				normalizedPath = Path.GetFullPath(dependency, projectDirectory.FullName);
				if (!File.Exists(normalizedPath))
				{
					validationFailureMessage = $"{dependency} not found";
					return false;
				}

				// Compare against the recorded build time, not the current target write time: when the target
				// was accepted through its content hash above, the current write time can postdate a real
				// dependency change and would hide it from this check
				if (hook.GetLastWriteTime(projectDirectory, dependency) > buildRecord.TargetBuildTime)
				{
					// The dependency was rewritten; accept it if the content is unchanged (e.g. a re-sync or touch)
					if (!buildRecord.DependencyHashes.TryGetValue(dependency, out ulong dependencyHash))
					{
						validationFailureMessage = $"{dependency} is newer than {targetRelativePath}; no recorded content hash";
						return false;
					}
					if (hook.GetFileHash(projectDirectory.FullName, dependency) != dependencyHash)
					{
						validationFailureMessage = $"{dependency} is newer than {targetRelativePath} and the content hash differs";
						return false;
					}
				}
			}

			if (!ValidateProbes(projectDirectory, buildRecord.FileProbes, isFile: true, probeResults, out validationFailureMessage)
				|| !ValidateProbes(projectDirectory, buildRecord.PathProbes, isFile: false, probeResults, out validationFailureMessage))
			{
				return false;
			}

			if (!ValidateGlobbedFiles(projectDirectory, buildRecord.Globs, buildRecord.Dependencies, out validationFailureMessage))
			{
				return false;
			}

			return true;
		}

		/// <summary>
		/// Checks that each file or directory evaluation tested for still exists, or still doesn't, since evaluation
		/// would otherwise take another path.
		/// </summary>
		/// <param name="projectDirectory">Directory of the project</param>
		/// <param name="probes">
		/// Paths from the project's build record, relative to its directory, with whether each existed
		/// </param>
		/// <param name="isFile">Whether only a file satisfies the probes, rather than a file or a directory</param>
		/// <param name="probeResults">Results of the probes already made, shared between records</param>
		/// <param name="validationFailureMessage">Set to the first probe whose result changed, if any</param>
		/// <returns>True if every probe gives the result it gave evaluation</returns>
		private static bool ValidateProbes(
			DirectoryReference projectDirectory,
			Dictionary<string, bool> probes,
			bool isFile,
			ConcurrentDictionary<(string Path, bool IsFile), bool> probeResults,
			out string validationFailureMessage)
		{
			foreach ((string path, bool existed) in probes)
			{
				string fullPath = Path.GetFullPath(path, projectDirectory.FullName);
				bool exists = probeResults.GetOrAdd((fullPath, isFile), x => x.IsFile ? File.Exists(x.Path) : Path.Exists(x.Path));
				if (exists != existed)
				{
					validationFailureMessage = existed ? $"evaluation found {path}, which no longer exists" : $"evaluation looked for {path}, which now exists";
					return false;
				}
			}
			validationFailureMessage = String.Empty;
			return true;
		}

		/// <summary>
		/// Validates the build records of the given projects and their project dependencies.
		/// </summary>
		/// <param name="buildRecords">Build records of every project and of everything they reference</param>
		/// <param name="projects">Projects whose records to validate</param>
		/// <param name="hook">Hook object used to query file state</param>
		/// <param name="logger">Logger for output</param>
		internal static void ValidateBuildRecords(
			Dictionary<FileReference, CsProjBuildRecordEntry> buildRecords,
			IReadOnlyCollection<FileReference> projects,
			ICsProjBuildHook hook,
			ILogger logger)
		{
			// The own checks of each record the ordered pass can reach run first, in parallel. Records it can't reach are left
			// alone, since reading a file on Windows stops a concurrent build from deleting it. An exception is kept to be
			// thrown where the ordered pass reaches the record
			ConcurrentDictionary<FileReference, (string? Failure, ExceptionDispatchInfo? Exception)> ownResults = [];
			ConcurrentDictionary<(string Path, bool IsFile), bool> probeResults = [];
			Parallel.ForEach(FindReachableUnvalidatedRecords(buildRecords, projects), entry =>
			{
				try
				{
					bool valid = ValidateBuildRecord(entry.BuildRecord, entry.ProjectFile, out string failure, hook, probeResults);
					ownResults[entry.ProjectFile] = (valid ? null : failure, null);
				}
				catch (Exception ex)
				{
					ownResults[entry.ProjectFile] = (null, ExceptionDispatchInfo.Capture(ex));
				}
			});

			foreach (FileReference project in projects)
			{
				ValidateBuildRecordRecursively(buildRecords, project, hook, ownResults, logger);
			}
		}

		/// <summary>
		/// Finds the unvalidated records that validating the given projects can reach: their own, and those of the projects
		/// they reference.
		/// </summary>
		/// <param name="buildRecords">Build records of every project and of everything they reference</param>
		/// <param name="projects">Projects whose records to validate</param>
		/// <returns>The records, in no particular order</returns>
		internal static List<CsProjBuildRecordEntry> FindReachableUnvalidatedRecords(
			IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> buildRecords,
			IReadOnlyCollection<FileReference> projects)
		{
			List<CsProjBuildRecordEntry> unvalidatedRecords = [];
			HashSet<FileReference> visitedProjects = [];
			Stack<FileReference> pendingProjects = new(projects);
			while (pendingProjects.TryPop(out FileReference? projectPath))
			{
				// Validation doesn't look past a record whose status is known, or one in an installed engine
				if (!visitedProjects.Add(projectPath)
					|| !buildRecords.TryGetValue(projectPath, out CsProjBuildRecordEntry? entry)
					|| entry.Status != CsProjBuildRecordStatus.Unknown
					|| (Unreal.IsEngineInstalled() && projectPath.IsUnderDirectory(Unreal.EngineDirectory)))
				{
					continue;
				}
				unvalidatedRecords.Add(entry);
				foreach (CsProjBuildRecordRef reference in entry.BuildRecord.AllProjectReferences)
				{
					pendingProjects.Push(new FileReference(Path.GetFullPath(reference.ProjectPath, projectPath.Directory.FullName)));
				}
			}
			return unvalidatedRecords;
		}

		/// <summary>
		/// Validates the build record of a project and of every project it references, using the results of each
		/// record's own checks from <see cref="ValidateBuildRecords"/>.
		/// </summary>
		/// <param name="buildRecords">Build records of every project and of everything they reference</param>
		/// <param name="projectPath">Project whose record to validate</param>
		/// <param name="hook">Hook object used to query file state</param>
		/// <param name="ownResults">Each unvalidated record's own failure message or exception</param>
		/// <param name="logger">Logger for output</param>
		private static void ValidateBuildRecordRecursively(
			Dictionary<FileReference, CsProjBuildRecordEntry> buildRecords,
			FileReference projectPath,
			ICsProjBuildHook hook,
			IReadOnlyDictionary<FileReference, (string? Failure, ExceptionDispatchInfo? Exception)> ownResults,
			ILogger logger)
		{
			// Was a build record loaded for this project path? (relevant when considering referenced projects)
			if (!buildRecords.TryGetValue(projectPath, out CsProjBuildRecordEntry? entry))
			{
				logger.LogTrace("Found project {ProjectPath} with no existing build record", projectPath);
				return;
			}

			// Ignore if the status is known
			if (entry.Status != CsProjBuildRecordStatus.Unknown)
			{
				// Project validity has already been determined
				return;
			}

			// If the engine is installed, and the project being validated is under the engine directory, treat it as valid
			// so it is not built as a dependency when building an external project.
			// It is assumed these projects exist and have already been verified.
			if (Unreal.IsEngineInstalled() && projectPath.IsUnderDirectory(Unreal.EngineDirectory))
			{
				entry.Status = CsProjBuildRecordStatus.Valid;
				return;
			}

			// Is this particular build record valid? A record whose status is still unknown here was too when its own checks ran
			(string? validationFailureMessage, ExceptionDispatchInfo? validationException) = ownResults[projectPath];
			validationException?.Throw();
			if (validationFailureMessage is not null)
			{
				string projectRelativePath = Path.GetRelativePath(Unreal.EngineDirectory.FullName, projectPath.FullName);
				logger.LogTrace("[{ProjectRelativePath}] {ValidationFailureMessage}", projectRelativePath, validationFailureMessage);
				entry.Status = CsProjBuildRecordStatus.Invalid;
				entry.InvalidReason = validationFailureMessage;
				return;
			}

			// Are all referenced build records valid?
			foreach (CsProjBuildRecordRef referencedProject in entry.BuildRecord.AllProjectReferences)
			{
				FileReference fullProjectPath = new(Path.GetFullPath(referencedProject.ProjectPath, projectPath.Directory.FullName));
				ValidateBuildRecordRecursively(buildRecords, fullProjectPath, hook, ownResults, logger);

				if (!buildRecords.TryGetValue(fullProjectPath, out CsProjBuildRecordEntry? refEntry))
				{
					string projectRelativePath = Path.GetRelativePath(Unreal.EngineDirectory.FullName, projectPath.FullName);
					string dependencyRelativePath = Path.GetRelativePath(Unreal.EngineDirectory.FullName, fullProjectPath.FullName);
					logger.LogTrace("[{ProjectRelativePath}] Existing output is not valid because dependency {DependencyRelativePath} could not be found", projectRelativePath, dependencyRelativePath);
					// Plain Invalid rather than InvalidReference: with no record for the reference this project
					// must go through a full evaluation and build so that a broken reference surfaces as an error
					entry.Status = CsProjBuildRecordStatus.Invalid;
					entry.InvalidReason = $"dependency {dependencyRelativePath} could not be found";
					return;
				}

				if (refEntry.Status != CsProjBuildRecordStatus.Valid)
				{
					string projectRelativePath = Path.GetRelativePath(Unreal.EngineDirectory.FullName, projectPath.FullName);
					string dependencyRelativePath = Path.GetRelativePath(Unreal.EngineDirectory.FullName, fullProjectPath.FullName);
					logger.LogTrace("[{ProjectRelativePath}] Existing output is not valid because dependency {DependencyRelativePath} is not valid", projectRelativePath, dependencyRelativePath);
					entry.Status = CsProjBuildRecordStatus.InvalidReference;
					entry.InvalidReason = $"dependency {dependencyRelativePath} is not valid";
					return;
				}

				// Ensure that the dependency was not built more recently than the project
				if (referencedProject.TargetBuildTime == DateTime.MinValue)
				{
					if (entry.BuildRecord.TargetBuildTime < refEntry.BuildRecord.TargetBuildTime)
					{
						string projectRelativePath = Path.GetRelativePath(Unreal.EngineDirectory.FullName, projectPath.FullName);
						string dependencyRelativePath = Path.GetRelativePath(Unreal.EngineDirectory.FullName, fullProjectPath.FullName);
						logger.LogTrace("[{ProjectRelativePath}] Existing output is not valid because dependency {DependencyRelativePath} is newer", projectRelativePath, dependencyRelativePath);
						entry.Status = CsProjBuildRecordStatus.InvalidReference;
						entry.InvalidReason = $"dependency {dependencyRelativePath} is newer";
						return;
					}
				}
				else
				{
					if (referencedProject.TargetBuildTime != refEntry.BuildRecord.TargetBuildTime
						&& (referencedProject.TargetHash == null || referencedProject.TargetHash != refEntry.BuildRecord.TargetHash))
					{
						string projectRelativePath = Path.GetRelativePath(Unreal.EngineDirectory.FullName, projectPath.FullName);
						string dependencyRelativePath = Path.GetRelativePath(Unreal.EngineDirectory.FullName, fullProjectPath.FullName);
						logger.LogTrace("[{ProjectRelativePath}] Existing dependency output time stamp for {DependencyRelativePath} does not match expected value", projectRelativePath, dependencyRelativePath);
						entry.Status = CsProjBuildRecordStatus.InvalidReference;
						entry.InvalidReason = $"dependency output time stamp for {dependencyRelativePath} does not match expected value";
						return;
					}
				}
			}

			entry.Status = CsProjBuildRecordStatus.Valid;
		}

		static List<DirectoryReference> GetGameDirectories(string? scriptsForProjectFileName, ILogger logger)
		{
			List<DirectoryReference> gameDirectories = [];

			if (String.IsNullOrEmpty(scriptsForProjectFileName))
			{
				gameDirectories = [.. NativeProjectsBase.EnumerateProjectFiles(logger).Select(x => x.Directory)];
			}
			else
			{
				DirectoryReference scriptsDir = new(Path.GetDirectoryName(scriptsForProjectFileName)!);
				scriptsDir = DirectoryReference.FindCorrectCase(scriptsDir);
				gameDirectories.Add(scriptsDir);
			}
			return gameDirectories;
		}

		static List<DirectoryReference> GetAdditionalDirectories(List<string>? additionalScriptsFolders) =>
			additionalScriptsFolders == null ? [] :
				[.. additionalScriptsFolders.Select(x => DirectoryReference.FindCorrectCase(new DirectoryReference(x)))];

		static List<DirectoryReference> GetAdditionalBuildDirectories(List<DirectoryReference> gameDirectories) =>
			[.. gameDirectories.Select(x => DirectoryReference.Combine(x, "Build")).Where(x => DirectoryReference.Exists(x))];
	}
}

