// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.IO.Hashing;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Text.Json;
using EpicGames.Core;
using EpicGames.MsBuild;
using Microsoft.Extensions.FileSystemGlobbing;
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

		class Hook : CsProjBuildHook
		{
			private readonly ILogger _logger;
			private readonly ConcurrentDictionary<string, DateTime> _writeTimes = [];
			private readonly ConcurrentDictionary<string, ulong> _fileHashes = [];
			private readonly string _buildRecordDirectory;
			private Dictionary<FileReference, CsProjBuildRecordEntry> _validBuildRecords = [];
			private Dictionary<FileReference, CsProjBuildRecordEntry> _reusableBuildRecords = [];
			private Dictionary<FileReference, CsProjBuildRecordEntry> _invalidBuildRecords = [];

			public Hook(ILogger inLogger, Rules.RulesFileType inRulesFileType)
			{
				_logger = inLogger;
				switch (inRulesFileType)
				{
					case Rules.RulesFileType.AutomationModule:
						_buildRecordDirectory = "ScriptModules";
						break;
					case Rules.RulesFileType.UbtPlugin:
						_buildRecordDirectory = "ScriptModules.UBT";
						break;
					default:
						throw new ArgumentException("Unexpected rules file type");
				}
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

			public DirectoryReference GetBuildRecordDirectory(DirectoryReference basePath)
			{
				return DirectoryReference.Combine(basePath, "Intermediate", _buildRecordDirectory);
			}

			public void ValidateRecursively(Dictionary<FileReference, CsProjBuildRecordEntry> buildRecords, FileReference projectPath)
			{
				ValidateBuildRecordRecursively(buildRecords, projectPath, this, _logger);
			}

			public void SetValidBuildRecords(IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> records)
			{
				_validBuildRecords = new(records.Where(x => x.Value.Status == CsProjBuildRecordStatus.Valid));
				_reusableBuildRecords = new(records.Where(x => x.Value.Status == CsProjBuildRecordStatus.InvalidReference));
				_invalidBuildRecords = new(records.Where(x => x.Value.Status == CsProjBuildRecordStatus.Invalid));
			}

			IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> CsProjBuildHook.ValidBuildRecords => _validBuildRecords;

			IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> CsProjBuildHook.ReusableBuildRecords => _reusableBuildRecords;

			IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> CsProjBuildHook.InvalidBuildRecords => _invalidBuildRecords;

			DirectoryReference CsProjBuildHook.EngineDirectory => Unreal.EngineDirectory;

			DirectoryReference CsProjBuildHook.WritableEngineDirectory => Unreal.WritableEngineDirectory;

			DirectoryReference IMsBuildRegistration.DotnetDirectory => Unreal.DotnetDirectory;

			FileReference IMsBuildRegistration.DotnetPath => Unreal.DotnetPath;
		}

		/// <summary>
		/// Return the target paths from the collection of build records
		/// </summary>
		/// <param name="BuildRecords">Input build records</param>
		/// <returns>Set of target files</returns>
		public static HashSet<FileReference> GetTargetPaths(IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> BuildRecords)
		{
			return [.. BuildRecords.Select(GetTargetPath)];
		}

		/// <summary>
		/// Return the target path for the given build record
		/// </summary>
		/// <param name="BuildRecord">Build record</param>
		/// <returns>File reference for the target</returns>
		public static FileReference GetTargetPath(KeyValuePair<FileReference, CsProjBuildRecordEntry> BuildRecord)
		{
			return FileReference.Combine(BuildRecord.Key.Directory, BuildRecord.Value.BuildRecord.TargetPath!);
		}

		/// <summary>
		/// Locates script modules, builds them if necessary, returns set of .dll files
		/// </summary>
		/// <param name="RulesFileType"></param>
		/// <param name="ScriptsForProjectFileName"></param>
		/// <param name="AdditionalScriptsFolders"></param>
		/// <param name="AutomationProjectIncludeFilter"></param>
		/// <param name="bForceCompile"></param>
		/// <param name="bNoCompile"></param>
		/// <param name="bUseBuildRecords"></param>
		/// <param name="bBuildSuccess"></param>
		/// <param name="Logger"></param>
		/// <returns>Collection of all the projects.  They will have been compiled.</returns>
		public static HashSet<FileReference> InitializeScriptModules(Rules.RulesFileType RulesFileType,
			string? ScriptsForProjectFileName, List<string>? AdditionalScriptsFolders, List<string>? AutomationProjectIncludeFilter, bool bForceCompile, bool bNoCompile, bool bUseBuildRecords,
			out bool bBuildSuccess, ILogger Logger)
		{
			HashSet<FileReference> foundProjects = FindScriptModuleProjects(RulesFileType, ScriptsForProjectFileName, AdditionalScriptsFolders, AutomationProjectIncludeFilter,
				out List<DirectoryReference> baseDirectories, Logger);

			BuildFlags buildFlags = BuildFlags.None;
			if (bForceCompile)
			{
				buildFlags |= BuildFlags.ForceCompile;
			}
			if (bNoCompile)
			{
				buildFlags |= BuildFlags.NoCompile;
			}
			if (bUseBuildRecords)
			{
				buildFlags |= BuildFlags.UseBuildRecords;
			}

			Dictionary<FileReference, CsProjBuildRecordEntry> buildResults;
			if (Unreal.IsEngineInstalled())
			{
				// Warn if not using build records or force compiling
				if (buildFlags.HasFlag(BuildFlags.ForceCompile))
				{
					Logger.LogWarning("ForceCompile not supported if Unreal.IsEngineInstalled() == true");
				}
				if (!buildFlags.HasFlag(BuildFlags.UseBuildRecords))
				{
					Logger.LogWarning("Disabling UseBuildRecords not supported if Unreal.IsEngineInstalled() == true");
				}
				BuildFlags engineBuildFlags = buildFlags | BuildFlags.UseBuildRecords | BuildFlags.NoCompile | BuildFlags.ErrorOnMissingTarget;

				bool engineBuildSuccess = false;
				Dictionary<FileReference, CsProjBuildRecordEntry> engineBuildResults = Build(
					RulesFileType,
					[.. foundProjects.Where(x => x.IsUnderDirectory(Unreal.EngineDirectory))],
					[.. baseDirectories.Where(x => x.IsUnderDirectory(Unreal.EngineDirectory))],
					null,
					engineBuildFlags,
					out engineBuildSuccess,
					Logger);

				bool projectBuildSuccess = false;
				BuildFlags projectBuildFlags = buildFlags | BuildFlags.UseBuildRecords;
				// ForceCompile not supported for installed builds
				if (projectBuildFlags.HasFlag(BuildFlags.ForceCompile))
				{
					projectBuildFlags &= ~BuildFlags.ForceCompile;
				}
				Dictionary<FileReference, CsProjBuildRecordEntry> projectBuildResults = Build(
					RulesFileType,
					[.. foundProjects.Where(x => !x.IsUnderDirectory(Unreal.EngineDirectory))],
					baseDirectories,
					null,
					projectBuildFlags,
					out projectBuildSuccess,
					Logger);

				bBuildSuccess = engineBuildSuccess && projectBuildSuccess;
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
				buildResults = Build(RulesFileType, foundProjects, baseDirectories, null, buildFlags, out bBuildSuccess, Logger);
			}

			return GetTargetPaths(buildResults);
		}

		/// <summary>
		/// Deletes the build output and intermediate files of the script modules that <see cref="InitializeScriptModules"/>
		/// would build, and of every project they reference.
		/// </summary>
		/// <param name="RulesFileType">Type of script modules to clean</param>
		/// <param name="ScriptsForProjectFileName"></param>
		/// <param name="AdditionalScriptsFolders"></param>
		/// <param name="AutomationProjectIncludeFilter"></param>
		/// <param name="ProtectedDirectories">Directories that cannot be deleted (including their ancestors)</param>
		/// <param name="Logger">Logger for output</param>
		/// <returns>True if every project was evaluated and everything to be deleted was actually deleted</returns>
		public static bool CleanScriptModules(
			Rules.RulesFileType RulesFileType,
			string? ScriptsForProjectFileName,
			List<string>? AdditionalScriptsFolders,
			List<string>? AutomationProjectIncludeFilter,
			IEnumerable<DirectoryReference> ProtectedDirectories,
			ILogger Logger)
		{
			if (Unreal.IsEngineInstalled())
			{
				Logger.LogError("Script modules cannot be cleaned in an installed engine, whose own script modules are precompiled and cannot be rebuilt");
				return false;
			}

			HashSet<FileReference> foundProjects = FindScriptModuleProjects(
				RulesFileType,
				ScriptsForProjectFileName,
				AdditionalScriptsFolders,
				AutomationProjectIncludeFilter,
				out _,
				Logger);

			// A build record left behind is harmless, since a record whose target has been deleted is invalid, and
			// the next build deletes it.
			Logger.LogInformation("Cleaning {Count} script modules and the projects they reference...", foundProjects.Count);
			return Clean(foundProjects, new Hook(Logger, RulesFileType), ProtectedDirectories, Logger);
		}

		/// <summary>
		/// Finds the script module projects to build, and the base directories whose Intermediate folders hold their build
		/// records
		/// </summary>
		static HashSet<FileReference> FindScriptModuleProjects(Rules.RulesFileType rulesFileType, string? scriptsForProjectFileName, List<string>? additionalScriptsFolders,
			List<string>? automationProjectIncludeFilter, out List<DirectoryReference> baseDirectories, ILogger logger)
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

			timer.Restart();
			HashSet<FileReference> foundProjects =
				[.. Rules.FindAllRulesSourceFiles(rulesFileType,
				// Project scripts require source engine builds
				GameFolders: Unreal.IsEngineInstalled() ? gameDirectories : [],
				ForeignPlugins: null, AdditionalSearchPaths: [.. additionalDirectories, .. gameBuildDirectories])];
			if (automationProjectIncludeFilter != null && automationProjectIncludeFilter.Count > 0)
			{
				foundProjects = [.. foundProjects.Where(x => (automationProjectIncludeFilter.Contains(x.GetFileNameWithoutAnyExtensions(), StringComparer.OrdinalIgnoreCase)))];
			}
			logger.LogDebug("Find {Count} projects time: {TimeSeconds:0.00} s", foundProjects.Count, timer.Elapsed.TotalSeconds);
			return foundProjects;
		}

		/// <summary>
		/// Test to see if all the given projects are up-to-date
		/// </summary>
		/// <param name="RulesFileType">Type of script modules being tested</param>
		/// <param name="FoundProjects">Collection of projects to test</param>
		/// <param name="BaseDirectories">Base directories of the projects</param>
		/// <param name="Logger">Logger for output</param>
		/// <returns>True if all of the projects are up to date</returns>
		public static bool AreScriptModulesUpToDate(Rules.RulesFileType RulesFileType, HashSet<FileReference> FoundProjects, List<DirectoryReference> BaseDirectories, ILogger Logger)
		{
			CsProjBuildHook hook = new Hook(Logger, RulesFileType);

			// Load existing build records, validating them only if (re)compiling script projects is an option
			Dictionary<FileReference, CsProjBuildRecordEntry> buildRecords = LoadExistingBuildRecords(hook, BaseDirectories, Logger);
			foreach (FileReference project in FoundProjects)
			{
				ValidateBuildRecordRecursively(buildRecords, project, hook, Logger);
			}

			// If all found records are valid, we can return their targets directly
			Dictionary<FileReference, CsProjBuildRecordEntry> validBuildRecords = new(buildRecords.Where(x => x.Value.Status == CsProjBuildRecordStatus.Valid));
			return FoundProjects.All(x => validBuildRecords.ContainsKey(x));
		}

		/// <summary>
		/// Locates script modules, builds them if necessary, returns set of .dll files
		/// </summary>
		/// <param name="RulesFileType"></param>
		/// <param name="FoundProjects">Projects to be compiled</param>
		/// <param name="BaseDirectories">Base directories for all the projects</param>
		/// <param name="CustomGlobalProperties">Additional MSBuild global properties to set while building projects</param>
		/// <param name="BuildFlags">Collection of flags to customize compilation</param>
		/// <param name="bBuildSuccess"></param>
		/// <param name="Logger"></param>
		/// <returns>Collection of all the projects.  They will have been compiled.</returns>
		public static Dictionary<FileReference, CsProjBuildRecordEntry> Build(Rules.RulesFileType RulesFileType,
			HashSet<FileReference> FoundProjects, IEnumerable<DirectoryReference> BaseDirectories, IReadOnlyDictionary<string, IEnumerable<string>>? CustomGlobalProperties,
			BuildFlags BuildFlags, out bool bBuildSuccess, ILogger Logger)
		{
			CsProjBuildHook hook = new Hook(Logger, RulesFileType);

			// Load existing build records, validating them only if (re)compiling script projects is an option
			Dictionary<FileReference, CsProjBuildRecordEntry> buildRecords = LoadExistingBuildRecords(hook, BaseDirectories, Logger);

			// Only validate the build records if requested
			if (BuildFlags.HasFlag(BuildFlags.UseBuildRecords))
			{
				if (Unreal.IsEngineInstalled())
				{
					// Validate build records only for projects to be compiled
					foreach (FileReference project in FoundProjects)
					{
						ValidateBuildRecordRecursively(buildRecords, project, hook, Logger);
					}
				}
				else
				{
					// Validate build records for all existing records
					foreach (FileReference project in buildRecords.Keys)
					{
						ValidateBuildRecordRecursively(buildRecords, project, hook, Logger);
					}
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
				BuildFlags |= BuildFlags.ForceCompile;
			}

			// If we are not compiling, then test to see if the targets exist
			if (BuildFlags.HasFlag(BuildFlags.NoCompile))
			{
				string filterExtension = String.Empty;
				switch (RulesFileType)
				{
					case Rules.RulesFileType.AutomationModule:
						filterExtension = ".Automation.json";
						break;
					case Rules.RulesFileType.UbtPlugin:
						filterExtension = ".ubtplugin.json";
						break;
					default:
						throw new Exception("Unsupported rules file type");
				}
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
						if (!BuildFlags.HasFlag(BuildFlags.ErrorOnMissingTarget))
						{
							// when -NoCompile is on the command line, try to run with whatever is available
							Logger.LogWarning("Script module \"{TargetPath}\" not found for record \"{BuildRecordPath}\"", targetPath, record.Value.BuildRecordFile);
						}
						else
						{
							// when the engine is installed, expect to find a built target assembly for every record that was found
							throw new Exception($"Script module \"{targetPath}\" not found for record \"{record.Value.BuildRecordFile}\"");
						}
					}
				}
				bBuildSuccess = true;
				return outRecords;
			}
			else
			{
				// when the engine is not installed, delete any build record .json file that is not valid.
				// InvalidReference records are kept: their structure is reused and they are rewritten after the build
				foreach (CsProjBuildRecordEntry entry in buildRecords.Values.Where(x => x.Status == CsProjBuildRecordStatus.Invalid))
				{
					if (entry.BuildRecordFile != null)
					{
						Logger.LogDebug("Deleting invalid build record \"{BuildRecordPath}\": {Reason}", entry.BuildRecordFile, entry.InvalidReason ?? "unknown reason");
						FileReference.Delete(entry.BuildRecordFile);
					}
				}
			}

			if (!BuildFlags.HasFlag(BuildFlags.ForceCompile))
			{
				// If all found records are valid, we can return their targets directly
				Dictionary<FileReference, CsProjBuildRecordEntry> validBuildRecords = new(buildRecords.Where(x => x.Value.Status == CsProjBuildRecordStatus.Valid));
				if (FoundProjects.All(x => validBuildRecords.ContainsKey(x)))
				{
					bBuildSuccess = true;
					return new(validBuildRecords.Where(x => FoundProjects.Contains(x.Key)));
				}
				hook.SetValidBuildRecords(buildRecords);
			}

			// Fall back to the slower approach: use msbuild to load csproj files & build as necessary
			return Build(FoundProjects, BuildFlags.HasFlag(BuildFlags.ForceCompile), out bBuildSuccess, hook, BaseDirectories, CustomGlobalProperties, Logger);
		}

		/// <summary>
		/// This method exists purely to prevent EpicGames.MsBuild from being loaded until the absolute last moment.
		/// If it is placed in the caller directly, then when the caller is invoked, the assembly will be loaded resulting
		/// in the possible Microsoft.Build.Framework load issue later on is this method isn't invoked.
		/// </summary>
		[MethodImpl(MethodImplOptions.NoInlining)]
		static Dictionary<FileReference, CsProjBuildRecordEntry> Build(HashSet<FileReference> foundProjects,
			bool forceCompile, out bool buildSuccess, CsProjBuildHook hook, IEnumerable<DirectoryReference> baseDirectories,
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
			CsProjBuildHook hook,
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
		static Dictionary<FileReference, CsProjBuildRecordEntry> LoadExistingBuildRecords(CsProjBuildHook hook, IEnumerable<DirectoryReference> baseDirectories, ILogger logger)
		{
			Dictionary<FileReference, CsProjBuildRecordEntry> loadedBuildRecords = [];

			foreach (DirectoryReference directory in baseDirectories)
			{
				DirectoryReference intermediateDirectory = hook.GetBuildRecordDirectory(directory);
				if (!DirectoryReference.Exists(intermediateDirectory))
				{
					continue;
				}

				foreach (FileReference jsonFile in DirectoryReference.EnumerateFiles(intermediateDirectory, "*.json"))
				{
					CsProjBuildRecord? buildRecord = default;

					// filesystem errors or json parsing might result in an exception. If that happens, we fall back to the
					// slower path - if compiling, buildrecord files will be re-generated; other filesystem errors may persist
					try
					{
						buildRecord = JsonSerializer.Deserialize<CsProjBuildRecord>(FileReference.ReadAllText(jsonFile));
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

			return loadedBuildRecords;
		}

		private static bool ValidateGlobbedFiles(DirectoryReference projectDirectory, List<CsProjBuildRecord.Glob> globs, HashSet<string> dependencies, out string validationFailureMessage)
		{
			string[] allFiles = [.. Directory.EnumerateFiles(projectDirectory.FullName, "*", SearchOption.AllDirectories)];

			// First, evaluate globs

			// Files are grouped by ItemType (e.g. Compile, EmbeddedResource) to ensure that Exclude and
			// Remove act as expected.
			Dictionary<string, HashSet<string>> files = [];
			foreach (CsProjBuildRecord.Glob glob in globs)
			{
				HashSet<string>? typedFiles;
				if (!files.TryGetValue(glob.ItemType!, out typedFiles))
				{
					typedFiles = [];
					files.Add(glob.ItemType!, typedFiles);
				}

				Matcher matcher = new();
				if (glob.Include?.Count > 0)
				{
					matcher.AddIncludePatterns(glob.Include);
				}
				if (glob.Exclude?.Count > 0)
				{
					matcher.AddExcludePatterns(glob.Exclude);
				}

				// Not using GetResultsInFullPath, as internally it's super slow
				// Match returns filenames separated with '/'
				if (OperatingSystem.IsWindows())
				{
					typedFiles.UnionWith(matcher.Match(projectDirectory.FullName, allFiles).Files.Select(x => x.Path.Replace('/', Path.DirectorySeparatorChar)));
				}
				else
				{
					typedFiles.UnionWith(matcher.Match(projectDirectory.FullName, allFiles).Files.Select(x => x.Path));
				}

				if (glob.Remove?.Count > 0)
				{
					// Matcher.Match() doesn't handle inconsistent path separators correctly - which is why globs
					// are normalized when they are added to CsProjBuildRecord
					Matcher removeMatcher = new();
					removeMatcher.AddIncludePatterns(glob.Remove);
					typedFiles.RemoveWhere(f => removeMatcher.Match(f).HasMatches);
				}
			}

			// Then, validation that our evaluation matches what we're comparing against

			// Look for extra files that were found.
			HashSet<string> newFiles = [.. files.Values.SelectMany(x => x)];
			newFiles.ExceptWith(dependencies);
			validationFailureMessage = newFiles.Count > 0
				? $"found {newFiles.Count} additional file(s): {String.Join(", ", newFiles.Order().Take(5))}{(newFiles.Count > 5 ? ", ..." : String.Empty)}"
				: String.Empty;

			return newFiles.Count == 0;
		}

		private static bool ValidateBuildRecord(CsProjBuildRecord buildRecord, DirectoryReference projectDirectory, out string validationFailureMessage, CsProjBuildHook hook)
		{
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

			string targetRelativePath = Path.GetRelativePath(Unreal.EngineDirectory.FullName, buildRecord.TargetPath!);
			string normalizedPath = Path.GetFullPath(buildRecord.TargetPath!, projectDirectory.FullName);
			if (!File.Exists(normalizedPath))
			{
				validationFailureMessage = $"{targetRelativePath} not found";
				return false;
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

			if (!ValidateGlobbedFiles(projectDirectory, buildRecord.Globs, buildRecord.Dependencies, out validationFailureMessage))
			{
				return false;
			}

			return true;
		}

		static void ValidateBuildRecordRecursively(
			Dictionary<FileReference, CsProjBuildRecordEntry> buildRecords,
			FileReference projectPath, CsProjBuildHook hook, ILogger logger)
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

			// Is this particular build record valid?
			if (!ValidateBuildRecord(entry.BuildRecord, projectPath.Directory, out string validationFailureMessage, hook))
			{
				string projectRelativePath = Path.GetRelativePath(Unreal.EngineDirectory.FullName, projectPath.FullName);
				logger.LogTrace("[{ProjectRelativePath}] {ValidationFailureMessage}", projectRelativePath, validationFailureMessage);
				entry.Status = CsProjBuildRecordStatus.Invalid;
				entry.InvalidReason = validationFailureMessage;
				return;
			}

			// Are all referenced build records valid?
			foreach (CsProjBuildRecordRef referencedProject in entry.BuildRecord.ProjectReferencesAndTimes)
			{
				FileReference fullProjectPath = new(Path.GetFullPath(referencedProject.ProjectPath, projectPath.Directory.FullName));
				ValidateBuildRecordRecursively(buildRecords, fullProjectPath, hook, logger);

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

