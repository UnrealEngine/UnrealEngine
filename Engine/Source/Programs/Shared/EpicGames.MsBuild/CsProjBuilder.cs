// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.Diagnostics;
using System.IO;
using System.IO.Hashing;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using System.Xml;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Build.Construction;
using Microsoft.Build.Definition;
using Microsoft.Build.Evaluation;
using Microsoft.Extensions.DependencyModel;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;

namespace EpicGames.MsBuild
{
	/// <summary>
	/// Builds .csproj files
	/// </summary>
	public static partial class CsProjBuilder
	{
		static FileReference ConstructBuildRecordPath(ICsProjBuildHook hook, FileReference projectPath, IEnumerable<DirectoryReference> baseDirectories)
		{
			DirectoryReference? basePath = null;

			foreach (DirectoryReference scriptFolder in baseDirectories)
			{
				if (projectPath.IsUnderDirectory(scriptFolder))
				{
					basePath = scriptFolder;
					break;
				}
			}

			if (basePath == null)
			{
				throw new Exception($"Unable to map csproj {projectPath} to Engine, game, or an additional script folder. Candidates were:{Environment.NewLine} {String.Join(Environment.NewLine, baseDirectories)}");
			}

			DirectoryReference buildRecordDirectory = hook.GetBuildRecordDirectory(basePath);
			DirectoryReference.CreateDirectory(buildRecordDirectory);

			return FileReference.Combine(buildRecordDirectory, projectPath.GetFileName()).ChangeExtension(".json");
		}

		/// <summary>
		/// Builds multiple projects
		/// </summary>
		/// <param name="foundProjects">Collection of project to be built</param>
		/// <param name="forceCompile">If true, force the compilation of the projects</param>
		/// <param name="buildSuccess">Set to true/false depending on if all projects compiled or are up-to-date</param>
		/// <param name="hook">Interface to fetch data about the building environment</param>
		/// <param name="baseDirectories">Base directories of the engine and project</param>
		/// <param name="customGlobalProperties">Additional MSBuild global properties to set while building projects. Each value is joined into a semicolon-delimited property value.</param>
		/// <param name="logger">Destination logger</param>
		public static Dictionary<FileReference, CsProjBuildRecordEntry> Build(HashSet<FileReference> foundProjects,
			bool forceCompile, out bool buildSuccess, ICsProjBuildHook hook, IEnumerable<DirectoryReference> baseDirectories,
			IReadOnlyDictionary<string, IEnumerable<string>> customGlobalProperties, ILogger logger)
		{
			// Register the MS build path prior to invoking the internal routine.  By not having the internal routine
			// inline, we avoid having the issue of the Microsoft.Build libraries being resolved prior to the build path
			// being set.
			MsBuildSupport.RegisterMsBuildPath(hook);
			return BuildInternal(foundProjects, forceCompile, out buildSuccess, hook, baseDirectories, customGlobalProperties, logger);
		}

		/// <summary>
		/// Writes build records of projects about to be built some other way than <see cref="Build"/>, and of every
		/// project they reference, for <see cref="CompleteBuildRecords"/> to finish once they are built. As
		/// <see cref="Build"/> does, the projects are evaluated before the build, so that a file added or removed
		/// during the build differs from the records; so are the hashes of their dependencies, so that one changed
		/// after its project's target was written does too.
		/// </summary>
		/// <param name="projects">Projects about to be built</param>
		/// <param name="pendingDirectory">Directory to write the records to until the build succeeds</param>
		/// <param name="globalProperties">Global properties the projects are built with</param>
		/// <param name="hook">Interface to fetch data about the building environment</param>
		/// <param name="logger">Destination logger</param>
		/// <returns>
		/// True if a record was written for every project and every project it references, false if one couldn't be
		/// evaluated, which has been logged
		/// </returns>
		public static bool WritePendingBuildRecords(
			IReadOnlyCollection<FileReference> projects,
			DirectoryReference pendingDirectory,
			IReadOnlyDictionary<string, string> globalProperties,
			ICsProjBuildHook hook,
			ILogger logger)
		{
			MsBuildSupport.RegisterMsBuildPath(hook);
			return WritePendingBuildRecordsInternal(projects, pendingDirectory, globalProperties, hook, logger);
		}

		/// <summary>
		/// Finishes build records from <see cref="WritePendingBuildRecords"/> once their projects have been built
		/// successfully, with what the build wrote, and writes them to the directory they are checked in
		/// </summary>
		/// <param name="pendingRecords">
		/// The pending records, keyed by project file, which are moved to the new directory
		/// </param>
		/// <param name="projects">Projects that were built</param>
		/// <param name="buildRecordDirectory">Directory to write the finished records to</param>
		/// <param name="hook">Interface to fetch data about the building environment</param>
		/// <param name="logger">Destination logger</param>
		/// <returns>True if there is a record for every project and every project it references</returns>
		public static bool CompleteBuildRecords(
			IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> pendingRecords,
			IReadOnlyCollection<FileReference> projects,
			DirectoryReference buildRecordDirectory,
			ICsProjBuildHook hook,
			ILogger logger)
		{
			DirectoryReference.CreateDirectory(buildRecordDirectory);
			Dictionary<FileReference, CsProjBuildRecordEntry> buildRecords = [];
			foreach (CsProjBuildRecordEntry pending in pendingRecords.Values)
			{
				pending.BuildRecord.ProjectPath = ToRecordPath(Path.GetRelativePath(buildRecordDirectory.FullName, pending.ProjectFile.FullName));
				FileReference buildRecordFile = FileReference.Combine(buildRecordDirectory, pending.ProjectFile.GetFileName()).ChangeExtension(".json");
				buildRecords.Add(pending.ProjectFile, new CsProjBuildRecordEntry(pending.ProjectFile, buildRecordFile, pending.BuildRecord));
			}

			// The dependency hashes from before the build are kept
			UpdateTargetTimesAndHashes(buildRecords.Values);
			RecordSuccessfulBuild(buildRecords, hook);
			WriteBuildRecordFiles(buildRecords.Values, logger);
			return AreAllRecorded(projects, buildRecords);
		}

		/// <summary>
		/// Writes the pending records of projects, and of every project they reference, to another directory, from
		/// those <see cref="WritePendingBuildRecords"/> wrote for projects that reference them, so that their builds
		/// need no evaluation of their own.
		/// </summary>
		/// <param name="pendingRecords">
		/// The pending records of the projects that reference them, keyed by project file, whose project paths are
		/// changed to the new directory's
		/// </param>
		/// <param name="projects">Projects about to be built</param>
		/// <param name="pendingDirectory">Directory to write the records to until the build succeeds</param>
		/// <param name="logger">Destination logger</param>
		/// <returns>
		/// True if there was a record for every project and every project it references, false if not, when none is
		/// written
		/// </returns>
		/// <remarks>
		/// Every project is evaluated with the same global properties, whichever project its evaluation started from,
		/// so its record is the one <see cref="WritePendingBuildRecords"/> would write for it with those properties.
		/// </remarks>
		public static bool CopyPendingBuildRecords(
			IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> pendingRecords,
			IReadOnlyCollection<FileReference> projects,
			DirectoryReference pendingDirectory,
			ILogger logger)
		{
			HashSet<FileReference> recordedProjects = [];
			foreach (FileReference project in projects)
			{
				if (!pendingRecords.TryGetValue(project, out CsProjBuildRecordEntry? entry))
				{
					return false;
				}
				recordedProjects.Add(project);
				recordedProjects.UnionWith(entry.BuildRecord.AllProjectReferences.Select(x => FileReference.Combine(project.Directory, x.ProjectPath)));
			}
			if (!recordedProjects.All(pendingRecords.ContainsKey))
			{
				return false;
			}

			DirectoryReference.CreateDirectory(pendingDirectory);
			List<CsProjBuildRecordEntry> copies = [];
			foreach (FileReference project in recordedProjects)
			{
				CsProjBuildRecord buildRecord = pendingRecords[project].BuildRecord;
				buildRecord.ProjectPath = ToRecordPath(Path.GetRelativePath(pendingDirectory.FullName, project.FullName));
				copies.Add(new CsProjBuildRecordEntry(project, FileReference.Combine(pendingDirectory, project.GetFileName()).ChangeExtension(".json"), buildRecord));
			}
			WriteBuildRecordFiles(copies, logger);
			return true;
		}

		/// <summary>
		/// Projects evaluated by <see cref="CreateBuildRecords"/>
		/// </summary>
		/// <param name="All">Every project evaluated</param>
		/// <param name="PlatformSpecific">Those with a platform-specific target framework</param>
		/// <param name="Skipped">Those whose target framework isn't built directly</param>
		private readonly record struct EvaluatedProjects(
			ICollection<FileReference> All,
			IReadOnlyCollection<FileReference> PlatformSpecific,
			IReadOnlyCollection<FileReference> Skipped);

		/// <summary>
		/// Evaluates projects, and every project they reference that has no build record, and generates a build record
		/// for each
		/// </summary>
		/// <param name="projectsToLoad">Projects to evaluate, other than those with a build record</param>
		/// <param name="buildRecords">
		/// Build records of the projects not to evaluate, to which the generated records are added
		/// </param>
		/// <param name="globalProperties">Global properties to evaluate the projects with</param>
		/// <param name="getBuildRecordFile">Gets the file a project's build record is written to</param>
		/// <param name="hook">Interface to fetch data about the building environment</param>
		/// <param name="logger">Destination logger</param>
		/// <returns>The projects evaluated</returns>
		private static EvaluatedProjects CreateBuildRecords(
			IEnumerable<FileReference> projectsToLoad,
			ConcurrentDictionary<FileReference, CsProjBuildRecordEntry> buildRecords,
			Dictionary<string, string> globalProperties,
			Func<FileReference, FileReference> getBuildRecordFile,
			ICsProjBuildHook hook,
			ILogger logger)
		{
			Stopwatch stopwatch = Stopwatch.StartNew();
			using ProjectCollection projectCollection = new(globalProperties);
			ProbeRoutingFileSystem fileSystem = new();
			ConcurrentDictionary<FileReference, Project> projects = new();
			ConcurrentDictionary<Project, ProbeRecordingFileSystem> evaluationProbes = new(ReferenceEqualityComparer.Instance);
			ConcurrentBag<FileReference> platformSpecificProjects = [];

			// Projects whose TargetFramework we don't build directly (e.g. netstandard2.0
			// Roslyn analyzers, or platform-restricted frameworks on the wrong host). We
			// still load and generate build records for these so that consumers' build
			// records can validate their ProjectReferences against a real entry, but we
			// can skip passing them to MSBuild as they will be built when required as
			// dependencies automatically.
			// @todo Should we really be skipping netstandard projects in all cases?
			ConcurrentBag<FileReference> skippedProjects = [];

			// Load all found projects
			IEnumerable<FileReference> toProcess = projectsToLoad.Except(buildRecords.Keys).Distinct();
			IReadOnlyDictionary<FileReference, (Project Project, ProbeRecordingFileSystem Probes)?> evaluated =
				EvaluateProjectsAndReferences(toProcess, buildRecords, globalProperties, projectCollection, fileSystem);
			while (toProcess.Any())
			{
				ConcurrentBag<FileReference> referencedProjects = [];
				Parallel.ForEach(toProcess, (foundProject) =>
				{
					string projectPath = Path.GetFullPath(foundProject.FullName);

					// One that couldn't be loaded ahead is evaluated again, to log why
					(Project, ProbeRecordingFileSystem)? loaded = evaluated.GetValueOrDefault(foundProject)
						?? LoadProject(projectPath, globalProperties, projectCollection, fileSystem, logger);
					if (loaded is not (Project project, ProbeRecordingFileSystem probes))
					{
						return;
					}
					evaluationProbes[project] = probes;

					// check the TargetFramework for unsupported versions. see https://learn.microsoft.com/en-us/dotnet/standard/frameworks
					string targetFramework = project.GetProperty("TargetFramework")?.EvaluatedValue ?? String.Empty;
					bool skipFramework = String.IsNullOrEmpty(targetFramework)
						| targetFramework.Contains("netstandard", StringComparison.Ordinal)
						| targetFramework.Contains("netcoreapp", StringComparison.Ordinal)
						| targetFramework.Contains("uap", StringComparison.Ordinal)
						| targetFramework.Contains("netnano", StringComparison.Ordinal)
						| !targetFramework.Contains('.', StringComparison.Ordinal) // only .NET Core versions are supported and will always contain a period
#if NET8_0_OR_GREATER
						| targetFramework.Contains("net5.0", StringComparison.Ordinal)
						| targetFramework.Contains("net6.0", StringComparison.Ordinal)
						| targetFramework.Contains("net7.0", StringComparison.Ordinal)
#endif
#if NET9_0_OR_GREATER
						| targetFramework.Contains("net8.0", StringComparison.Ordinal)
#endif
#if NET10_0_OR_GREATER
						| targetFramework.Contains("net9.0", StringComparison.Ordinal)
#endif
					;

					// check the TargetFramework of the project: we can't build Windows-only projects on non-Windows platforms etc.
					if (targetFramework.Contains('-', StringComparison.Ordinal))
					{
						skipFramework |= (OperatingSystem.IsWindows() && !targetFramework.Contains("windows", StringComparison.Ordinal))
							|| (OperatingSystem.IsMacOS() && !targetFramework.Contains("macos", StringComparison.Ordinal))
							|| (OperatingSystem.IsLinux());
						platformSpecificProjects.Add(foundProject);
					}

					if (skipFramework)
					{
						logger.LogInformation("Skipping {Framework} project {ProjectPath}", targetFramework, projectPath);

						projects.TryAdd(foundProject, project);
						skippedProjects.Add(foundProject);

						return;
					}

					projects.TryAdd(foundProject, project);
					foreach (ProjectItem reference in project.GetItems("ProjectReference"))
					{
						referencedProjects.Add(new(Path.GetFullPath(reference.EvaluatedInclude, foundProject.Directory.FullName)));
					}
				});

				toProcess = referencedProjects
					.Except(projects.Keys)
					.Except(buildRecords.Keys)
					.Distinct();
			}
			logger.LogDebug("Load {Count} projects time: {TimeSeconds:0.00} s", projects.Count, stopwatch.Elapsed.TotalSeconds);

			// generate a BuildRecord for each loaded project - the gathered information will be used to determine if
			// the project is out of date, and if building this project can be skipped. It is also what is written to
			// the project's build record file once the project is built
			stopwatch.Restart();
			Parallel.ForEach(projects.Values, (project) =>
			{
				if (String.IsNullOrEmpty(project.FullPath))
				{
					return;
				}
				string targetPath = ToRecordPath(Path.GetRelativePath(project.DirectoryPath, project.ExpandString(project.GetPropertyValue("TargetPath"))));

				FileReference projectPath = new(project.FullPath);
				FileReference buildRecordPath = getBuildRecordFile(projectPath);

				// The obj/.../ref copy that referencing projects compile against, rewritten only when the public API changes
				// (CopyRefAssembly); empty for a project that produces no reference assembly
				string targetRefPath = project.GetPropertyValue("TargetRefPath");

				CsProjBuildRecord buildRecord = new()
				{
					Version = CsProjBuildRecord.CurrentVersion,
					TargetPath = targetPath,
					TargetBuildTime = hook.GetLastWriteTime(project.DirectoryPath, targetPath),
					RefAssemblyPath = String.IsNullOrEmpty(targetRefPath) ? null : ToRecordPath(Path.GetRelativePath(project.DirectoryPath, Path.GetFullPath(targetRefPath, project.DirectoryPath))),
					IsPluginProject = String.Equals(project.GetPropertyValue("IsUnrealPluginProject"), "true", StringComparison.OrdinalIgnoreCase),
					ProjectPath = ToRecordPath(Path.GetRelativePath(buildRecordPath.Directory.FullName, project.FullPath))
				};

				// the .csproj
				buildRecord.Dependencies.Add(ToRecordPath(Path.GetRelativePath(project.DirectoryPath, project.FullPath)));

				// Imports: files included in the xml (typically props, targets, etc)
				foreach (ResolvedImport import in project.Imports)
				{
					string importPath = Path.GetRelativePath(project.DirectoryPath, import.ImportedProject.FullPath);

					// nuget.g.props and nuget.g.targets are generated by Restore, and are frequently re-written;
					// it should be safe to ignore these files - changes to references from a .csproj file will
					// show up as that file being out of date.
					if (IsNuGetFile(importPath))
					{
						continue;
					}
					buildRecord.Dependencies.Add(ToRecordPath(importPath));
				}

				// Project references by dll
				buildRecord.Dependencies.UnionWith(project.GetItems("Reference")
					.Where(x => x.HasMetadata("HintPath"))
					.Select(x => ToRecordPath(x.GetMetadataValue("HintPath")))
				);

				// Project references
				buildRecord.DirectProjectReferences.AddRange(project.GetItems("ProjectReference")
					.Select(x => ToRecordPath(Path.IsPathRooted(x.EvaluatedInclude) ? Path.GetRelativePath(project.DirectoryPath, x.EvaluatedInclude) : x.EvaluatedInclude))
					.Distinct(StringComparer.OrdinalIgnoreCase)
				);

				// Dependency files
				List<GlobResult> copiedNoneGlobs = GetCopiedNoneGlobs(project);
				IEnumerable<ProjectItem> dependencyItems = [
					.. project.GetItems("Compile"),
					.. project.GetItems("Content"),
					.. project.GetItems("ContentWithTargetPath"),
					.. project.GetItems("EmbeddedResource"),
					.. GetCopiedNoneItems(project, copiedNoneGlobs),
				];
				buildRecord.Dependencies.UnionWith(dependencyItems.Select(x => ToRecordPath(Path.IsPathRooted(x.EvaluatedInclude) ? Path.GetRelativePath(project.DirectoryPath, x.EvaluatedInclude) : x.EvaluatedInclude)));

				// Track any file globs, if they exist
				IEnumerable<GlobResult> globs = [
					.. project.GetAllGlobs("Compile"),
					.. project.GetAllGlobs("Content"),
					.. project.GetAllGlobs("ContentWithTargetPath"),
					.. project.GetAllGlobs("EmbeddedResource"),
					.. copiedNoneGlobs,
				];
				buildRecord.Globs.AddRange(globs.Select(glob => new CsProjBuildRecord.Glob()
				{
					ItemType = glob.ItemElement.ItemType,
					Include = [.. glob.IncludeGlobs.Select(CleanGlobString).Order()],
					Exclude = [.. glob.Excludes.Select(CleanGlobString).Order()],
					Remove = [.. glob.Removes.Select(CleanGlobString).Order()]
				}));
				List<DirectoryReference> untrackedDirectories = GetUntrackedDirectories(project, hook.DotnetDirectory);
				buildRecord.Globs.AddRange(GetWildcardImportGlobs(project, untrackedDirectories));

				// What evaluation tested for, such as a Directory.Build.props in a parent directory or the file an
				// Exists() condition names, since evaluation takes another path if one has appeared or gone
				(buildRecord.FileProbes, buildRecord.PathProbes) = GetProbes(project, evaluationProbes[project], buildRecord.Dependencies, untrackedDirectories);

				CsProjBuildRecordEntry entry = new(projectPath, buildRecordPath, buildRecord);
				buildRecords.AddOrUpdate(entry.ProjectFile, entry, (key, oldValue) => entry);
			});

			// Record the environment variables each project reads. Values are set on successful build only.
			// Not in the loop above, since nearly every project imports the same files and each is read only once.
			Dictionary<ProjectRootElement, (string[] Build, string[] NoneItems)> propertyReferences = [];
			foreach (Project project in projects.Values.Where(x => !String.IsNullOrEmpty(x.FullPath)))
			{
				CsProjBuildRecord buildRecord = buildRecords[new FileReference(project.FullPath)].BuildRecord;
				foreach (string name in GetPropertyEnvironmentVariableNames(project, propertyReferences, hook))
				{
					buildRecord.EnvironmentVariables.Add(name, null);
				}
			}

			UpdateAllProjectReferences(buildRecords);

			logger.LogDebug("Generate {Count} projects build records time: {TimeSeconds:0.00} s", projects.Count, stopwatch.Elapsed.TotalSeconds);
			return new EvaluatedProjects(projects.Keys, platformSpecificProjects, skippedProjects);
		}

		/// <summary>
		/// Evaluates projects, and every project their files reference by a path with no property or wildcard in it,
		/// all at once, rather than a level of references at a time as evaluating each project to find its references
		/// would
		/// </summary>
		/// <param name="projects">Projects to evaluate</param>
		/// <param name="buildRecords">Build records of the projects not to evaluate, or look for references in</param>
		/// <param name="globalProperties">Global properties to evaluate the projects with</param>
		/// <param name="projectCollection">Collection to evaluate the projects in</param>
		/// <param name="fileSystem">File system of the evaluation context to evaluate the projects in</param>
		/// <returns>
		/// The evaluation of each project, or null for one that couldn't be loaded, which isn't logged. A referenced
		/// project is evaluated even if the reference doesn't apply, such as one with a false condition.
		/// </returns>
		internal static IReadOnlyDictionary<FileReference, (Project Project, ProbeRecordingFileSystem Probes)?> EvaluateProjectsAndReferences(
			IEnumerable<FileReference> projects,
			IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> buildRecords,
			Dictionary<string, string> globalProperties,
			ProjectCollection projectCollection,
			ProbeRoutingFileSystem fileSystem)
		{
			HashSet<FileReference> foundProjects = [.. projects];
			Queue<FileReference> projectsToRead = new(foundProjects);
			while (projectsToRead.TryDequeue(out FileReference? projectFile))
			{
				ProjectRootElement root;
				try
				{
					root = ProjectRootElement.Open(projectFile.FullName, projectCollection);
				}
				catch (Microsoft.Build.Exceptions.InvalidProjectFileException)
				{
					// Evaluating it logs why, if the projects referencing it are evaluated
					continue;
				}

				IEnumerable<string> includes = root.Items
					.Where(x => String.Equals(x.ItemType, "ProjectReference", StringComparison.OrdinalIgnoreCase))
					.SelectMany(x => x.Include.Split(';', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries));
				foreach (string include in includes.Where(x => x.IndexOfAny(['$', '@', '%', '*', '?']) < 0))
				{
					// MSBuild takes a backslash, which most project files separate directories with, for a separator
					// on every platform
					FileReference reference = new(Path.GetFullPath(include.Replace('\\', '/'), projectFile.Directory.FullName));
					if (!buildRecords.ContainsKey(reference) && FileReference.Exists(reference) && foundProjects.Add(reference))
					{
						projectsToRead.Enqueue(reference);
					}
				}
			}

			// A reference that doesn't apply has nothing to warn about, and one that does is evaluated again if it
			// failed
			ConcurrentDictionary<FileReference, (Project Project, ProbeRecordingFileSystem Probes)?> evaluated = new();
			Parallel.ForEach(foundProjects, projectFile => evaluated[projectFile] = LoadProject(projectFile.FullName, globalProperties, projectCollection, fileSystem, NullLogger.Instance));
			return evaluated;
		}

		/// <summary>
		/// Builds multiple projects.  This is the internal implementation invoked after the MS build path is set
		/// </summary>
		/// <param name="foundProjects">Collection of project to be built</param>
		/// <param name="forceCompile">If true, force the compilation of the projects</param>
		/// <param name="buildSuccess">Set to true/false depending on if all projects compiled or are up-to-date</param>
		/// <param name="hook">Interface to fetch data about the building environment</param>
		/// <param name="baseDirectories">Base directories of the engine and project</param>
		/// <param name="customGlobalProperties">Additional MSBuild global properties to set while building projects. Each value is joined into a semicolon-delimited property value.</param>
		/// <param name="logger">Destination logger</param>
		private static Dictionary<FileReference, CsProjBuildRecordEntry> BuildInternal(HashSet<FileReference> foundProjects,
			bool forceCompile, out bool buildSuccess, ICsProjBuildHook hook, IEnumerable<DirectoryReference> baseDirectories,
			IReadOnlyDictionary<string, IEnumerable<string>> customGlobalProperties, ILogger logger)
		{
			Stopwatch stopwatch = Stopwatch.StartNew();
			Dictionary<string, string> globalProperties = CreateGlobalProperties(hook, customGlobalProperties);

			ConcurrentDictionary<FileReference, CsProjBuildRecordEntry> buildRecords = new(hook.ValidBuildRecords);

			// Projects that are invalid only because a referenced project is stale have an unchanged csproj;
			// reuse their existing build record instead of paying for an msbuild evaluation. They are still
			// rebuilt below, and their records are refreshed and rewritten after the build.
			foreach (KeyValuePair<FileReference, CsProjBuildRecordEntry> reusable in hook.ReusableBuildRecords)
			{
				buildRecords.TryAdd(reusable.Key, reusable.Value);
			}

			// Projects referenced by reused records must still be considered for evaluation - they are what
			// invalidated the reused records in the first place and will not be discovered by loading
			IEnumerable<FileReference> reusableReferences = hook.ReusableBuildRecords.Values
				.SelectMany(x => x.BuildRecord.DirectProjectReferences
					.Select(r => new FileReference(Path.GetFullPath(r, x.ProjectFile.Directory.FullName))));

			IEnumerable<FileReference> outOfDateProjects = foundProjects.Except(buildRecords.Keys).Distinct();
			logger.LogDebug("Setup {Count} projects time: {TimeSeconds:0.00} s", foundProjects.Count, stopwatch.Elapsed.TotalSeconds);

			EvaluatedProjects evaluatedProjects = CreateBuildRecords(
				outOfDateProjects.Concat(reusableReferences), buildRecords, globalProperties, x => ConstructBuildRecordPath(hook, x, baseDirectories), hook, logger);

			// A plugin's existing deps.json has no record to vouch for it any more, and the SDK only writes one that is missing
			// or older than its inputs, so it's deleted for the build to write it again: the fresh record has no deps.json hash,
			// so it never validates and the project is built. Projects skipped for their framework aren't built, so keep theirs.
			foreach (FileReference projectPath in evaluatedProjects.All.Except(evaluatedProjects.Skipped))
			{
				if (buildRecords.TryGetValue(projectPath, out CsProjBuildRecordEntry? loadedEntry) && loadedEntry.BuildRecord is { IsPluginProject: true, TargetPath: string targetPath })
				{
					FileReference depsFile = FileReference.Combine(projectPath.Directory, Path.ChangeExtension(targetPath, ".deps.json"));
					if (FileReference.Exists(depsFile))
					{
						logger.LogDebug("Deleting \"{DepsFile}\", which no build record vouches for", depsFile);
						FileReference.Delete(depsFile);
					}
				}
			}

			// Ensure no projects are set to the same OutputPath, as this will cause build issues with multiprocess compiling
			{
				Dictionary<DirectoryReference, HashSet<FileReference>> outputPaths = [];
				foreach (CsProjBuildRecordEntry entry in buildRecords.Values)
				{
					DirectoryReference outputDirectory = FileReference.Combine(entry.ProjectFile.Directory, entry.BuildRecord.TargetPath!).Directory;
					FileReference projectPath = FileReference.Combine(entry.ProjectFile.Directory, entry.BuildRecord.ProjectPath!);
					if (!outputPaths.TryAdd(outputDirectory, [projectPath]))
					{
						outputPaths[outputDirectory].Add(projectPath);
					}
				}

				foreach (KeyValuePair<DirectoryReference, HashSet<FileReference>> item in outputPaths.Where(x => x.Value.Count > 1).Order())
				{
					logger.LogWarning("Multiple projects share the same output directory '{OutputPath}'. Please update <OutputPath> in the following projects to avoid build issues:{NewLine}{Projects}", item.Key, Environment.NewLine, String.Join(Environment.NewLine, item.Value.Order()));
				}
			}

			if (forceCompile)
			{
				logger.LogDebug("Script modules will build: '-Compile' on command line");
				outOfDateProjects = evaluatedProjects.All;
			}
			else
			{
				stopwatch.Restart();
				hook.ValidateRecursively(buildRecords.ToDictionary(), [.. evaluatedProjects.All]);

				// Projects whose previously recorded state was invalid must be rebuilt even when their freshly
				// generated record validates: a fresh record is derived from the current on-disk state and
				// cannot see that the existing target was built from different sources (e.g. a source file
				// was deleted, or the target was rewritten after a source change)
				HashSet<FileReference> overriddenProjects = [];
				foreach (KeyValuePair<FileReference, CsProjBuildRecordEntry> invalid in hook.InvalidBuildRecords)
				{
					if (buildRecords.TryGetValue(invalid.Key, out CsProjBuildRecordEntry? entry) && entry.Status != CsProjBuildRecordStatus.Invalid)
					{
						entry.Status = CsProjBuildRecordStatus.Invalid;
						entry.InvalidReason = invalid.Value.InvalidReason;
						overriddenProjects.Add(invalid.Key);
					}
				}

				// Dependents validated while an overridden project still looked valid; demote them transitively
				bool demoted = overriddenProjects.Count > 0;
				while (demoted)
				{
					demoted = false;
					foreach (CsProjBuildRecordEntry entry in buildRecords.Values.Where(x => x.Status == CsProjBuildRecordStatus.Valid))
					{
						foreach (CsProjBuildRecordRef reference in entry.BuildRecord.AllProjectReferences)
						{
							FileReference referencePath = new(Path.GetFullPath(reference.ProjectPath, entry.ProjectFile.Directory.FullName));
							if (overriddenProjects.Contains(referencePath))
							{
								entry.Status = CsProjBuildRecordStatus.InvalidReference;
								entry.InvalidReason = $"dependency {referencePath.GetFileName()} is not valid";
								overriddenProjects.Add(entry.ProjectFile);
								demoted = true;
								break;
							}
						}
					}
				}
				logger.LogDebug("Validate {Count} projects time: {TimeSeconds:0.00} s", evaluatedProjects.All.Count, stopwatch.Elapsed.TotalSeconds);

				// Select the projects that have been found to be out of date, including reused records that
				// only need rebuilding because a referenced project changed
				outOfDateProjects = buildRecords
					.Where(x => x.Value.Status is CsProjBuildRecordStatus.Invalid or CsProjBuildRecordStatus.InvalidReference)
					.Select(x => x.Key);
			}

			// Remove skipped projects from the out of date list. If a project was skipped and
			// we try to rebuild it the result is that skipped project failing to build, and
			// projects that depend on the skipped project will be recompiled when they didn't
			// need to be.
			outOfDateProjects = outOfDateProjects.Except(evaluatedProjects.Skipped);

			if (outOfDateProjects.Any())
			{
				IEnumerable<FileReference> singleBuildProjects = outOfDateProjects.Intersect(evaluatedProjects.PlatformSpecific);
				List<FileReference> wrapperProjects = [.. outOfDateProjects.Except(singleBuildProjects)];
				List<FileReference> changedProjects = [.. wrapperProjects.Where(x => buildRecords.TryGetValue(x, out CsProjBuildRecordEntry? entry) && entry.Status == CsProjBuildRecordStatus.Invalid)];

				// The reference-assembly gate below is only sound when every content-changed project is part
				// of the gated set; changes in skipped frameworks or platform-specific projects can affect
				// dependents through channels the gate does not observe
				bool allChangesGated = buildRecords.Values
					.Where(x => x.Status == CsProjBuildRecordStatus.Invalid)
					.All(x => changedProjects.Contains(x.ProjectFile));

				buildSuccess = true;
				bool dependentsSkipped = false;

				// The gate reasons about validation results, which a forced compile bypasses entirely
				// (records remain Unknown), so it must not run in that case
				if (forceCompile)
				{
					allChangesGated = false;
				}

				// A plugin holding an out-of-date copy of another project's assembly has to be built whatever the gate finds, so
				// every out-of-date project is built at once rather than the changed ones first
				(FileReference Project, FileReference Reference)? staleCopy = allChangesGated
					? FindStaleCopy(wrapperProjects.Except(changedProjects), changedProjects.ToHashSet(), buildRecords)
					: null;
				if (staleCopy != null)
				{
					logger.LogInformation(
						"{Project} holds an out-of-date copy of {Reference}",
						staleCopy.Value.Project.GetFileNameWithoutExtension(),
						staleCopy.Value.Reference.GetFileNameWithoutExtension());
				}

				if (allChangesGated && staleCopy == null && changedProjects.Count < wrapperProjects.Count)
				{
					// Build the projects whose own content changed first. The others are out of date only through their
					// references, and if each still compiles against the reference assemblies (public API) it was last built
					// against, msbuild would only replace the copies in its output of assemblies rebuilt since. They're
					// skipped if no plugin among them holds such a copy, which could be loaded in place of the new build.
					// Otherwise every out-of-date project is built below. That has to be compared with what each was built
					// against rather than with the reference assemblies before this build, because another build into the
					// same obj directory may already have written the new ones: UBT building its plugins, or BuildUBT and
					// BuildUAT on a stream without the root Directory.Build.props.
					if (changedProjects.Count > 0)
					{
						logger.LogInformation("Building {Count} changed projects (of {Total} out-of-date)...", changedProjects.Count, wrapperProjects.Count);
						buildSuccess = RunDotnetBuildAsync(changedProjects, globalProperties, hook, logger, default).Result;
					}

					if (buildSuccess)
					{
						(FileReference Project, FileReference Reference)? changedReference = FindChangedReference(wrapperProjects.Except(changedProjects), changedProjects.ToHashSet(), buildRecords);
						if (changedReference != null)
						{
							logger.LogInformation("{Project} was built against a different {Reference}", changedReference.Value.Project.GetFileNameWithoutExtension(), changedReference.Value.Reference.GetFileNameWithoutExtension());
						}
						else if (changedProjects.Count > 0)
						{
							logger.LogInformation("Reference assemblies unchanged; skipping build of {Count} dependent projects", wrapperProjects.Count - changedProjects.Count);
							dependentsSkipped = true;
						}
						else
						{
							logger.LogInformation("No project content changed; skipping build of {Count} projects and refreshing their build records", wrapperProjects.Count);
							dependentsSkipped = true;
						}
					}
				}

				if (buildSuccess && !dependentsSkipped)
				{
					logger.LogInformation("Building {Count} projects...", wrapperProjects.Count);
					buildSuccess = RunDotnetBuildAsync(wrapperProjects, globalProperties, hook, logger, default).Result;
				}

				// Projects that have a platform specific TargetFramework can't be built using EpicGames.ScriptBuild due to the mismatch
				foreach (FileReference project in singleBuildProjects)
				{
					buildSuccess = RunDotnetBuildAsync([project], globalProperties, hook, logger, default).Result && buildSuccess;
				}
			}
			else
			{
				buildSuccess = true;
			}

			UpdateTargetTimesAndHashes(buildRecords.Values);
			if (buildSuccess)
			{
				RecordSuccessfulBuild(buildRecords, hook);
			}
			WriteBuildRecordFiles(buildRecords.Values, logger);

			// todo: re-verify build records after a build to verify that everything is actually up to date

			// even if only a subset was built, this function returns the full list of target assembly paths
			return buildRecords.Where(x => foundProjects.Contains(x.Key)).ToDictionary();
		}

		/// <summary>
		/// Writes build records of projects about to be built. This is the implementation invoked after the MS build
		/// path is set, and isn't inlined, since MSBuild's assemblies can only load once it is.
		/// </summary>
		/// <param name="projects">Projects about to be built</param>
		/// <param name="pendingDirectory">Directory to write the records to until the build succeeds</param>
		/// <param name="globalProperties">Global properties the projects are built with</param>
		/// <param name="hook">Interface to fetch data about the building environment</param>
		/// <param name="logger">Destination logger</param>
		/// <returns>
		/// True if a record was written for every project and every project it references, false if one couldn't be
		/// evaluated, which has been logged
		/// </returns>
		[MethodImpl(MethodImplOptions.NoInlining)]
		private static bool WritePendingBuildRecordsInternal(
			IReadOnlyCollection<FileReference> projects,
			DirectoryReference pendingDirectory,
			IReadOnlyDictionary<string, string> globalProperties,
			ICsProjBuildHook hook,
			ILogger logger)
		{
			DirectoryReference.CreateDirectory(pendingDirectory);
			ConcurrentDictionary<FileReference, CsProjBuildRecordEntry> buildRecords = new();
			CreateBuildRecords(projects, buildRecords, new Dictionary<string, string>(globalProperties), x => FileReference.Combine(pendingDirectory, x.GetFileName()).ChangeExtension(".json"), hook, logger);

			// Unlike Build's, these records are only finished after a successful build, so hashing now can't make a
			// record vouch for sources a failed build never compiled
			RecordDependencyHashes([.. buildRecords.Values], hook);
			WriteBuildRecordFiles(buildRecords.Values, logger);
			return AreAllRecorded(projects, buildRecords);
		}

		/// <summary>
		/// Whether there is a build record for every project and every project it references. A project that failed to
		/// load has none, though those referencing it still list it.
		/// </summary>
		/// <param name="projects">Projects to look for</param>
		/// <param name="buildRecords">Build records, keyed by project file</param>
		/// <returns>True if every record is there</returns>
		private static bool AreAllRecorded(IEnumerable<FileReference> projects, IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> buildRecords)
		{
			return projects.All(project => buildRecords.TryGetValue(project, out CsProjBuildRecordEntry? entry)
				&& entry.BuildRecord.AllProjectReferences.All(x => buildRecords.ContainsKey(FileReference.Combine(project.Directory, x.ProjectPath))));
		}

		/// <summary>
		/// Updates each build record with the write time and content hash of its project's target, as built
		/// </summary>
		/// <param name="entries">Build records of the built projects and of everything they reference</param>
		private static void UpdateTargetTimesAndHashes(IEnumerable<CsProjBuildRecordEntry> entries)
		{
			Parallel.ForEach(entries, entry =>
			{
				FileReference fullPath = FileReference.Combine(entry.ProjectFile.Directory, entry.BuildRecord.TargetPath!);
				DateTime targetWriteTime = FileReference.GetLastWriteTime(fullPath);
				if (entry.BuildRecord.TargetHash == null || entry.BuildRecord.TargetBuildTime != targetWriteTime)
				{
					// Compute directly rather than through the hook cache, which may hold a pre-build hash
					entry.BuildRecord.TargetHash = HashFile(fullPath);
				}
				entry.BuildRecord.TargetBuildTime = targetWriteTime;
			});
		}

		/// <summary>
		/// Records in each build record what its project was built from and against. Only after a successful build, so
		/// that a project that failed to build still looks out of date and is built again next time.
		/// </summary>
		/// <param name="buildRecords">Build records of the built projects and of everything they reference</param>
		/// <param name="hook">Interface to fetch data about the building environment</param>
		private static void RecordSuccessfulBuild(IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> buildRecords, ICsProjBuildHook hook)
		{
			// This must only happen after a successful build: hashing at evaluation time (or after a failed build)
			// would make a freshly generated record self-consistent and mask sources that still need to be
			// compiled. A record that already has hashes keeps them.
			RecordDependencyHashes([.. buildRecords.Values.Where(x => x.BuildRecord.DependencyHashes.Count == 0)], hook);

			Parallel.ForEach(buildRecords.Values, entry =>
			{
				// Which host's assemblies a plugin left out and the environment a project read, so that a project that
				// failed to build for a changed host or environment is built again
				entry.BuildRecord.HostDepsFileHash = hook.GetHostDepsFileHash(entry.ProjectFile);

				// Computed directly, like the target's, since the hook's cache may hold the hash of a deps.json the
				// build replaced
				FileReference? depsFile = entry.BuildRecord is { IsPluginProject: true, TargetPath: string targetPath }
					? FileReference.Combine(entry.ProjectFile.Directory, targetPath).ChangeExtension(".deps.json")
					: null;
				entry.BuildRecord.DepsFileHash = HashFile(depsFile);

				foreach (string name in entry.BuildRecord.EnvironmentVariables.Keys.ToList())
				{
					entry.BuildRecord.EnvironmentVariables[name] = CsProjBuildRecord.GetEnvironmentVariable(name);
				}
			});

			// Record what each project is now built against. A reference assembly only changes when its project's
			// assembly is rewritten, so only those are hashed
			Dictionary<FileReference, ulong?> refAssemblyHashes = [];
			foreach (CsProjBuildRecordEntry entry in buildRecords.Values)
			{
				foreach (CsProjBuildRecordRef referencedProject in entry.BuildRecord.AllProjectReferences)
				{
					FileReference refProjectPath = new(Path.GetFullPath(referencedProject.ProjectPath!, entry.ProjectFile.Directory.FullName));
					if (buildRecords.TryGetValue(refProjectPath, out CsProjBuildRecordEntry? refEntry))
					{
						if (referencedProject.RefAssemblyHash == null || referencedProject.TargetBuildTime != refEntry.BuildRecord.TargetBuildTime)
						{
							if (!refAssemblyHashes.TryGetValue(refProjectPath, out ulong? refAssemblyHash))
							{
								refAssemblyHash = HashFile(GetRefAssemblyFile(refEntry));
								refAssemblyHashes.Add(refProjectPath, refAssemblyHash);
							}
							referencedProject.RefAssemblyHash = refAssemblyHash;
						}
						referencedProject.TargetBuildTime = refEntry.BuildRecord.TargetBuildTime;
						referencedProject.TargetHash = refEntry.BuildRecord.TargetHash;
					}
				}
			}
		}

		/// <summary>
		/// Records the content hash of each of the projects' dependencies, so that a later run can accept a file whose
		/// write time changed but whose content did not, as after a re-sync or touch. Each file is hashed once, and a
		/// file at a time rather than a project at a time, since one project can hold most of the bytes, such as in
		/// native libraries for every platform.
		/// </summary>
		/// <param name="entries">Build records of the projects</param>
		/// <param name="hook">Interface to fetch data about the building environment</param>
		private static void RecordDependencyHashes(IReadOnlyCollection<CsProjBuildRecordEntry> entries, ICsProjBuildHook hook)
		{
			Dictionary<string, (string Directory, string Dependency)> files = new(StringComparer.Ordinal);
			foreach (CsProjBuildRecordEntry entry in entries)
			{
				foreach (string dependency in entry.BuildRecord.Dependencies)
				{
					files.TryAdd(Path.GetFullPath(dependency, entry.ProjectFile.Directory.FullName), (entry.ProjectFile.Directory.FullName, dependency));
				}
			}

			ConcurrentDictionary<string, ulong> hashes = new(StringComparer.Ordinal);
			Parallel.ForEach(files, file =>
			{
				if (File.Exists(file.Key))
				{
					hashes[file.Key] = hook.GetFileHash(file.Value.Directory, file.Value.Dependency);
				}
			});

			// In the order of each record's dependencies, as the records are written
			foreach (CsProjBuildRecordEntry entry in entries)
			{
				foreach (string dependency in entry.BuildRecord.Dependencies)
				{
					if (hashes.TryGetValue(Path.GetFullPath(dependency, entry.ProjectFile.Directory.FullName), out ulong hash))
					{
						entry.BuildRecord.DependencyHashes[dependency] = hash;
					}
				}
			}
		}

		/// <summary>
		/// Writes build records to their files, leaving each file whose content is unchanged alone
		/// </summary>
		/// <param name="entries">Build records to write</param>
		/// <param name="logger">Destination logger</param>
		private static void WriteBuildRecordFiles(IEnumerable<CsProjBuildRecordEntry> entries, ILogger logger)
		{
			Parallel.ForEach(entries, entry =>
			{
				if (FileReference.WriteAllTextIfDifferent(entry.BuildRecordFile, JsonSerializer.Serialize(entry.BuildRecord, CsProjBuildRecordJsonSerializerContext.Default.CsProjBuildRecord)))
				{
					logger.LogTrace("Wrote script module build record to {BuildRecordPath}", entry.BuildRecordFile);
				}
			});
		}

		/// <summary>
		/// Content hash (XxHash3) of a file, or null when the file is unknown or does not exist
		/// </summary>
		private static ulong? HashFile(FileReference? file)
		{
			if (file == null || !FileReference.Exists(file))
			{
				return null;
			}
			using FileStream stream = FileReference.Open(file, FileMode.Open, FileAccess.Read, FileShare.Read);
			XxHash3 hasher = new();
			hasher.Append(stream);
			return hasher.GetCurrentHashAsUInt64();
		}

		/// <summary>
		/// The reference assembly that projects referencing this one compile against, or null if it produces none
		/// </summary>
		private static FileReference? GetRefAssemblyFile(CsProjBuildRecordEntry entry)
		{
			return entry.BuildRecord.RefAssemblyPath == null ? null : FileReference.Combine(entry.ProjectFile.Directory, entry.BuildRecord.RefAssemblyPath);
		}

		/// <summary>
		/// Finds a project that would compile differently now than when it was last built, because one of its references has a
		/// different reference assembly, or a different assembly if it produces no reference assembly
		/// </summary>
		/// <param name="projects">Projects to check</param>
		/// <param name="builtProjects">Projects built since their build records were read, whose recorded build times are stale</param>
		/// <param name="buildRecords">Build records of the projects and of everything they reference</param>
		/// <returns>The first such project and its reference, or null if every project would compile the same</returns>
		private static (FileReference Project, FileReference Reference)? FindChangedReference(IEnumerable<FileReference> projects, IReadOnlySet<FileReference> builtProjects, IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> buildRecords)
		{
			Dictionary<FileReference, ulong?> currentHashes = [];
			foreach (FileReference project in projects)
			{
				foreach (CsProjBuildRecordRef reference in buildRecords[project].BuildRecord.AllProjectReferences)
				{
					FileReference referencePath = FileReference.Combine(project.Directory, reference.ProjectPath);
					if (!buildRecords.TryGetValue(referencePath, out CsProjBuildRecordEntry? referenceEntry))
					{
						return (project, referencePath);
					}

					FileReference? refAssemblyFile = GetRefAssemblyFile(referenceEntry);
					ulong? builtAgainstHash = refAssemblyFile != null ? reference.RefAssemblyHash : reference.TargetHash;

					// The assembly the project was built against has not been rewritten since, so neither has its reference assembly
					if (builtAgainstHash != null && reference.TargetBuildTime == referenceEntry.BuildRecord.TargetBuildTime && !builtProjects.Contains(referencePath))
					{
						continue;
					}

					if (!currentHashes.TryGetValue(referencePath, out ulong? currentHash))
					{
						currentHash = HashFile(refAssemblyFile ?? FileReference.Combine(referencePath.Directory, referenceEntry.BuildRecord.TargetPath!));
						currentHashes.Add(referencePath, currentHash);
					}

					if (currentHash == null || currentHash != builtAgainstHash)
					{
						return (project, referencePath);
					}
				}
			}
			return null;
		}

		/// <summary>
		/// Finds a plugin whose output holds an out-of-date copy of a referenced project's assembly: one that a changed project
		/// is about to replace, or one rebuilt since the plugin was last built.
		/// </summary>
		/// <param name="projects">
		/// Projects to check, each out of date only through its references, so that its own checks have found a
		/// plugin's deps.json to be the one its last build wrote
		/// </param>
		/// <param name="changedProjects">Projects about to be built because their own content changed</param>
		/// <param name="buildRecords">Build records of the projects and of everything they reference</param>
		/// <returns>The first such plugin and its reference, or null if every copy is current</returns>
		internal static (FileReference Project, FileReference Reference)? FindStaleCopy(
			IEnumerable<FileReference> projects,
			IReadOnlySet<FileReference> changedProjects,
			IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> buildRecords)
		{
			Dictionary<FileReference, HashSet<string>?> listedAssemblies = [];
			foreach (FileReference project in projects)
			{
				CsProjBuildRecordEntry entry = buildRecords[project];
				foreach (CsProjBuildRecordRef reference in entry.BuildRecord.AllProjectReferences)
				{
					// A reference whose hash this plugin never recorded can't be shown to be the build it copied.
					// Whether the plugin holds a copy is asked last, since that reads its deps.json.
					FileReference referencePath = FileReference.Combine(project.Directory, reference.ProjectPath);
					if (buildRecords.TryGetValue(referencePath, out CsProjBuildRecordEntry? referenceEntry)
						&& (changedProjects.Contains(referencePath) || reference.TargetHash == null || reference.TargetHash != referenceEntry.BuildRecord.TargetHash)
						&& HoldsCopyOf(entry, referenceEntry, listedAssemblies))
					{
						return (project, referencePath);
					}
				}
			}
			return null;
		}

		/// <summary>
		/// Mutates build records by setting <see cref="CsProjBuildRecord.AllProjectReferences"/> to the direct and
		/// transitive dependencies for each project using the direct project references.
		/// </summary>
		/// <param name="buildRecords">Build records of every project and of everything they reference</param>
		internal static void UpdateAllProjectReferences(IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> buildRecords)
		{
			Dictionary<FileReference, List<CsProjBuildRecordRef>> allReferences = [];
			foreach ((FileReference projectFile, CsProjBuildRecordEntry entry) in buildRecords)
			{
				Dictionary<FileReference, CsProjBuildRecordRef> recorded = [];
				foreach (CsProjBuildRecordRef reference in entry.BuildRecord.AllProjectReferences)
				{
					recorded.TryAdd(new FileReference(Path.GetFullPath(reference.ProjectPath, projectFile.Directory.FullName)), reference);
				}
				allReferences.Add(projectFile, [.. FindAllReferencedProjects(projectFile, buildRecords)
					.Select(x => recorded.TryGetValue(x, out CsProjBuildRecordRef? reference) ? reference : new CsProjBuildRecordRef { ProjectPath = ToRecordPath(Path.GetRelativePath(projectFile.Directory.FullName, x.FullName)) })
					.OrderBy(x => x.ProjectPath, StringComparer.Ordinal)]);
			}
			foreach ((FileReference projectFile, List<CsProjBuildRecordRef> references) in allReferences)
			{
				buildRecords[projectFile].BuildRecord.AllProjectReferences = references;
			}
		}

		/// <summary>
		/// Whether a plugin's output holds a copy of a referenced project's assembly that it loads. A library's output
		/// holds copies that nothing loads, and a plugin loads its dependencies only through its deps.json, so a copy
		/// that it doesn't list is never loaded either, such as one of the host's assemblies that a build outside a
		/// script module build left.
		/// </summary>
		/// <param name="entry">Build record of the project</param>
		/// <param name="referenceEntry">Build record of the referenced project</param>
		/// <param name="listedAssemblies">
		/// File names of the assemblies each plugin's deps.json lists, by plugin target, or null where it can't be
		/// read, added to as each is read
		/// </param>
		/// <returns>
		/// True if the output holds a copy its deps.json lists, or any copy if its deps.json can't be read
		/// </returns>
		private static bool HoldsCopyOf(
			CsProjBuildRecordEntry entry,
			CsProjBuildRecordEntry referenceEntry,
			Dictionary<FileReference, HashSet<string>?> listedAssemblies)
		{
			if (entry.BuildRecord is not { IsPluginProject: true, TargetPath: string targetPath }
				|| referenceEntry.BuildRecord.TargetPath is not string referenceTargetPath)
			{
				return false;
			}
			FileReference target = FileReference.Combine(entry.ProjectFile.Directory, targetPath);
			string copyName = Path.GetFileName(referenceTargetPath);
			if (!FileReference.Exists(FileReference.Combine(target.Directory, copyName)))
			{
				return false;
			}

			if (!listedAssemblies.TryGetValue(target, out HashSet<string>? listed))
			{
				listed = ReadListedAssemblies(target.ChangeExtension(".deps.json"));
				listedAssemblies.Add(target, listed);
			}
			return listed is null || listed.Contains(copyName);
		}

		/// <summary>
		/// Reads the file names of the assemblies a deps.json lists for the runtime to load
		/// </summary>
		/// <param name="depsFile">The deps.json</param>
		/// <returns>The file names, or null if the deps.json is missing or can't be read</returns>
		private static HashSet<string>? ReadListedAssemblies(FileReference depsFile)
		{
			try
			{
				using FileStream stream = FileReference.Open(depsFile, FileMode.Open, FileAccess.Read, FileShare.Read);
				using DependencyContextJsonReader reader = new();
				return reader.Read(stream).RuntimeLibraries
					.SelectMany(x => x.RuntimeAssemblyGroups)
					.SelectMany(x => x.AssetPaths)
					.Select(Path.GetFileName)
					.OfType<string>()
					.ToHashSet(StringComparer.OrdinalIgnoreCase);
			}
			catch (Exception)
			{
				// Besides I/O errors, the reader throws several unrelated exception types for a malformed file
				return null;
			}
		}

		/// <summary>
		/// Every project a project references, directly or through the projects it references, from each one's direct references
		/// </summary>
		/// <param name="project">Project to start from</param>
		/// <param name="buildRecords">Build records of the project and of everything it references</param>
		/// <returns>The referenced projects, each once</returns>
		private static List<FileReference> FindAllReferencedProjects(FileReference project, IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> buildRecords)
		{
			List<FileReference> referencedProjects = [];
			HashSet<FileReference> visited = [project];
			Queue<FileReference> pending = new([project]);
			while (pending.TryDequeue(out FileReference? current))
			{
				if (!buildRecords.TryGetValue(current, out CsProjBuildRecordEntry? entry))
				{
					continue;
				}
				foreach (string reference in entry.BuildRecord.DirectProjectReferences)
				{
					FileReference referencePath = new(Path.GetFullPath(reference, current.Directory.FullName));
					if (visited.Add(referencePath))
					{
						referencedProjects.Add(referencePath);
						pending.Enqueue(referencePath);
					}
				}
			}
			return referencedProjects;
		}

		/// <summary>
		/// Whether a file was generated by restore (nuget.g.props and nuget.g.targets) or comes from a NuGet package
		/// </summary>
		private static bool IsNuGetFile(string path)
		{
			return path.Contains("nuget.g.", StringComparison.Ordinal) || path.Contains(".nuget", StringComparison.Ordinal);
		}

		/// <summary>
		/// Gets the properties that the project file and its imports (other than the .NET SDK's and NuGet's) read
		/// while the project is evaluated, which an environment variable sets or could set.
		/// </summary>
		/// <param name="project">The evaluated project</param>
		/// <param name="propertyReferences">The properties each file refers to, from <see cref="GetPropertyReferences"/>, shared
		/// between projects since most import the same files</param>
		/// <param name="hook">Interface to fetch data about the building environment</param>
		/// <returns>Environment variable names of the read properties.</returns>
		private static HashSet<string> GetPropertyEnvironmentVariableNames(
			Project project,
			Dictionary<ProjectRootElement, (string[] Build, string[] NoneItems)> propertyReferences,
			ICsProjBuildHook hook)
		{
			bool noneItemsCopied = AreNoneItemsCopiedByDefault(project);

			HashSet<string> names = new(StringComparer.OrdinalIgnoreCase);

			// The project file itself is not one of its imports
			IEnumerable<ProjectRootElement> files = [project.Xml, .. project.Imports.Select(x => x.ImportedProject)];
			foreach (ProjectRootElement file in files)
			{
				if (String.IsNullOrEmpty(file.FullPath) || IsNuGetFile(file.FullPath) || new FileReference(file.FullPath).IsUnderDirectory(hook.DotnetDirectory))
				{
					continue;
				}
				if (!propertyReferences.TryGetValue(file, out (string[] Build, string[] NoneItems) references))
				{
					references = GetPropertyReferences(file);
					propertyReferences.Add(file, references);
				}
				foreach (string name in noneItemsCopied ? references.Build.Concat(references.NoneItems) : references.Build)
				{
					// The property as it was first set, since a project can reassign one that came from the environment, such as to
					// append to it
					ProjectProperty? property = project.GetProperty(name);
					ProjectProperty? environmentProperty = property;
					while (environmentProperty is { IsEnvironmentProperty: false })
					{
						environmentProperty = environmentProperty.Predecessor;
					}

					// By the variable's own name: property names are case-insensitive, but variable names are not on every platform
					if (environmentProperty != null)
					{
						names.Add(environmentProperty.Name);
					}
					// MSBuildThisFile and similar are reserved too, but differ per file, so the project has none of them to look at.
					else if (property is not { IsGlobalProperty: true } and not { IsReservedProperty: true }
						&& !name.StartsWith("MSBuildThisFile", StringComparison.OrdinalIgnoreCase))
					{
						names.Add(property?.Name ?? name);
					}
				}
			}
			return names;
		}

		/// <summary>
		/// Gets the names of the properties a file refers to, to find the environment variables a project reads. References
		/// inside targets are left out, since targets read properties only when they run. So are references in None items that
		/// are never copied to the output.
		/// </summary>
		/// <returns>
		/// The references, with those in None items that don't set CopyToOutputDirectory kept apart in NoneItems. Whether those
		/// items are copied depends on the project's item definition.
		/// </returns>
		private static (string[] Build, string[] NoneItems) GetPropertyReferences(ProjectRootElement file)
		{
			HashSet<string> build = new(StringComparer.OrdinalIgnoreCase);
			HashSet<string> noneItems = new(StringComparer.OrdinalIgnoreCase);
			foreach (ProjectElement element in file.AllChildren)
			{
				if (element is ProjectTargetElement || element.AllParents.Any(x => x is ProjectTargetElement))
				{
					continue;
				}

				// A None item affects the build only if it is copied to the output
				HashSet<string> names = build;
				ProjectItemElement? item = element as ProjectItemElement ?? element.Parent as ProjectItemElement;
				if (item != null && String.Equals(item.ItemType, "None", StringComparison.OrdinalIgnoreCase))
				{
					ProjectMetadataElement? copyToOutput = item.Metadata.FirstOrDefault(x => String.Equals(x.Name, "CopyToOutputDirectory", StringComparison.OrdinalIgnoreCase));
					if (copyToOutput == null)
					{
						names = noneItems;
					}
					else if (!IsCopiedToOutput(copyToOutput.Value))
					{
						continue;
					}
				}

				foreach (string expression in GetExpressions(element).Where(x => !String.IsNullOrEmpty(x)))
				{
					names.UnionWith(PropertyReferenceRegex().Matches(expression).Select(x => x.Groups[1].Value));
				}
			}
			return ([.. build], [.. noneItems]);
		}

		/// <summary>
		/// Whether a CopyToOutputDirectory value copies the item to the output
		/// </summary>
		private static bool IsCopiedToOutput(string value)
		{
			return !String.IsNullOrEmpty(value) && !String.Equals(value, "Never", StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>
		/// Whether the items an item element adds or updates may be copied to the output. CopyToOutputDirectory
		/// metadata with a condition counts as copying, since the condition is evaluated for each item.
		/// </summary>
		/// <param name="item">The item element</param>
		/// <param name="copiedByDefault">Whether the items are copied if the element doesn't say</param>
		/// <returns>True if the items may be copied</returns>
		private static bool MayCopyToOutput(ProjectItemElement item, bool copiedByDefault)
		{
			List<ProjectMetadataElement> copyToOutput = [.. item.Metadata.Where(x => String.Equals(x.Name, "CopyToOutputDirectory", StringComparison.OrdinalIgnoreCase))];
			if (copyToOutput.Count == 0)
			{
				return copiedByDefault;
			}
			return copyToOutput.Any(x => !String.IsNullOrEmpty(x.Condition)) || IsCopiedToOutput(copyToOutput[^1].Value);
		}

		/// <summary>
		/// Whether a None item that doesn't say whether it is copied to the output is copied, which the project's item
		/// definition decides.
		/// </summary>
		/// <param name="project">The evaluated project</param>
		/// <returns>True if such items are copied</returns>
		private static bool AreNoneItemsCopiedByDefault(Project project) =>
			project.ItemDefinitions.TryGetValue("None", out ProjectItemDefinition? noneDefinition)
				&& IsCopiedToOutput(noneDefinition.GetMetadataValue("CopyToOutputDirectory"));

		/// <summary>
		/// Gets the globs of the None item elements whose items may be copied to the output. A None Update that may
		/// copy can make a file any of them finds copied, including one added later, so then it's every None glob.
		/// </summary>
		/// <param name="project">The evaluated project</param>
		/// <returns>The globs</returns>
		internal static List<GlobResult> GetCopiedNoneGlobs(Project project)
		{
			List<GlobResult> globs = project.GetAllGlobs("None");
			IEnumerable<ProjectItemElement> noneUpdates = project.GetLogicalProject().OfType<ProjectItemElement>()
				.Where(x => String.Equals(x.ItemType, "None", StringComparison.OrdinalIgnoreCase) && !String.IsNullOrEmpty(x.Update));
			if (noneUpdates.Any(x => MayCopyToOutput(x, false)))
			{
				return globs;
			}
			bool copiedByDefault = AreNoneItemsCopiedByDefault(project);
			return [.. globs.Where(x => MayCopyToOutput(x.ItemElement, copiedByDefault))];
		}

		/// <summary>
		/// Gets the None items that are copied to the output, and every item the given globs found.
		/// </summary>
		/// <param name="project">The evaluated project</param>
		/// <param name="copiedGlobs">Globs of the None item elements whose items may be copied, from
		/// <see cref="GetCopiedNoneGlobs"/></param>
		/// <returns>The items</returns>
		internal static IEnumerable<ProjectItem> GetCopiedNoneItems(Project project, IEnumerable<GlobResult> copiedGlobs)
		{
			HashSet<ProjectItemElement> globElements = [.. copiedGlobs.Select(x => x.ItemElement)];
			return project.GetItems("None").Where(x => IsCopiedToOutput(x.GetMetadataValue("CopyToOutputDirectory")) || globElements.Contains(x.Xml));
		}

		/// <summary>
		/// Properties naming the directories, besides the dotnet install's, from <see cref="GetUntrackedDirectories"/>.
		/// </summary>
		private static readonly ImmutableArray<string> s_untrackedDirectoryProperties = ["BaseOutputPath", "OutputPath", "OutDir", "BaseIntermediateOutputPath", "IntermediateOutputPath", "MSBuildProjectExtensionsPath", "NuGetPackageRoot"];

		/// <summary>
		/// Gets the directories whose files a build record leaves out of what evaluation tested for.
		/// </summary>
		/// <remarks>
		/// The .NET SDK's and the NuGet package cache's change only with versions the record already depends on, and
		/// the project's output and intermediate directories with its own build.
		/// </remarks>
		/// <param name="project">The evaluated project</param>
		/// <param name="dotnetDirectory">Directory of the dotnet install the project is evaluated with</param>
		/// <returns>The directories</returns>
		internal static List<DirectoryReference> GetUntrackedDirectories(Project project, DirectoryReference dotnetDirectory)
		{
			IEnumerable<string> paths = s_untrackedDirectoryProperties.Select(project.GetPropertyValue).Where(x => !String.IsNullOrEmpty(x));
			return [dotnetDirectory, .. paths.Select(x => new DirectoryReference(Path.GetFullPath(x, project.DirectoryPath)))];
		}

		/// <summary>
		/// Gets the files and directories an evaluation tested for, with whether each existed, as paths relative to the
		/// project directory.
		/// </summary>
		/// <remarks>
		/// A dependency that existed is left out: validation already requires it to exist, and MSBuild tests for one
		/// only on some runs, as it answers Exists() in an import's condition from the files any evaluation in the
		/// project collection has loaded. One that didn't exist is kept, since it can appear before validation, as a
		/// file the build generates would.
		/// </remarks>
		/// <param name="project">The evaluated project</param>
		/// <param name="probes">File system the project was evaluated through</param>
		/// <param name="dependencies">Dependencies from the project's build record</param>
		/// <param name="untrackedDirectories">
		/// Directories whose files to leave out, from <see cref="GetUntrackedDirectories"/>
		/// </param>
		/// <returns>The paths tested for as files, and those tested for as files or directories</returns>
		internal static (Dictionary<string, bool> Files, Dictionary<string, bool> Paths) GetProbes(
			Project project,
			ProbeRecordingFileSystem probes,
			IReadOnlySet<string> dependencies,
			List<DirectoryReference> untrackedDirectories)
		{
			return (ToRecordProbes(probes.Files), ToRecordProbes(probes.Paths));

			Dictionary<string, bool> ToRecordProbes(IEnumerable<KeyValuePair<string, bool>> recordedProbes)
			{
				Dictionary<string, bool> recordProbes = [];
				foreach ((string path, bool exists) in recordedProbes.Where(x => !String.IsNullOrWhiteSpace(x.Key)))
				{
					string fullPath = Path.GetFullPath(path, project.DirectoryPath);
					string recordPath = ToRecordPath(Path.GetRelativePath(project.DirectoryPath, fullPath));
					DirectoryReference location = new(fullPath);
					bool isExistingDependency = exists && dependencies.Contains(recordPath);
					bool isUntracked = untrackedDirectories.Any(x => location == x || location.IsUnderDirectory(x));
					if (!isExistingDependency && !isUntracked)
					{
						recordProbes.TryAdd(recordPath, exists);
					}
				}
				return recordProbes;
			}
		}

		/// <summary>
		/// Gets globs for the imports with a wildcard in their path, so that a file appearing that one would import
		/// makes the record invalid.
		/// </summary>
		/// <remarks>
		/// Only an import that found a file or has no condition is known to have been expanded. Only a path with no
		/// property is known to mean what it meant to the import, since a property can be set again after it, and
		/// Project.ExpandString evaluates MSBuildThisFileDirectory and the like for the project file rather than the
		/// importing one.
		/// </remarks>
		/// <param name="project">The evaluated project</param>
		/// <param name="untrackedDirectories">
		/// Directories whose files to leave out, from <see cref="GetUntrackedDirectories"/>
		/// </param>
		/// <returns>The globs</returns>
		internal static List<CsProjBuildRecord.Glob> GetWildcardImportGlobs(Project project, List<DirectoryReference> untrackedDirectories)
		{
			List<CsProjBuildRecord.Glob> globs = [];
			IEnumerable<ProjectRootElement> files = [project.Xml, .. project.Imports.Select(x => x.ImportedProject).Distinct()];
			foreach (ProjectImportElement import in files.SelectMany(x => x.Imports))
			{
				string path = import.Project;
				if (path.IndexOfAny(['*', '?']) < 0 || path.IndexOfAny(['$', '@', '%']) >= 0 || !String.IsNullOrEmpty(import.Sdk))
				{
					continue;
				}

				List<ResolvedImport> imported = [.. project.Imports.Where(x => x.ImportingElement == import)];
				if (imported.Count == 0 && (!String.IsNullOrEmpty(import.Condition) || import.AllParents.Any(x => !String.IsNullOrEmpty(x.Condition))))
				{
					continue;
				}

				// Validation takes a file the glob finds that isn't a dependency for a new one
				if (imported.Any(x => IsNuGetFile(Path.GetRelativePath(project.DirectoryPath, x.ImportedProject.FullPath))))
				{
					continue;
				}

				// The deepest directory without a wildcard, which validation lists files from
				string fullPath = Path.GetFullPath(path, import.ContainingProject.DirectoryPath);
				int wildcard = fullPath.IndexOfAny(['*', '?']);
				DirectoryReference location = new(fullPath[..(fullPath.LastIndexOf(Path.DirectorySeparatorChar, wildcard) + 1)]);
				if (!untrackedDirectories.Any(x => location == x || location.IsUnderDirectory(x)))
				{
					// Written as the imported files are as dependencies, since CleanGlobString would collapse
					// the leading separators of a UNC path
					globs.Add(new CsProjBuildRecord.Glob()
					{
						ItemType = "Import",
						Include = [ToRecordPath(Path.GetRelativePath(project.DirectoryPath, fullPath))],
						Exclude = [],
						Remove = []
					});
				}
			}
			return globs;
		}

		/// <summary>
		/// A property reference in an MSBuild expression, $(Name), including one with a method called on it, $(Name.Method())
		/// </summary>
		[GeneratedRegex(@"\$\(\s*([A-Za-z_][A-Za-z0-9_\-]*)\s*[\).]")]
		private static partial Regex PropertyReferenceRegex();

		/// <summary>
		/// The expressions in an element that evaluation expands
		/// </summary>
		private static string[] GetExpressions(ProjectElement element)
		{
			return element switch
			{
				ProjectPropertyElement property => [property.Condition, property.Value],
				ProjectItemElement item => [item.Condition, item.Include, item.Exclude, item.Remove, item.Update],
				ProjectMetadataElement metadata => [metadata.Condition, metadata.Value],
				ProjectImportElement import => [import.Condition, import.Project],
				_ => [element.Condition],
			};
		}

		/// <summary>
		/// Converts a path for a build record
		/// </summary>
		/// <param name="path">Path to convert</param>
		/// <returns>The path with '/' separators</returns>
		private static string ToRecordPath(string path)
		{
			return path.Replace('\\', '/');
		}

		private static string CleanGlobString(string globString)
		{
			const char Separator = '/';
			const char OtherSeparator = '\\';

			char[] chars = globString.ToCharArray();
			int p = 0;
			for (int i = 0; i < globString.Length; ++i, ++p)
			{
				if (chars[i] == OtherSeparator)
				{
					chars[p] = Separator;
				}
				else
				{
					chars[p] = chars[i];
				}

				// Collapse adjacent separators
				if (i > 0 && chars[p] == Separator && chars[p - 1] == Separator)
				{
					p -= 1;
				}
			}

			return new string(chars, 0, p);
		}

		/// <summary>
		/// Writes a project referencing every project to build, so that one 'dotnet build' builds them all.
		/// </summary>
		/// <remarks>
		/// It references none of its dependencies' output assemblies to prevent version conflicts from being
		/// reported spuriously.
		/// </remarks>
		private static async Task<FileReference> WriteScriptBuildProjectAsync(IEnumerable<FileReference> projects, ICsProjBuildHook hook, CancellationToken cancellationToken)
		{
			FileReference projectPath = FileReference.Combine(hook.WritableEngineDirectory, "Intermediate", "Build",
				$"EpicGames.ScriptBuild.{GetEngineDirectoryHash(hook)}", "EpicGames.ScriptBuild.csproj");

			XDocument document = new(
				new XElement("Project",
					new XAttribute("Sdk", "Microsoft.NET.Sdk"),
					new XElement("Import", new XAttribute("Project", @"$(EngineDir)\Source\Programs\Shared\UnrealEngine.csproj.props")),
					new XElement("PropertyGroup",
						new XElement("EnableDefaultItems", "false")
					),
					new XElement("ItemGroup",
						projects.Order().Select(project =>
							new XElement("ProjectReference",
								new XAttribute("Include", Path.GetRelativePath(projectPath.Directory.FullName, project.FullName)),
								new XAttribute("ReferenceOutputAssembly", "false"),
								new XAttribute("PrivateAssets", "All"),
								new XElement("Private", "false")
							)
						)
					)
				)
			);

			StringBuilder output = new();
			output.AppendLine("<?xml version=\"1.0\" encoding=\"utf-8\"?>");

			XmlWriterSettings xmlSettings = new();
			xmlSettings.Async = true;
			xmlSettings.Indent = true;
			xmlSettings.OmitXmlDeclaration = true;

			using (XmlWriter writer = XmlWriter.Create(output, xmlSettings))
			{
				await document.SaveAsync(writer, cancellationToken);
			}
			DirectoryReference.CreateDirectory(projectPath.Directory);
			await FileReference.WriteAllTextIfDifferentAsync(projectPath, output.ToString(), cancellationToken);

			return projectPath;
		}

		private static async Task<bool> RunDotnetAsync(IEnumerable<string> arguments, ICsProjBuildHook hook, ILogger logger, CancellationToken cancellationToken)
		{
			ProcessStartInfo startInfo = new()
			{
				FileName = hook.DotnetPath.FullName,
				Arguments = String.Join(' ', arguments),
				WorkingDirectory = DirectoryReference.Combine(hook.EngineDirectory, "Source").FullName,
				UseShellExecute = false,
				CreateNoWindow = true,
				RedirectStandardOutput = true,
				RedirectStandardError = true,
			};
			startInfo.EnvironmentVariables["DOTNET_MULTILEVEL_LOOKUP"] = "0"; // use only the bundled dotnet installation - ignore any other/system dotnet install
			startInfo.EnvironmentVariables["DOTNET_CLI_USE_MSBUILD_SERVER"] = "1"; // keep a persistent MSBuild server between invocations to avoid paying JIT/startup cost on every build

			using LogEventParser parser = new(logger);
			parser.AddMatchers(Log.EventParser.EnabledMatchers);

			logger.LogDebug("Running: {Application} {Arguments}", startInfo.FileName, startInfo.Arguments);
			using Process dotnetProcess = new();
			dotnetProcess.StartInfo = startInfo;
			dotnetProcess.OutputDataReceived += (sender, args) =>
			{
				string output = args.Data?.TrimEnd() ?? String.Empty;
				if (!String.IsNullOrEmpty(output))
				{
					parser.WriteLine(output);
				}
			};
			dotnetProcess.ErrorDataReceived += (sender, args) =>
			{
				string output = args.Data?.TrimEnd() ?? String.Empty;
				if (!String.IsNullOrEmpty(output))
				{
					parser.WriteLine(output);
				}
			};
			dotnetProcess.Start();
			dotnetProcess.BeginOutputReadLine();
			dotnetProcess.BeginErrorReadLine();
			await dotnetProcess.WaitForExitAsync(cancellationToken);
			return dotnetProcess.ExitCode == 0;
		}

		/// <summary>
		/// Creates the global properties every project is evaluated and built with
		/// </summary>
		/// <param name="hook">Interface to fetch data about the building environment</param>
		/// <param name="customGlobalProperties">Additional MSBuild global properties. Each value is joined into a semicolon-delimited property value.</param>
		internal static Dictionary<string, string> CreateGlobalProperties(
			ICsProjBuildHook hook,
			IReadOnlyDictionary<string, IEnumerable<string>> customGlobalProperties)
		{
			FileReference csharpTargetsFile = FileReference.Combine(hook.EngineDirectory, "Source", "Programs", "Shared", "UnrealEngine.CSharp.targets");
			Dictionary<string, string> globalProperties = new()
			{
				{ "EngineDir", hook.EngineDirectory.FullName },
				{ "EnginePath", hook.EngineDirectory.FullName },
				{ "EpicGamesMsBuild", "true" },
				{ "CustomAfterMicrosoftCommonProps", csharpTargetsFile.FullName },
				{ "UnrealEngineCSharpTargetsImported", "true" },
				{ "NoWarn", "$(NoWarn);MSB3026;NETSDK1206".Replace(";", "%3B", StringComparison.Ordinal) },
				// The Gauntlet plugin-script globs walk the entire Plugins tree during evaluation
				// (8-12s, see Gauntlet.Automation.csproj) and match no files; obsolete as of UE 5.8
				{ "EpicGamesIncludeGauntletPlugins", "false" }, 
#if DEBUG
				{ "Configuration", "Debug" },
#else
				{ "Configuration", "Development" },
#endif
			};

			// A custom property must leave the output of a project that isn't a plugin alone, since every kind of
			// script module build builds such a project into the same output, and accepts another kind's record of it
			foreach (KeyValuePair<string, IEnumerable<string>> customProperty in customGlobalProperties)
			{
				globalProperties.Add(customProperty.Key, String.Join("%3B", customProperty.Value));
			}
			return globalProperties;
		}

		/// <summary>
		/// Writes every managed assembly the running host's deps.json lists, for UnrealEngine.CSharp.targets to import.
		/// Used to prevent copying of redundant assemblies that are contained in the host's set.
		/// </summary>
		/// <param name="hook">Interface to fetch data about the building environment</param>
		/// <returns>The file written, or null if the host has no deps.json</returns>
		private static FileReference? WriteHostAssembliesFile(ICsProjBuildHook hook)
		{
			string? hostLocation = Assembly.GetEntryAssembly()?.Location;
			if (String.IsNullOrEmpty(hostLocation))
			{
				return null;
			}
			FileReference hostAssembly = new(hostLocation);
			FileReference depsFile = hostAssembly.ChangeExtension(".deps.json");
			if (!FileReference.Exists(depsFile))
			{
				return null;
			}

			DependencyContext deps;
			using (FileStream stream = FileReference.Open(depsFile, FileMode.Open, FileAccess.Read, FileShare.Read))
			using (DependencyContextJsonReader reader = new())
			{
				deps = reader.Read(stream);
			}

			SortedDictionary<string, XElement> items = new(StringComparer.OrdinalIgnoreCase);
			foreach (RuntimeLibrary library in deps.RuntimeLibraries)
			{
				bool isPackage = String.Equals(library.Type, "package", StringComparison.OrdinalIgnoreCase);

				// Every runtime assembly group, including the runtime-specific ones; placeholders mark a package with no
				// assembly for this target framework.
				IEnumerable<string> assetPaths = library.RuntimeAssemblyGroups
					.SelectMany(x => x.AssetPaths)
					.Where(x => !x.EndsWith("_._", StringComparison.Ordinal));
				IEnumerable<string> assetNames = assetPaths.Select(Path.GetFileNameWithoutExtension).OfType<string>();
				foreach (string name in assetNames)
				{
					XElement item = new(isPackage ? "_UnrealHostPackage" : "_UnrealHostProject", new XAttribute("Include", name), new XAttribute("UnrealAssemblyName", name));
					if (isPackage)
					{
						item.Add(new XAttribute("NuGetPackageId", library.Name), new XAttribute("NuGetPackageVersion", library.Version));
					}
					items.TryAdd(name, item);
				}
			}

			string propsFilename = $"{hostAssembly.GetFileNameWithoutExtension()}.HostAssemblies.{GetEngineDirectoryHash(hook)}.props";
			FileReference file = FileReference.Combine(hook.WritableEngineDirectory, "Intermediate", "Build", propsFilename);
			string contents = new XElement("Project", new XElement("ItemGroup", items.Values)).ToString();
			DirectoryReference.CreateDirectory(file.Directory);
			FileReference.WriteAllTextIfDifferent(file, contents);
			return file;
		}

		/// <summary>
		/// Evaluates a project, choosing the same target framework for a multi-targeted project that the build does
		/// </summary>
		/// <param name="projectPath">Full path to the project</param>
		/// <param name="globalProperties">Global properties, from <see cref="CreateGlobalProperties"/></param>
		/// <param name="projectCollection">Collection to evaluate the project in</param>
		/// <param name="fileSystem">
		/// File system of the evaluation context to evaluate the project in, which the other evaluations of a build
		/// share
		/// </param>
		/// <param name="logger">Destination logger</param>
		/// <returns>
		/// The evaluated project and what evaluating it tested for, or null if loading failed, which has been logged
		/// </returns>
		internal static (Project Project, ProbeRecordingFileSystem Probes)? LoadProject(
			string projectPath,
			Dictionary<string, string> globalProperties,
			ProjectCollection projectCollection,
			ProbeRoutingFileSystem fileSystem,
			ILogger logger)
		{
			// Microsoft.Build.Evaluation.Project doesn't give a lot of useful information if this fails,
			// so make sure to print our own diagnostic info if something goes wrong
			try
			{
				// The outer evaluation of a multi-targeted project chooses the target framework, so what it tests for
				// counts too
				ProbeRecordingFileSystem probes = new();
				Project project = EvaluateProject(projectPath, globalProperties, toolsVersion: null, projectCollection, fileSystem, probes);

				HashSet<string> targetFrameworks = [.. (project.GetProperty("TargetFrameworks")?.EvaluatedValue ?? String.Empty)
					.Split(';', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries)];
				if (targetFrameworks.Count > 0)
				{
					Dictionary<string, string> innerProps = project.GlobalProperties.ToDictionary(kvp => kvp.Key, kvp => kvp.Value);
					if (!innerProps.ContainsKey("TargetFramework") && targetFrameworks.Contains("net10.0"))
					{
						innerProps["TargetFramework"] = "net10.0";
					}
					if (!innerProps.ContainsKey("TargetFramework") && targetFrameworks.Contains("net9.0"))
					{
						innerProps["TargetFramework"] = "net9.0";
					}
					if (!innerProps.ContainsKey("TargetFramework") && targetFrameworks.Contains("net8.0"))
					{
						innerProps["TargetFramework"] = "net8.0";
					}
					if (!innerProps.ContainsKey("TargetFramework"))
					{
						innerProps["TargetFramework"] = targetFrameworks.Order().Last();
					}
					project = EvaluateProject(project.FullPath, innerProps, project.ToolsVersion, project.ProjectCollection, fileSystem, probes);
				}
				return (project, probes);
			}
			catch (Microsoft.Build.Exceptions.InvalidProjectFileException exception)
			{
				logger.LogWarning(exception, "Could not load project file {ProjectPath}: {Message}", projectPath, exception.BaseMessage);
				return null;
			}
		}

		/// <summary>
		/// Evaluates a project in a shared evaluation context, recording what evaluation tests for
		/// </summary>
		/// <param name="projectPath">Full path to the project</param>
		/// <param name="globalProperties">Global properties to evaluate the project with</param>
		/// <param name="toolsVersion">Tools version to evaluate the project with, or null for the default</param>
		/// <param name="projectCollection">Collection to evaluate the project in</param>
		/// <param name="fileSystem">File system of the evaluation context to evaluate the project in</param>
		/// <param name="probes">File system to record what evaluation tests for to</param>
		/// <returns>The evaluated project</returns>
		private static Project EvaluateProject(
			string projectPath,
			IDictionary<string, string> globalProperties,
			string? toolsVersion,
			ProjectCollection projectCollection,
			ProbeRoutingFileSystem fileSystem,
			ProbeRecordingFileSystem probes)
		{
			return fileSystem.Evaluate(probes, context => Project.FromFile(projectPath, new ProjectOptions
			{
				GlobalProperties = globalProperties,
				ToolsVersion = toolsVersion,
				ProjectCollection = projectCollection,
				// Disable evaluating elements with false conditions, as it's significantly expensive (up to 35 seconds of wall-time).
				LoadSettings = ProjectLoadSettings.DoNotEvaluateElementsWithFalseCondition,
				EvaluationContext = context,
			}));
		}

		/// <summary>
		/// Gets the name of the global mutex held while building, so that no two processes build or clean the same
		/// engine's projects at once
		/// </summary>
		/// <param name="hook">Interface to fetch data about the building environment</param>
		internal static string GetBuildMutexName(ICsProjBuildHook hook)
		{
			return $"Global\\CsProj_{GetEngineDirectoryHash(hook)}";
		}

		/// <summary>
		/// Identifies the engine being built for. Files generated for it are named with this, because an installed
		/// engine's writable directory is shared with every other installed engine.
		/// </summary>
		/// <param name="hook">Interface to fetch data about the building environment</param>
		private static string GetEngineDirectoryHash(ICsProjBuildHook hook)
		{
			return $"{XxHash3.HashToUInt64(MemoryMarshal.AsBytes(hook.EngineDirectory.FullName.AsSpan())):x16}";
		}

		private static async Task<bool> RunDotnetBuildAsync(IEnumerable<FileReference> projects, Dictionary<string, string> globalProperties, ICsProjBuildHook hook, ILogger logger, CancellationToken cancellationToken)
		{
			if (!projects.Any())
			{
				return true;
			}

			// Acquire a mutex to prevent running builds from different processes concurrently
			Task<IDisposable> mutexTask = SingleInstanceMutex.AcquireAsync(GetBuildMutexName(hook), cancellationToken);

			Task delayTask = Task.Delay(TimeSpan.FromSeconds(1.0), cancellationToken);
			if (await Task.WhenAny(mutexTask, delayTask) == delayTask)
			{
				logger.LogInformation("dotnet build is already running. Waiting for it to terminate...");
			}

			using IDisposable mutex = await mutexTask;

			Stopwatch stopwatch = Stopwatch.StartNew();

			FileReference buildProject;
			if (projects.Count() > 1)
			{
				buildProject = await WriteScriptBuildProjectAsync(projects, hook, cancellationToken);
			}
			else
			{
				buildProject = projects.First();
			}

			Dictionary<string, string> buildProperties = new(globalProperties);
			FileReference? hostAssembliesFile = WriteHostAssembliesFile(hook);
			if (hostAssembliesFile != null)
			{
				buildProperties.Add("UnrealHostAssembliesFile", hostAssembliesFile.FullName);
			}

			IEnumerable<string> arguments = [
				"build",
				$"\"{buildProject}\"",
				"-nologo",
				"-v:quiet",
				.. buildProperties.Select(x => $"\"/p:{x.Key}={x.Value}\""),
			];

			bool result = await RunDotnetBuildAttemptAsync(arguments, hook, logger, cancellationToken);

			logger.LogInformation("Build {Count} projects time: {TimeSeconds:0.00} s", projects.Count(), stopwatch.Elapsed.TotalSeconds);

			return result;
		}

		private static async Task<bool> RunDotnetBuildAttemptAsync(IEnumerable<string> arguments, ICsProjBuildHook hook, ILogger logger, CancellationToken cancellationToken)
		{
			bool result = false;
			CaptureLogger captureLogger = new();

			// MacOS has been experiencing intermittent SIGBUS errors when building, so retry a few times on failure
			if (OperatingSystem.IsMacOS())
			{
				int maxRetries = 3;
				TimeSpan retryDelay = new(0, 0, 1);
				int count = 0;

				while (count < maxRetries && !cancellationToken.IsCancellationRequested)
				{
					captureLogger = new();
					result = await RunDotnetAsync(arguments, hook, captureLogger, cancellationToken);
					if (result)
					{
						break;
					}
					count++;
					if (count < maxRetries)
					{
						logger.LogInformation("dotnet command failed. Retrying in {Seconds} seconds... ({Count}/{MaxRetries})", retryDelay.Seconds, count, maxRetries);
						await Task.Delay(retryDelay, cancellationToken);
					}
					else
					{
						logger.LogInformation("dotnet command failed after {MaxRetries} attempts", maxRetries);
					}
				}
			}
			else
			{
				result = await RunDotnetAsync(arguments, hook, captureLogger, cancellationToken);
			}

			// If successful downgrade logs to Debug
			if (result)
			{
				captureLogger.Events.ForEach(x => x.Level = LogLevel.Debug);
			}
			captureLogger.RenderTo(logger);

			return result;
		}
	}
}
