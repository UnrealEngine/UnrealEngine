// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.Diagnostics.CodeAnalysis;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Reflection.Metadata;
using System.Reflection.PortableExecutable;
using System.Runtime.InteropServices;
using System.Runtime.Loader;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.DependencyModel;
using Microsoft.Extensions.Logging;

namespace UnrealBuildBase.PluginAssemblies;

/// <summary>
/// Partitions the assemblies reachable from the built plugin assemblies into those that can safely be shared
/// by the whole process and those that cannot, by reading each plugin assembly's .deps.json.
/// </summary>
/// <remarks>
/// This exists to support a correct implementation of a plugin system that allows different plugins to have
/// conflicting versions of dependencies, and to report when such conflicts are irreconcilable.
///
/// The analysis is driven entirely by .deps.json and by <see cref="AssemblyDependencyResolver"/>. It never
/// enumerates an output directory, so it does not assume an assembly is physically present next to the
/// plugin assembly that depends on it.
/// </remarks>
public sealed class PluginAssemblyGraph
{
	private PluginAssemblyGraph(
		IReadOnlyDictionary<string, FileReference> sharedAssemblies,
		IReadOnlyDictionary<FileReference, IReadOnlyList<string>> privateAssemblies,
		IReadOnlyList<AssemblyConflict> conflicts,
		IReadOnlyList<string> unfixableConflicts,
		IReadOnlyList<string> allowedConflicts,
		IReadOnlyList<AllowedHostConflict> unmatchedAllowedHostConflicts,
		IReadOnlyList<string> duplicatedPluginAssemblies,
		IReadOnlyList<string> duplicatedFiles,
		IReadOnlyList<string> misreportedVersions,
		IReadOnlyList<string> unanalysableAssemblies,
		IReadOnlyList<string> unreadableDependencies,
		IReadOnlyList<string> unresolvedDependencies)
	{
		SharedAssemblies = sharedAssemblies;
		PrivateAssemblies = privateAssemblies;
		Conflicts = conflicts;
		UnfixableConflicts = unfixableConflicts;
		AllowedConflicts = allowedConflicts;
		UnmatchedAllowedHostConflicts = unmatchedAllowedHostConflicts;
		DuplicatedPluginAssemblies = duplicatedPluginAssemblies;
		DuplicatedFiles = duplicatedFiles;
		MisreportedVersions = misreportedVersions;
		UnanalysableAssemblies = unanalysableAssemblies;
		UnreadableDependencies = unreadableDependencies;
		UnresolvedDependencies = unresolvedDependencies;
	}

	/// <summary>
	/// Assemblies loaded once for the whole process, mapped to the file to load them from. A name the host or
	/// the platform it runs on supplies maps to that copy, and a plugin assembly's name to its own file. For
	/// conflicts between plugins, the most used copy is shared.
	/// </summary>
	public IReadOnlyDictionary<string, FileReference> SharedAssemblies { get; }

	/// <summary>
	/// Assemblies that can't be shared due to conflicts, closed upward: an assembly that transitively
	/// references one cannot be shared with this plugin assembly either, because it would bind the shared build.
	/// </summary>
	public IReadOnlyDictionary<FileReference, IReadOnlyList<string>> PrivateAssemblies { get; }

	/// <summary>
	/// Every simple assembly name supplied in more than one build. Usually version conflicts, but a conflict
	/// can have an identical version but a different MVID.
	/// </summary>
	/// <remarks>
	/// The first source of each is the build that is shared: the host's or platform's copy if it supplies the
	/// name, a plugin assembly's own file for its name, and otherwise the build the most plugin assemblies use,
	/// which loads the fewest assemblies twice.
	/// Plugin assemblies using any other build load it privately, so only a conflict with the host is a finding.
	/// </remarks>
	public IReadOnlyList<AssemblyConflict> Conflicts { get; }

	/// <summary>
	/// Names the host or platform supplies for which some plugin assembly uses a conflicting copy. Isolating
	/// plugin assemblies cannot fix these: the host's copy has to stay shared so that types passed between
	/// the host and a plugin assembly keep their identity, and the platform's is bound by the default load
	/// context before anything else is asked, so the plugin assembly runs against a version it was not built
	/// against. The only fix is to reconcile the versions. Each is also in <see cref="Conflicts"/>.
	/// </summary>
	public IReadOnlyList<string> UnfixableConflicts { get; }

	/// <summary>
	/// Names that conflict with the host, but that have been manually allowlisted. Each is also in
	/// <see cref="Conflicts"/>, but not <see cref="UnfixableConflicts"/>.
	/// </summary>
	public IReadOnlyList<string> AllowedConflicts { get; }

	/// <summary>
	/// Allowed host conflicts given to <see cref="Create"/> that match nothing although the host or the platform
	/// supplies their name, and so are out of date. An entry for a name neither supplies is not listed.
	/// </summary>
	public IReadOnlyList<AllowedHostConflict> UnmatchedAllowedHostConflicts { get; }

	/// <summary>
	/// Plugin assemblies that some other plugin assembly would load privately, each naming that plugin assembly
	/// and the conflicted name that makes it do so. A plugin assembly is loaded in its own right, so its types
	/// would exist twice, and anything that discovers types across plugin assemblies would miss those built
	/// against the other copy.
	/// </summary>
	public IReadOnlyList<string> DuplicatedPluginAssemblies { get; }

	/// <summary>
	/// Assembly names for which one build had several candidate files. Benign, since the files are copies
	/// of the same build, but they are the targets for deduplicating automation output directories.
	/// </summary>
	public IReadOnlyList<string> DuplicatedFiles { get; }

	/// <summary>
	/// Conflicts where a plugin assembly's .deps.json records a version that the file on disk does not
	/// actually have. A dependency file that was not regenerated after a referenced project's assembly
	/// version changed describes versions that are no longer on disk, and since this analysis reads
	/// .deps.json, that invents a disagreement that does not exist. These entries are checked against the
	/// file, so they are facts rather than a heuristic. Deleting the plugin assembly's output directory and
	/// rebuilding is the fix.
	/// </summary>
	public IReadOnlyList<string> MisreportedVersions { get; }

	/// <summary>
	/// Plugin assemblies, or the host, that could not be analysed, each with the reason: a .deps.json that is
	/// missing or unreadable, or an assembly resolver that could not be created. Either way nothing says
	/// which assemblies it needs or where they are, so it cannot be vouched for, and letting it through would
	/// leave it to fail at runtime instead.
	/// </summary>
	public IReadOnlyList<string> UnanalysableAssemblies { get; }

	/// <summary>
	/// Dependencies whose file a plugin assembly resolves but which cannot be read, each naming the plugin
	/// assembly that needs it. Each would fail when loaded; reporting it here says which plugin assembly needs
	/// it and why, which the load failure would not. The real resolver only returns files that exist, so a
	/// missing one is reported as unresolved instead.
	/// </summary>
	public IReadOnlyList<string> UnreadableDependencies { get; }

	/// <summary>
	/// Dependencies a plugin assembly's .deps.json lists but its own resolver cannot find, and which neither
	/// the host nor the platform supplies, each naming the plugin assembly that needs it. The file is not in
	/// the plugin assembly's output, either because it was never copied there or because it has since been
	/// deleted. Either way it only loads while some other plugin assembly's output happens to contain it,
	/// which breaks as soon as that other plugin assembly is not built.
	/// </summary>
	public IReadOnlyList<string> UnresolvedDependencies { get; }

	/// <summary>
	/// True if the analysis found a conflict with the host that is not allowed, or a plugin assembly that would be
	/// loaded twice, or could not analyse an assembly, or could not read or resolve a dependency. Other conflicts
	/// are reported but do not count, since the plugin assemblies on builds other than the shared one load theirs
	/// privately; nor do out of date allowed conflicts, or duplicated files, which are untidy rather than wrong.
	/// </summary>
	public bool HasFindings =>
		UnfixableConflicts.Count > 0 ||
		DuplicatedPluginAssemblies.Count > 0 ||
		UnanalysableAssemblies.Count > 0 ||
		UnreadableDependencies.Count > 0 ||
		UnresolvedDependencies.Count > 0;

	/// <summary>
	/// Analyses the given plugin assemblies.
	/// </summary>
	/// <param name="pluginAssemblies">Built plugin assemblies</param>
	/// <param name="hostAssembly">
	/// The running application, whose closure is the shared contract. May be null, in which case nothing is
	/// treated as host-supplied
	/// </param>
	/// <param name="platformAssemblies">
	/// The assemblies the runtime supplies without any dependency file, such as those of the shared frameworks.
	/// These are treated like the host's: compared by version against the file given, shared from it, and never
	/// required to resolve from the plugin assembly
	/// </param>
	/// <param name="allowedHostConflicts">
	/// Versions plugin assemblies may use of a name the host or the platform supplies in another version, for
	/// conflicts that cannot be reconciled yet
	/// </param>
	/// <param name="resolveAssemblyPath">
	/// Resolves a plugin assembly and a simple assembly name to a file, or null if it cannot. Defaults to
	/// <see cref="AssemblyDependencyResolver"/> over the plugin assembly's .deps.json, which is what
	/// production should use; tests supply their own so that they need not lay real assemblies on disk
	/// </param>
	/// <returns>The analysis result</returns>
	public static PluginAssemblyGraph Create(
		IEnumerable<FileReference> pluginAssemblies,
		FileReference? hostAssembly,
		IEnumerable<FileReference> platformAssemblies,
		IEnumerable<AllowedHostConflict> allowedHostConflicts,
		Func<FileReference, string, FileReference?>? resolveAssemblyPath = null)
	{
		List<string> unanalysableAssemblies = [];
		ConcurrentDictionary<string, string> unreadableDependencies = new(StringComparer.OrdinalIgnoreCase);

		// The host's closure is the shared contract: these assemblies are already bound by the time any
		// plugin assembly loads, so a plugin assembly can never be given a different version of one of them.
		DependencyContext? hostDeps = ReadHostDependencies(hostAssembly, unanalysableAssemblies);
		Dictionary<string, HostSuppliedAssembly> hostAssemblies = ReadHostAssemblies(hostAssembly, hostDeps);

		// simpleName -> version -> the plugin assemblies and library that supply it.
		Dictionary<string, Dictionary<string, AssemblyVersionAccumulator>> assembliesByName = new(StringComparer.OrdinalIgnoreCase);
		Dictionary<FileReference, DependencyContext> pluginAssemblyDeps = [];
		Dictionary<FileReference, AssemblyDependencyResolver> resolvers = [];
		// A host without a readable .deps.json is already reported, and its resolver would fail for the same
		// reason.
		if (resolveAssemblyPath == null && hostAssembly != null && hostDeps != null)
		{
			AddResolver(resolvers, hostAssembly, TryCreateResolver(hostAssembly), unanalysableAssemblies);
		}

		// Reading each .deps.json and creating each resolver are independent per plugin assembly and are most
		// of the cost, so they run in parallel. The results are merged in the order given, so that nothing
		// downstream depends on scheduling.
		FileReference[] pluginAssemblyArray = [.. pluginAssemblies];
		LoadedPluginAssembly[] loaded = new LoadedPluginAssembly[pluginAssemblyArray.Length];
		Parallel.For(0, pluginAssemblyArray.Length, idx =>
		{
			FileReference pluginAssembly = pluginAssemblyArray[idx];
			DependencyContext? deps = TryReadDependencyContext(pluginAssembly.ChangeExtension(".deps.json"), out string? failureMessage);
			loaded[idx] = new LoadedPluginAssembly(deps, failureMessage, deps != null && resolveAssemblyPath == null ? TryCreateResolver(pluginAssembly) : default);
		});

		for (int idx = 0; idx < pluginAssemblyArray.Length; idx++)
		{
			FileReference pluginAssembly = pluginAssemblyArray[idx];
			(DependencyContext? deps, string? depsFailureMessage, ResolverCreation resolver) = loaded[idx];
			if (deps == null)
			{
				// The SDK writes a .deps.json for every build, so a missing one means the plugin assembly was
				// not built the usual way, and there is nothing to analyse it against.
				unanalysableAssemblies.Add($"{pluginAssembly.ChangeExtension(".deps.json")}: {depsFailureMessage}");
				continue;
			}
			pluginAssemblyDeps.Add(pluginAssembly, deps);

			if (resolveAssemblyPath == null)
			{
				AddResolver(resolvers, pluginAssembly, resolver, unanalysableAssemblies);
			}
		}

		// A copy of a referenced plugin assembly's output is recorded as a reference library, which says nothing
		// about where it came from, so it is attributed to the library that supplies it to the plugin assembly it
		// was copied from. It is then compared exactly as that library is, and described as the same source. The
		// host's own dependencies are walked too, so that a conflict with the host also says how the host comes to
		// have its copy.
		Dictionary<FileReference, DependencyContext> chainDeps = new(pluginAssemblyDeps);
		if (hostAssembly != null && hostDeps != null)
		{
			chainDeps.TryAdd(hostAssembly, hostDeps);
		}
		DependencyChainFinder chainFinder = new(chainDeps);
		foreach (FileReference pluginAssembly in pluginAssemblyArray.Where(pluginAssemblyDeps.ContainsKey))
		{
			foreach (RuntimeAssembly asset in GetRuntimeAssemblies(pluginAssemblyDeps[pluginAssembly]))
			{
				// The plugin assembly itself is not a dependency of anything under analysis.
				if (String.Equals(asset.SimpleName, pluginAssembly.GetFileNameWithoutExtension(), StringComparison.OrdinalIgnoreCase))
				{
					continue;
				}

				if (!assembliesByName.TryGetValue(asset.SimpleName, out Dictionary<string, AssemblyVersionAccumulator>? versions))
				{
					versions = new Dictionary<string, AssemblyVersionAccumulator>(StringComparer.OrdinalIgnoreCase);
					assembliesByName.Add(asset.SimpleName, versions);
				}

				RuntimeLibrary library = IsReference(asset.Library)
					? chainFinder.FindSupplier(pluginAssembly, asset.SimpleName) ?? asset.Library
					: asset.Library;
				string versionKey = asset.AssemblyVersion?.ToString() ?? String.Empty;
				if (!versions.TryGetValue(versionKey, out AssemblyVersionAccumulator? accumulator))
				{
					accumulator = new AssemblyVersionAccumulator(asset.AssemblyVersion, library.Name);
					versions.Add(versionKey, accumulator);
				}
				accumulator.LibraryByPluginAssembly[pluginAssembly] = library;
			}
		}

		// An allowed host conflict can only match a name the host or the platform supplies, whether or not a plugin
		// assembly uses it any more. Platforms differ: a name only the Windows Desktop framework supplies has no
		// host copy on macOS, so there an entry for it says nothing about whether it is still needed.
		FileReference[] platformAssemblyArray = [.. platformAssemblies];
		HashSet<string> suppliedNames = new(hostAssemblies.Keys, StringComparer.OrdinalIgnoreCase);
		suppliedNames.UnionWith(platformAssemblyArray.Select(x => x.GetFileNameWithoutExtension()));

		// The default load context binds the platform's assemblies before any resolver is asked, exactly as it
		// does the host's, so a name the platform supplies is treated as host-supplied.
		AddPlatformAssemblies(hostAssemblies, platformAssemblyArray, assembliesByName.Keys, unanalysableAssemblies);
		HashSet<string> hostAssemblyNames = new(hostAssemblies.Keys, StringComparer.OrdinalIgnoreCase);

		List<UnresolvedDependency> unresolvedDependencies = FindUnresolvedDependencies(pluginAssemblyDeps, hostAssemblyNames, resolvers, resolveAssemblyPath);

		// Partition by whether a name is supplied in one version or several. Each name is independent, and
		// comparing builds means reading a file per copy, so the names are partitioned in parallel and the
		// results applied afterwards.
		KeyValuePair<string, Dictionary<string, AssemblyVersionAccumulator>>[] names = [.. assembliesByName];
		NamePartition[] partitions = new NamePartition[names.Length];
		ConcurrentDictionary<FileReference, ModuleVersionIdRead> moduleVersionIds = new();
		Dictionary<string, PluginAssemblyFile> pluginAssemblyFiles = new(StringComparer.OrdinalIgnoreCase);
		foreach (FileReference pluginAssembly in pluginAssemblyArray)
		{
			string ownName = pluginAssembly.GetFileNameWithoutExtension();
			RuntimeLibrary? ownLibrary = pluginAssemblyDeps.TryGetValue(pluginAssembly, out DependencyContext? deps)
				? GetRuntimeAssemblies(deps).Where(x => String.Equals(x.SimpleName, ownName, StringComparison.OrdinalIgnoreCase)).Select(x => x.Library).FirstOrDefault()
				: null;
			pluginAssemblyFiles.TryAdd(ownName, new PluginAssemblyFile(pluginAssembly, ownLibrary));
		}
		Parallel.For(0, names.Length, idx => partitions[idx] = PartitionName(names[idx].Key, names[idx].Value,
			hostAssemblies, hostAssembly, pluginAssemblyFiles, resolvers, resolveAssemblyPath, moduleVersionIds, unreadableDependencies));

		Dictionary<string, FileReference> sharedAssemblies = new(StringComparer.OrdinalIgnoreCase);
		List<AssemblyConflict> conflicts = [];
		List<string> unfixableConflicts = [];
		List<string> allowedConflicts = [];
		AllowedHostConflict[] allowedHostConflictArray = [.. allowedHostConflicts];
		HashSet<AllowedHostConflict> matchedAllowedHostConflicts = [];
		List<string> duplicatedFiles = [];
		// For each plugin assembly, the conflicted names it uses a build of, other than the shared one.
		Dictionary<FileReference, HashSet<string>> namesOnOtherBuilds = [];
		for (int idx = 0; idx < names.Length; idx++)
		{
			(AssemblyConflict? conflict, bool isUnfixable, FileReference? sharedPath, bool isDuplicated) = partitions[idx];
			if (conflict != null)
			{
				conflicts.Add(conflict);
				if (isUnfixable)
				{
					// The first source is the host's or platform's copy, which an allowed conflict does not pin.
					AllowedHostConflict?[] allowances = [.. conflict.Sources.Skip(1).Select(x => FindAllowedHostConflict(conflict.SimpleName, x, allowedHostConflictArray))];
					matchedAllowedHostConflicts.UnionWith(allowances.OfType<AllowedHostConflict>());
					if (allowances.All(x => x != null))
					{
						allowedConflicts.Add(conflict.SimpleName);
					}
					else
					{
						unfixableConflicts.Add(conflict.SimpleName);
					}
				}
				else
				{
					foreach (FileReference pluginAssembly in conflict.Sources.Skip(1).SelectMany(x => x.PluginAssemblies))
					{
						if (!namesOnOtherBuilds.TryGetValue(pluginAssembly, out HashSet<string>? otherBuildNames))
						{
							otherBuildNames = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
							namesOnOtherBuilds.Add(pluginAssembly, otherBuildNames);
						}
						otherBuildNames.Add(conflict.SimpleName);
					}
				}
			}
			if (sharedPath != null)
			{
				sharedAssemblies.Add(names[idx].Key, sharedPath);
				if (isDuplicated)
				{
					duplicatedFiles.Add(names[idx].Key);
				}
			}
		}

		// Close each plugin assembly's other builds upward. An assembly that transitively references one of them
		// must itself be private to the plugin assembly, or it would bind the shared build.
		Dictionary<FileReference, IReadOnlyList<string>> privateAssemblies = [];
		List<string> duplicatedPluginAssemblies = [];
		foreach ((FileReference pluginAssembly, DependencyContext deps) in pluginAssemblyDeps)
		{
			if (!namesOnOtherBuilds.TryGetValue(pluginAssembly, out HashSet<string>? otherBuildNames))
			{
				continue;
			}

			List<PrivateAssembly> privateSet = ClosePrivateSet(pluginAssembly, deps, otherBuildNames, hostAssemblyNames);
			privateAssemblies.Add(pluginAssembly, [.. privateSet.Select(x => x.SimpleName)]);

			// A plugin assembly is also loaded in its own right, so loading it here as well would load it twice.
			foreach ((string simpleName, string conflictedName) in privateSet.Where(x => pluginAssemblyFiles.ContainsKey(x.SimpleName)))
			{
				duplicatedPluginAssemblies.Add($"{simpleName} would also be loaded privately by {pluginAssembly.GetFileNameWithoutExtension()}, which uses a build of {conflictedName} other than the shared one");
			}
		}

		// A name is only shared while some plugin assembly that depends on it does not load it privately. A plugin
		// assembly's own file is loaded in its own right, so its name stays shared.
		foreach (string privateName in privateAssemblies.Values.SelectMany(x => x).Distinct(StringComparer.OrdinalIgnoreCase).Where(x => !pluginAssemblyFiles.ContainsKey(x)).ToList())
		{
			IEnumerable<FileReference> dependents = assembliesByName.TryGetValue(privateName, out Dictionary<string, AssemblyVersionAccumulator>? versions)
				? versions.Values.SelectMany(x => x.PluginAssemblies)
				: [];
			if (dependents.All(x => privateAssemblies.TryGetValue(x, out IReadOnlyList<string>? privateNames) && privateNames.Contains(privateName, StringComparer.OrdinalIgnoreCase)))
			{
				sharedAssemblies.Remove(privateName);
			}
		}

		// Check each reported conflict against the files themselves. Only the conflict set is worth the file
		// reads, and a conflict contradicted by disk means the plugin assembly's .deps.json was not
		// regenerated.
		List<string> misreportedVersions = VerifyConflictsAgainstDisk(conflicts, resolvers, resolveAssemblyPath, unreadableDependencies);

		return new PluginAssemblyGraph(
			sharedAssemblies,
			privateAssemblies,
			[.. conflicts.OrderBy(x => x.SimpleName, StringComparer.OrdinalIgnoreCase).Select(x => AddChains(x, chainFinder))],
			[.. unfixableConflicts.Order(StringComparer.OrdinalIgnoreCase)],
			[.. allowedConflicts.Order(StringComparer.OrdinalIgnoreCase)],
			[.. allowedHostConflictArray.Where(x => !matchedAllowedHostConflicts.Contains(x) && suppliedNames.Contains(x.SimpleName))],
			[.. duplicatedPluginAssemblies.Order(StringComparer.OrdinalIgnoreCase)],
			// Only report names that are still shared, so that every entry here is in SharedAssemblies.
			[.. duplicatedFiles.Where(sharedAssemblies.ContainsKey).Order(StringComparer.OrdinalIgnoreCase)],
			misreportedVersions,
			[.. unanalysableAssemblies.Order(StringComparer.OrdinalIgnoreCase)],
			// Keyed on the plugin assembly, name and file, so that one file two readers failed on is reported once.
			[.. unreadableDependencies.Select(x => $"{x.Key}, which {x.Value}").Order(StringComparer.OrdinalIgnoreCase)],
			[.. unresolvedDependencies.Select(x => DescribeUnresolvedDependency(x, chainFinder)).Order(StringComparer.OrdinalIgnoreCase)]);
	}

	/// <summary>
	/// Writes the analysis to the log.
	/// </summary>
	/// <param name="logger">The logger to write to</param>
	/// <param name="asErrors">
	/// Log findings as errors rather than at low verbosity, and out of date allowed conflicts as warnings rather than
	/// at debug verbosity
	/// </param>
	/// <returns>True if there are findings, as <see cref="HasFindings"/> counts them</returns>
	public bool LogFindings(ILogger logger, bool asErrors)
	{
		LogLevel detailLevel = asErrors ? LogLevel.Information : LogLevel.Debug;
		LogLevel severeLevel = asErrors ? LogLevel.Error : LogLevel.Warning;

		logger.LogDebug("Plugin assemblies: {SharedCount} shared, {ConflictCount} conflicting, {PrivatePluginAssemblyCount} plugin assemblies needing private copies",
			SharedAssemblies.Count, Conflicts.Count, PrivateAssemblies.Count);

		// Each category says once what its findings mean and what to do about them, so that each finding is a
		// single line that still stands on its own.

		// Conflicts with the host get categories of their own below; do not report them twice. The rest are not
		// findings, but they say which plugin assemblies load what privately.
		LogCategory(logger, detailLevel, "Isolated conflicts",
			"The first build of each is shared: a plugin assembly's own file for its name, or else the most used. The plugin assemblies using another build load it privately, with everything they use that depends on it.",
			[.. Conflicts.Where(x => !UnfixableConflicts.Contains(x.SimpleName) && !AllowedConflicts.Contains(x.SimpleName))],
			x => logger.Log(detailLevel, "Plugin assemblies disagree about {Description}\n{Chains}", x.Describe(), FormatChains(x)));

		LogCategory(logger, LogLevel.Debug, "Duplicated files", null, DuplicatedFiles,
			x => logger.LogDebug("{SimpleName} resolves to more than one copy of the same build; one was chosen deterministically", x));

		// Unlike other conflicts, no isolation of plugin assemblies can resolve these, so they need the versions
		// reconciled. Still only a warning unless asked to check, because the plugin assemblies concerned may
		// never reach the difference, and refusing to run would also break every command that does not use them.
		// Each includes the versions and the plugin assemblies on each side: without them a run that reports
		// twenty of these gives no clue that one plugin assembly is the odd one out, which is the usual cause.
		LogCategory(logger, severeLevel, "Conflicts with the host",
			"The first version of each is the copy the host or platform supplies, which every plugin assembly is bound to, so these cannot be isolated. The versions must be reconciled.",
			UnfixableConflicts,
			x => LogHostConflict(logger, severeLevel, x));

		LogCategory(logger, detailLevel, "Allowed conflicts with the host",
			"These are allowed until the versions can be reconciled. The first version of each is the copy the host or platform supplies, which the plugin assemblies using the others run against.",
			AllowedConflicts,
			x => LogHostConflict(logger, detailLevel, x));

		// Only a check can say an entry is out of date. Otherwise the plugin assemblies that need it may just not be
		// among those analysed, as in a staged build that leaves them out.
		LogLevel unmatchedLevel = asErrors ? LogLevel.Warning : LogLevel.Debug;
		LogCategory(logger, unmatchedLevel, "Unmatched allowed conflicts",
			"Nothing conflicts with the host like this any more, so remove these from the allowed list.",
			UnmatchedAllowedHostConflicts,
			x => logger.Log(unmatchedLevel, "{Detail}", x.Describe()));

		LogCategory(logger, severeLevel, "Plugin assemblies loaded twice",
			"Each is also loaded independently, so its types would exist twice, and anything that discovers types across plugin assemblies would miss those built against the other copy. Align the versions concerned, or move the types plugin assemblies share into a host assembly.",
			DuplicatedPluginAssemblies,
			x => logger.Log(severeLevel, "{Detail}", x));

		// A dependency file that was not regenerated is the most common cause of a conflict that is not real,
		// so state it rather than leaving it to be deduced.
		LogCategory(logger, LogLevel.Warning, "Stale dependency files",
			"Each plugin assembly's dependency file disagrees with the file it resolves, so the conflicts above may not be real. Delete the plugin assembly's output directory and rebuild.",
			MisreportedVersions,
			x => logger.LogWarning("{Detail}", x));

		LogCategory(logger, severeLevel, "Assemblies that cannot be analysed",
			"Nothing says which assemblies these need or where they are, so they cannot be checked; rebuild them.",
			UnanalysableAssemblies,
			x => logger.Log(severeLevel, "Unable to analyse {Detail}", x));

		LogCategory(logger, severeLevel, "Unreadable dependencies",
			"These would fail when loaded; rebuild the plugin assemblies that need them.",
			UnreadableDependencies,
			x => logger.Log(severeLevel, "{Detail}", x));

		LogCategory(logger, severeLevel, "Unresolved dependencies",
			"These are not in the plugin assembly's output, because they were never copied there or have since been deleted, so they only load while another plugin assembly's output happens to contain them. A plugin assembly must copy its own dependencies; rebuild it if it already does.",
			UnresolvedDependencies,
			x => logger.Log(severeLevel, "{Detail}", x));

		return HasFindings;
	}

	/// <summary>
	/// Lists every managed assembly a dependency context supplies to this process, with the library that supplies it. Each
	/// library's assemblies are the ones the runtime would load: see <see cref="SelectRuntimeAssemblyGroup"/>.
	/// </summary>
	internal static IEnumerable<RuntimeAssembly> GetRuntimeAssemblies(DependencyContext context)
	{
		foreach (RuntimeLibrary library in context.RuntimeLibraries)
		{
			RuntimeAssetGroup? group = SelectRuntimeAssemblyGroup(library.RuntimeAssemblyGroups);
			if (group == null)
			{
				continue;
			}

			foreach (RuntimeFile file in group.RuntimeFiles)
			{
				// Placeholder entries mark a package that supplies no assembly for this target framework or runtime.
				if (file.Path.EndsWith("_._", StringComparison.Ordinal))
				{
					continue;
				}

				// Every library records its assembly's version, except a plugin assembly's entry for itself.
				Version? assemblyVersion = Version.TryParse(file.AssemblyVersion, out Version? parsedVersion) ? parsedVersion : null;
				yield return new RuntimeAssembly(Path.GetFileNameWithoutExtension(file.Path), assemblyVersion, library);
			}
		}
	}

	/// <summary>
	/// This process's runtime identifier and the ones it falls back to, most specific first.
	/// </summary>
	private static readonly ImmutableArray<string> s_runtimeIdentifierFallbacks = GetRuntimeIdentifierFallbacks();

	/// <summary>
	/// Chooses a library's assemblies as the runtime does: the group for the most specific runtime identifier this process
	/// falls back to, or the runtime-agnostic group if it has none, so a build for another runtime is never chosen.
	/// </summary>
	private static RuntimeAssetGroup? SelectRuntimeAssemblyGroup(IReadOnlyList<RuntimeAssetGroup> groups)
	{
		RuntimeAssetGroup? selected = null;
		int selectedRank = Int32.MaxValue;
		foreach (RuntimeAssetGroup group in groups)
		{
			int rank = String.IsNullOrEmpty(group.Runtime)
				? s_runtimeIdentifierFallbacks.Length
				: s_runtimeIdentifierFallbacks.FindIndex(x => String.Equals(x, group.Runtime, StringComparison.OrdinalIgnoreCase));
			if (rank >= 0 && rank < selectedRank)
			{
				selected = group;
				selectedRank = rank;
			}
		}
		return selected;
	}

	/// <summary>
	/// The runtime identifiers whose runtime-specific assets this process can use, most specific first.
	/// </summary>
	private static ImmutableArray<string> GetRuntimeIdentifierFallbacks()
	{
		// Runtime identifiers always end in the architecture e.g. win-x64, ubuntu.22.04-x64 or linux-musl-x64
		string runtimeIdentifier = RuntimeInformation.RuntimeIdentifier;
		string architecture = runtimeIdentifier[(runtimeIdentifier.LastIndexOf('-') + 1)..];
		List<string> runtimeIdentifiers = [runtimeIdentifier];
		if (OperatingSystem.IsWindows())
		{
			runtimeIdentifiers.AddRange([$"win-{architecture}", "win"]);
		}
		else if (OperatingSystem.IsMacOS())
		{
			runtimeIdentifiers.AddRange([$"osx-{architecture}", "osx", $"unix-{architecture}", "unix"]);
		}
		else
		{
			if (runtimeIdentifier.Contains("musl", StringComparison.OrdinalIgnoreCase))
			{
				runtimeIdentifiers.AddRange([$"linux-musl-{architecture}", "linux-musl"]);
			}
			runtimeIdentifiers.AddRange([$"linux-{architecture}", "linux", $"unix-{architecture}", "unix"]);
		}
		runtimeIdentifiers.Add("any");
		return [.. runtimeIdentifiers.Distinct(StringComparer.OrdinalIgnoreCase)];
	}

	/// <summary>
	/// Writes one category of findings, set apart under a header, or nothing if it has none.
	/// </summary>
	/// <param name="logger">The logger to write to</param>
	/// <param name="level">The level the findings are logged at</param>
	/// <param name="category">The category's name, for its header</param>
	/// <param name="explanation">What every finding in the category means and what to do about it, if needed</param>
	/// <param name="findings">The findings in the category</param>
	/// <param name="logFinding">Logs a single finding</param>
	private static void LogCategory<T>(ILogger logger, LogLevel level, string category, string? explanation,
		IReadOnlyCollection<T> findings, Action<T> logFinding)
	{
		if (findings.Count == 0)
		{
			return;
		}

		LogLevel headerLevel = GetDetailLevel(level);
		logger.Log(headerLevel, "");
		logger.Log(headerLevel, "=== {Category} ({Count}) ===", category, findings.Count);
		if (explanation != null)
		{
			logger.Log(headerLevel, "{Explanation}", explanation);
		}

		foreach (T finding in findings)
		{
			logFinding(finding);
		}
	}

	/// <summary>
	/// Writes one conflict with the host, with how each side comes to depend on its version.
	/// </summary>
	private void LogHostConflict(ILogger logger, LogLevel level, string simpleName)
	{
		AssemblyConflict? conflict = Conflicts.FirstOrDefault(x => String.Equals(x.SimpleName, simpleName, StringComparison.OrdinalIgnoreCase));
		logger.Log(level, "Plugin assemblies use a different version from the host of {Description}\n{Chains}",
			conflict?.Describe() ?? simpleName, conflict != null ? FormatChains(conflict) : String.Empty);
	}

	/// <summary>
	/// Formats how the plugin assemblies in a conflict come to depend on each build, one indented line each, to
	/// follow the conflict in the same message.
	/// </summary>
	private static string FormatChains(AssemblyConflict conflict)
	{
		return String.Join('\n', conflict.DescribeChains().Select(x => $"    {x}"));
	}

	/// <summary>
	/// Gets the level for a line that explains findings logged at the given level without being a finding itself:
	/// information, unless the findings are less severe than that.
	/// </summary>
	private static LogLevel GetDetailLevel(LogLevel level)
	{
		return level < LogLevel.Information ? level : LogLevel.Information;
	}

	/// <summary>
	/// Records how each plugin assembly in a conflict comes to depend on each build, since its project file often
	/// does not mention it.
	/// </summary>
	private static AssemblyConflict AddChains(AssemblyConflict conflict, DependencyChainFinder chainFinder)
	{
		return conflict with
		{
			Sources = [.. conflict.Sources.Select(x => x with
			{
				Chains = [.. x.PluginAssemblies.Select(y => chainFinder.Find(y, conflict.SimpleName)).OfType<DependencyChain>()]
			})]
		};
	}

	private static string DescribeUnresolvedDependency(UnresolvedDependency dependency, DependencyChainFinder chainFinder)
	{
		string pluginAssemblyName = dependency.PluginAssembly.GetFileNameWithoutExtension();
		DependencyChain? chain = chainFinder.Find(dependency.PluginAssembly, dependency.SimpleName);
		return chain != null
			? $"{pluginAssemblyName} depends on {dependency.SimpleName} but cannot resolve it: {chain.Describe()}"
			: $"{pluginAssemblyName} depends on {dependency.SimpleName} from {dependency.Library.Name} {dependency.Library.Version} but cannot resolve it";
	}

	/// <summary>
	/// For each conflicting name, reads the assembly version actually recorded in the file each contributing
	/// plugin assembly resolves, and reports any that disagrees with what .deps.json claimed.
	/// </summary>
	private static List<string> VerifyConflictsAgainstDisk(
		List<AssemblyConflict> conflicts,
		Dictionary<FileReference, AssemblyDependencyResolver> resolvers,
		Func<FileReference, string, FileReference?>? resolveAssemblyPath,
		ConcurrentDictionary<string, string> unreadableDependencies)
	{
		List<string> misreported = [];
		foreach (AssemblyConflict conflict in conflicts)
		{
			foreach (AssemblySource source in conflict.Sources)
			{
				if (source.AssemblyVersion == null)
				{
					continue;
				}

				foreach (FileReference pluginAssembly in source.PluginAssemblies)
				{
					foreach ((_, FileReference candidate) in ResolvePaths(conflict.SimpleName, [pluginAssembly], resolvers, resolveAssemblyPath))
					{
						if (!FileReference.Exists(candidate))
						{
							unreadableDependencies.TryAdd(DescribeUnreadableDependency(pluginAssembly, conflict.SimpleName, candidate), "does not exist");
							continue;
						}

						Version? actualVersion;
						try
						{
							actualVersion = AssemblyName.GetAssemblyName(candidate.FullName).Version;
						}
						catch (Exception ex)
						{
							unreadableDependencies.TryAdd(DescribeUnreadableDependency(pluginAssembly, conflict.SimpleName, candidate), $"cannot be read: {ex.Message}");
							continue;
						}

						if (actualVersion != null && actualVersion != source.AssemblyVersion)
						{
							misreported.Add($"{pluginAssembly.GetFileNameWithoutExtension()} claims {conflict.SimpleName} {source.AssemblyVersion} but {candidate} is {actualVersion}");
						}
					}
				}
			}
		}
		return [.. misreported.Order(StringComparer.OrdinalIgnoreCase)];
	}

	/// <summary>
	/// Decides how one simple assembly name is supplied: whether it is a conflict, which is unfixable if it is
	/// against the host, and the file to load its shared build from.
	/// </summary>
	private static NamePartition PartitionName(
		string simpleName,
		Dictionary<string, AssemblyVersionAccumulator> versions,
		Dictionary<string, HostSuppliedAssembly> hostAssemblies,
		FileReference? hostAssembly,
		Dictionary<string, PluginAssemblyFile> pluginAssemblyFiles,
		Dictionary<FileReference, AssemblyDependencyResolver> resolvers,
		Func<FileReference, string, FileReference?>? resolveAssemblyPath,
		ConcurrentDictionary<FileReference, ModuleVersionIdRead> moduleVersionIds,
		ConcurrentDictionary<string, string> unreadableDependencies)
	{
		if (hostAssemblies.TryGetValue(simpleName, out HostSuppliedAssembly host))
		{
			// The host or the platform binds its own copy before any plugin assembly loads, and that copy has
			// to stay shared, so every plugin assembly runs against that version whatever it was built against.
			// A reference to an older version still binds, which only means the mismatch surfaces later as a
			// missing member or changed behaviour. Only versions are compared, not builds: a plugin assembly
			// carrying a different build of something the host or platform ships is either left over from a
			// dependent that was not rebuilt because its reference assemblies were unchanged, or a package copy
			// of a framework assembly, and either way that copy is never loaded.
			List<AssemblySource> differingFromHost = FindSourcesDifferingFromHost(versions, host);
			if (differingFromHost.Count > 0)
			{
				return new NamePartition(new AssemblyConflict(simpleName,
					[new AssemblySource(host.AssemblyVersion, null, host.LibraryName, host.LibraryVersion, [hostAssembly ?? host.File!]), .. differingFromHost]),
					true, null, false);
			}

			// Otherwise it is shared like any other name, from the host's or platform's own copy.
			FileReference? hostCopy = host.File ?? ResolvePaths(simpleName, [hostAssembly!], resolvers, resolveAssemblyPath).Select(x => x.File).FirstOrDefault();
			return new NamePartition(null, false, hostCopy, false);
		}

		// A plugin assembly is loaded from its own file whatever the others copy, so that build is the shared one.
		if (pluginAssemblyFiles.TryGetValue(simpleName, out PluginAssemblyFile own) &&
			GetModuleVersionId(own.File, moduleVersionIds).ModuleVersionId is Guid ownBuild)
		{
			return PartitionPluginAssemblyName(simpleName, own, ownBuild, versions, resolvers, resolveAssemblyPath, moduleVersionIds, unreadableDependencies);
		}

		// One version is not one build, since some packages keep one assembly version across releases. Only the
		// files can tell builds apart, and only a version resolving to more than one file has anything to compare.
		List<AssemblySource> sources = [];
		List<ResolvedPath> resolved = [];
		foreach (AssemblyVersionAccumulator version in versions.Values.OrderBy(x => x.AssemblyVersion ?? new Version(0, 0)))
		{
			List<ResolvedPath> versionResolved = ResolvePaths(simpleName, version.PluginAssemblies, resolvers, resolveAssemblyPath);
			resolved.AddRange(versionResolved);

			// Files that cannot be read are reported in their own right, so builds are only told apart when some can.
			List<AssemblySource> builds = versionResolved.Select(x => x.File).Distinct().Count() > 1
				? GroupByBuild(simpleName, version, versionResolved, moduleVersionIds, unreadableDependencies)
				: [];
			sources.AddRange(builds.Count > 0
				? builds
				: [new AssemblySource(version.AssemblyVersion, null, version.LibraryName, version.DescribeLibraryVersions(version.PluginAssemblies), [.. version.PluginAssemblies.OrderBy(x => x.FullName, StringComparer.OrdinalIgnoreCase)])]);
		}

		if (sources.Count > 1)
		{
			sources = PutSharedBuildFirst(sources);
			HashSet<FileReference> sharedBuildUsers = [.. sources[0].PluginAssemblies];
			return PartitionConflict(new AssemblyConflict(simpleName, sources), [.. resolved.Where(x => sharedBuildUsers.Contains(x.PluginAssembly))], hostAssembly);
		}

		// Nothing resolving it is already reported as unresolved.
		List<FileReference> candidates = [.. resolved.Select(x => x.File).Distinct()];
		return candidates.Count == 0
			? new NamePartition(null, false, null, false)
			: new NamePartition(null, false, ChoosePath(candidates, hostAssembly), candidates.Count > 1);
	}

	/// <summary>
	/// Partitions the name of a plugin assembly that other plugin assemblies copy. Its own file is the shared build,
	/// and a copy of any other build is a conflict.
	/// </summary>
	private static NamePartition PartitionPluginAssemblyName(string simpleName, PluginAssemblyFile own, Guid ownBuild,
		Dictionary<string, AssemblyVersionAccumulator> versions,
		Dictionary<FileReference, AssemblyDependencyResolver> resolvers,
		Func<FileReference, string, FileReference?>? resolveAssemblyPath,
		ConcurrentDictionary<FileReference, ModuleVersionIdRead> moduleVersionIds,
		ConcurrentDictionary<string, string> unreadableDependencies)
	{
		List<AssemblySource> copies = [.. versions.Values.SelectMany(x =>
			GroupByBuild(simpleName, x, ResolvePaths(simpleName, x.PluginAssemblies, resolvers, resolveAssemblyPath), moduleVersionIds, unreadableDependencies))];
		List<AssemblySource> otherBuilds = [.. copies.Where(x => x.ModuleVersionId != ownBuild)];
		bool isCopied = copies.Count > otherBuilds.Count;
		if (otherBuilds.Count == 0)
		{
			return new NamePartition(null, false, own.File, isCopied);
		}

		Version? ownVersion;
		try
		{
			ownVersion = AssemblyName.GetAssemblyName(own.File.FullName).Version;
		}
		catch (Exception)
		{
			ownVersion = null;
		}

		// The plugin assembly's own entry in its .deps.json describes its file; without that, the copies of the
		// same build do.
		HashSet<FileReference> sameBuildUsers = [.. copies.Where(x => x.ModuleVersionId == ownBuild).SelectMany(x => x.PluginAssemblies)];
		string libraryVersion = own.Library?.Version ?? String.Join(", ", versions.Values
			.SelectMany(x => x.LibraryByPluginAssembly.Where(y => sameBuildUsers.Contains(y.Key)).Select(y => y.Value.Version))
			.Distinct()
			.Order(StringComparer.Ordinal));
		AssemblySource ownSource = new(ownVersion, ownBuild, own.Library?.Name ?? simpleName, libraryVersion,
			[own.File, .. sameBuildUsers.OrderBy(x => x.FullName, StringComparer.OrdinalIgnoreCase)]);
		return new NamePartition(new AssemblyConflict(simpleName, [ownSource, .. otherBuilds]), false, own.File, isCopied);
	}

	/// <summary>
	/// Puts the build the most plugin assemblies use first, to minimize the number of loaded isolated assemblies.
	/// </summary>
	private static List<AssemblySource> PutSharedBuildFirst(List<AssemblySource> builds)
	{
		AssemblySource shared = builds
			.OrderByDescending(x => x.PluginAssemblies.Count)
			.ThenByDescending(x => x.AssemblyVersion ?? new Version(0, 0))
			// A list of several library versions, from one build reached through several packages, is not ordered.
			.ThenByDescending(x => TryParseLibraryVersion(x.LibraryVersion, out Version? release, out _) ? release : null)
			.ThenBy(x => x.PluginAssemblies[0].FullName, StringComparer.OrdinalIgnoreCase)
			.First();
		return [shared, .. builds.Where(x => !ReferenceEquals(x, shared))];
	}

	/// <summary>
	/// Makes the partition for a conflict among plugin assemblies, shared from a file the shared build resolves to.
	/// </summary>
	/// <param name="conflict">The conflict, with the shared build first</param>
	/// <param name="sharedPaths">The files the plugin assemblies using the shared build resolve it to</param>
	/// <param name="hostAssembly">The host, whose directory is preferred</param>
	private static NamePartition PartitionConflict(AssemblyConflict conflict, List<ResolvedPath> sharedPaths, FileReference? hostAssembly)
	{
		// Nothing resolving the shared build is already reported as unresolved.
		List<FileReference> candidates = [.. sharedPaths.Select(x => x.File).Distinct()];
		return candidates.Count == 0
			? new NamePartition(conflict, false, null, false)
			: new NamePartition(conflict, false, ChoosePath(candidates, hostAssembly), candidates.Count > 1);
	}

	/// <summary>
	/// Lists every dependency a plugin assembly cannot resolve itself and that neither the host nor the
	/// platform supplies. Platform-supplied names are in <paramref name="hostAssemblyNames"/> by this point.
	/// </summary>
	private static List<UnresolvedDependency> FindUnresolvedDependencies(Dictionary<FileReference, DependencyContext> pluginAssemblyDeps,
		HashSet<string> hostAssemblyNames,
		Dictionary<FileReference, AssemblyDependencyResolver> resolvers, Func<FileReference, string, FileReference?>? resolveAssemblyPath)
	{
		ConcurrentBag<UnresolvedDependency> unresolved = [];
		Parallel.ForEach(pluginAssemblyDeps, entry =>
		{
			(FileReference pluginAssembly, DependencyContext deps) = entry;

			// A plugin assembly without a resolver is already reported as unanalysable.
			if (resolveAssemblyPath == null && !resolvers.ContainsKey(pluginAssembly))
			{
				return;
			}

			string ownName = pluginAssembly.GetFileNameWithoutExtension();
			foreach ((string simpleName, _, RuntimeLibrary library) in GetRuntimeAssemblies(deps))
			{
				if (String.Equals(simpleName, ownName, StringComparison.OrdinalIgnoreCase) || hostAssemblyNames.Contains(simpleName))
				{
					continue;
				}

				if (ResolvePaths(simpleName, [pluginAssembly], resolvers, resolveAssemblyPath).Count == 0)
				{
					unresolved.Add(new UnresolvedDependency(pluginAssembly, simpleName, library));
				}
			}
		});
		return [.. unresolved];
	}

	private static ResolverCreation TryCreateResolver(FileReference assembly)
	{
		try
		{
			return new ResolverCreation(new AssemblyDependencyResolver(assembly.FullName), null);
		}
		catch (Exception ex)
		{
			return new ResolverCreation(null, ex.Message);
		}
	}

	private static void AddResolver(Dictionary<FileReference, AssemblyDependencyResolver> resolvers, FileReference assembly,
		ResolverCreation created, List<string> unanalysableAssemblies)
	{
		if (created.Resolver != null)
		{
			resolvers.Add(assembly, created.Resolver);
		}
		else
		{
			unanalysableAssemblies.Add($"{assembly}: unable to create an assembly resolver ({created.FailureMessage})");
		}
	}

	/// <summary>
	/// Adds each platform assembly that some plugin assembly depends on to the host-supplied set, with the
	/// version its file carries. A name the host's own closure supplies keeps the host's entry, and only names
	/// something depends on are read, since reading a version means opening the file.
	/// </summary>
	private static void AddPlatformAssemblies(Dictionary<string, HostSuppliedAssembly> hostAssemblies,
		IEnumerable<FileReference> platformAssemblies, IEnumerable<string> dependencyNames, List<string> unanalysableAssemblies)
	{
		HashSet<string> dependencyNameSet = new(dependencyNames, StringComparer.OrdinalIgnoreCase);
		foreach (FileReference platformAssembly in platformAssemblies)
		{
			string simpleName = platformAssembly.GetFileNameWithoutExtension();
			if (!dependencyNameSet.Contains(simpleName) || hostAssemblies.ContainsKey(simpleName))
			{
				continue;
			}

			// A file that cannot be read is still the one that binds, so it stays host-supplied, with no version
			// to compare against.
			Version? assemblyVersion = null;
			try
			{
				assemblyVersion = AssemblyName.GetAssemblyName(platformAssembly.FullName).Version;
			}
			catch (Exception ex)
			{
				unanalysableAssemblies.Add($"{platformAssembly}: unable to read its assembly version ({ex.Message})");
			}

			// Shared frameworks are laid out as <framework>/<version>/, which names the source in diagnostics.
			DirectoryReference versionDirectory = platformAssembly.Directory;
			string frameworkName = versionDirectory.ParentDirectory?.GetDirectoryName() ?? "platform";
			hostAssemblies[simpleName] = new HostSuppliedAssembly(assemblyVersion, frameworkName, versionDirectory.GetDirectoryName(), false, platformAssembly);
		}
	}

	/// <summary>
	/// Reads the host's .deps.json, reporting the host as unanalysable if it cannot be read.
	/// </summary>
	private static DependencyContext? ReadHostDependencies(FileReference? hostAssembly, List<string> unanalysableAssemblies)
	{
		if (hostAssembly == null)
		{
			return null;
		}

		FileReference depsFile = hostAssembly.ChangeExtension(".deps.json");
		DependencyContext? deps = TryReadDependencyContext(depsFile, out string? failureMessage);
		if (deps == null)
		{
			unanalysableAssemblies.Add($"{depsFile}: {failureMessage}");
		}
		return deps;
	}

	/// <summary>
	/// Lists every assembly in the host's closure, with the version the host supplies it at. Without the host's
	/// dependencies, which are already reported, that is only the host itself.
	/// </summary>
	private static Dictionary<string, HostSuppliedAssembly> ReadHostAssemblies(FileReference? hostAssembly, DependencyContext? hostDeps)
	{
		Dictionary<string, HostSuppliedAssembly> assemblies = new(StringComparer.OrdinalIgnoreCase);
		if (hostAssembly == null)
		{
			return assemblies;
		}

		string hostName = hostAssembly.GetFileNameWithoutExtension();
		assemblies[hostName] = new HostSuppliedAssembly(null, hostName, String.Empty, false, null);
		if (hostDeps == null)
		{
			return assemblies;
		}

		foreach ((string simpleName, Version? assemblyVersion, RuntimeLibrary library) in GetRuntimeAssemblies(hostDeps))
		{
			assemblies[simpleName] = new HostSuppliedAssembly(assemblyVersion, library.Name, library.Version, IsPackage(library), null);
		}
		return assemblies;
	}

	/// <summary>
	/// Lists the plugin assemblies that use a different version of a host-supplied name from the host,
	/// grouped by the assembly and library version they use.
	/// </summary>
	private static List<AssemblySource> FindSourcesDifferingFromHost(Dictionary<string, AssemblyVersionAccumulator> versions,
		HostSuppliedAssembly host)
	{
		List<AssemblySource> sources = [];
		foreach (AssemblyVersionAccumulator version in versions.Values.OrderBy(x => x.AssemblyVersion ?? new Version(0, 0)))
		{
			// One assembly version can come from several library versions, which is the case the library
			// version comparison exists for, so each is judged separately.
			foreach (IGrouping<LibraryIdentity, FileReference> byLibrary in version.PluginAssemblies
				.GroupBy(x => new LibraryIdentity(version.LibraryByPluginAssembly[x].Version, IsPackage(version.LibraryByPluginAssembly[x])))
				.OrderBy(x => x.Key.Version, StringComparer.Ordinal))
			{
				if (DiffersFromHost(version.AssemblyVersion, byLibrary.Key.Version, byLibrary.Key.IsPackage, host))
				{
					sources.Add(new AssemblySource(version.AssemblyVersion, null, version.LibraryName, byLibrary.Key.Version,
						[.. byLibrary.OrderBy(x => x.FullName, StringComparer.OrdinalIgnoreCase)]));
				}
			}
		}
		return sources;
	}

	private static bool DiffersFromHost(Version? assemblyVersion, string libraryVersion, bool isPackage,
		HostSuppliedAssembly host)
	{
		// The assembly versions are compared first. The library version only matters when they agree, which
		// is how a package that keeps one assembly version across releases carries different code. It is only
		// comparable between two packages: a project library carries the project's own version, and a raw
		// assembly reference carries the assembly version, so neither says anything about a package's.
		if (assemblyVersion != null && host.AssemblyVersion != null && assemblyVersion != host.AssemblyVersion)
		{
			return true;
		}
		return isPackage && host.IsPackage && LibraryVersionsDiffer(libraryVersion, host.LibraryVersion);
	}

	/// <summary>
	/// Compares two NuGet versions as releases. Missing numeric components are zero, so 2.4.1 and 2.4.1.0 are
	/// the same release, and build metadata after a '+' is ignored, but a prerelease label distinguishes
	/// them. A version that cannot be parsed is no evidence either way, so it is not reported as differing.
	/// </summary>
	private static bool LibraryVersionsDiffer(string first, string second)
	{
		return TryParseLibraryVersion(first, out Version? firstVersion, out string firstLabel)
			&& TryParseLibraryVersion(second, out Version? secondVersion, out string secondLabel)
			&& (firstVersion != secondVersion || !String.Equals(firstLabel, secondLabel, StringComparison.OrdinalIgnoreCase));
	}

	/// <summary>
	/// Finds the allowed host conflict, if any, that permits one source of a conflict with the host.
	/// </summary>
	private static AllowedHostConflict? FindAllowedHostConflict(string simpleName, AssemblySource source, AllowedHostConflict[] allowedHostConflicts)
	{
		return allowedHostConflicts.FirstOrDefault(x =>
			String.Equals(x.SimpleName, simpleName, StringComparison.OrdinalIgnoreCase) &&
			x.AssemblyVersion == source.AssemblyVersion &&
			LibraryVersionsMatch(x.LibraryVersion, source.LibraryVersion));
	}

	/// <summary>
	/// Compares two library versions as releases, as <see cref="LibraryVersionsDiffer"/> does, except that a
	/// version that cannot be parsed only matches the same text.
	/// </summary>
	private static bool LibraryVersionsMatch(string first, string second)
	{
		if (String.Equals(first, second, StringComparison.OrdinalIgnoreCase))
		{
			return true;
		}
		return TryParseLibraryVersion(first, out Version? firstVersion, out string firstLabel)
			&& TryParseLibraryVersion(second, out Version? secondVersion, out string secondLabel)
			&& firstVersion == secondVersion
			&& String.Equals(firstLabel, secondLabel, StringComparison.OrdinalIgnoreCase);
	}

	private static bool TryParseLibraryVersion(string libraryVersion, [NotNullWhen(true)] out Version? version, out string prereleaseLabel)
	{
		int metadataIdx = libraryVersion.IndexOf('+', StringComparison.Ordinal);
		string release = metadataIdx < 0 ? libraryVersion : libraryVersion[..metadataIdx];

		int labelIdx = release.IndexOf('-', StringComparison.Ordinal);
		prereleaseLabel = labelIdx < 0 ? String.Empty : release[(labelIdx + 1)..];

		if (!Version.TryParse(labelIdx < 0 ? release : release[..labelIdx], out Version? parsed))
		{
			version = null;
			return false;
		}
		version = new Version(parsed.Major, parsed.Minor, Math.Max(parsed.Build, 0), Math.Max(parsed.Revision, 0));
		return true;
	}

	private static bool IsPackage(RuntimeLibrary library)
	{
		return String.Equals(library.Type, "package", StringComparison.OrdinalIgnoreCase);
	}

	private static bool IsReference(RuntimeLibrary library)
	{
		return String.Equals(library.Type, "reference", StringComparison.OrdinalIgnoreCase);
	}

	/// <summary>
	/// Reads a .deps.json, returning null rather than throwing if it is absent or unreadable.
	/// </summary>
	private static DependencyContext? TryReadDependencyContext(FileReference depsFile, out string? failureMessage)
	{
		if (!FileReference.Exists(depsFile))
		{
			failureMessage = "file does not exist";
			return null;
		}

		try
		{
			using FileStream stream = FileReference.Open(depsFile, FileMode.Open, FileAccess.Read, FileShare.Read);
			using DependencyContextJsonReader reader = new();
			failureMessage = null;
			return reader.Read(stream);
		}
		catch (Exception ex)
		{
			failureMessage = ex.Message;
			return null;
		}
	}

	private static List<ResolvedPath> ResolvePaths(string simpleName, IEnumerable<FileReference> pluginAssemblies,
		Dictionary<FileReference, AssemblyDependencyResolver> resolvers,
		Func<FileReference, string, FileReference?>? resolveAssemblyPath)
	{
		// Resolve through each plugin assembly's own resolver so that the path comes from that plugin
		// assembly's dependency graph rather than from whatever happens to be on disk beside it.
		List<ResolvedPath> paths = [];
		AssemblyName assemblyName = new(simpleName);

		foreach (FileReference pluginAssembly in pluginAssemblies)
		{
			if (resolveAssemblyPath != null)
			{
				FileReference? resolved = resolveAssemblyPath(pluginAssembly, simpleName);
				if (resolved != null)
				{
					paths.Add(new ResolvedPath(pluginAssembly, resolved));
				}
				continue;
			}

			if (!resolvers.TryGetValue(pluginAssembly, out AssemblyDependencyResolver? resolver))
			{
				continue;
			}

			string? path = resolver.ResolveAssemblyToPath(assemblyName);
			if (path != null)
			{
				paths.Add(new ResolvedPath(pluginAssembly, new FileReference(path)));
			}
		}

		return paths;
	}

	/// <summary>
	/// Splits the plugin assemblies that agree on one assembly version by the build of the file each
	/// resolves, so that copies of one build group together and different builds of the same version do not.
	/// </summary>
	private static List<AssemblySource> GroupByBuild(string simpleName, AssemblyVersionAccumulator version,
		List<ResolvedPath> resolved,
		ConcurrentDictionary<FileReference, ModuleVersionIdRead> moduleVersionIds,
		ConcurrentDictionary<string, string> unreadableDependencies)
	{
		Dictionary<Guid, List<FileReference>> pluginAssembliesByBuild = [];
		foreach ((FileReference pluginAssembly, FileReference file) in resolved)
		{
			ModuleVersionIdRead read = GetModuleVersionId(file, moduleVersionIds);

			// A file that cannot be read is reported in its own right. It is no evidence of a different build,
			// so it does not make a conflict as well.
			if (read.ModuleVersionId is not Guid build)
			{
				unreadableDependencies.TryAdd(DescribeUnreadableDependency(pluginAssembly, simpleName, file), read.FailureMessage!);
				continue;
			}

			if (!pluginAssembliesByBuild.TryGetValue(build, out List<FileReference>? pluginAssemblies))
			{
				pluginAssemblies = [];
				pluginAssembliesByBuild.Add(build, pluginAssemblies);
			}
			pluginAssemblies.Add(pluginAssembly);
		}

		return [.. pluginAssembliesByBuild
			.Select(x => new AssemblySource(version.AssemblyVersion, x.Key, version.LibraryName, version.DescribeLibraryVersions(x.Value),
				[.. x.Value.OrderBy(y => y.FullName, StringComparer.OrdinalIgnoreCase)]))
			.OrderBy(x => x.PluginAssemblies[0].FullName, StringComparer.OrdinalIgnoreCase)];
	}

	/// <summary>
	/// Reads a file's MVID once, however many plugin assemblies resolve it.
	/// </summary>
	private static ModuleVersionIdRead GetModuleVersionId(FileReference file, ConcurrentDictionary<FileReference, ModuleVersionIdRead> moduleVersionIds)
	{
		return moduleVersionIds.GetOrAdd(file, x =>
		{
			Guid? moduleVersionId = ReadModuleVersionId(x, out string? failureMessage);
			return new ModuleVersionIdRead(moduleVersionId, failureMessage);
		});
	}

	/// <summary>
	/// Reads the MVID from an assembly's metadata. The compiler generates a new one for every build and
	/// copying a file preserves it, so it tells builds apart exactly without hashing the whole file.
	/// </summary>
	private static Guid? ReadModuleVersionId(FileReference file, out string? failureMessage)
	{
		if (!FileReference.Exists(file))
		{
			failureMessage = "does not exist";
			return null;
		}

		try
		{
			using FileStream stream = FileReference.Open(file, FileMode.Open, FileAccess.Read, FileShare.Read);
			using PEReader peReader = new(stream);
			MetadataReader metadataReader = peReader.GetMetadataReader();
			failureMessage = null;
			return metadataReader.GetGuid(metadataReader.GetModuleDefinition().Mvid);
		}
		catch (Exception ex)
		{
			failureMessage = $"cannot be read: {ex.Message}";
			return null;
		}
	}

	private static string DescribeUnreadableDependency(FileReference pluginAssembly, string simpleName, FileReference file)
	{
		return $"{pluginAssembly.GetFileNameWithoutExtension()} resolves {simpleName} to {file}";
	}

	private static FileReference ChoosePath(List<FileReference> candidates, FileReference? hostAssembly)
	{
		if (candidates.Count == 1)
		{
			return candidates[0];
		}

		// Deterministic, and never dependent on timestamps or on enumeration order: prefer the host's own
		// directory, then the shortest path, then ordinal comparison. Host-supplied names never reach here,
		// since they take the host's copy directly, so the host directory preference only matters if a plugin
		// assembly's output shares the host's directory. Revisit it when plugin output directories are
		// deduplicated.
		DirectoryReference? hostDirectory = hostAssembly?.Directory;
		return candidates
			.OrderByDescending(x => hostDirectory != null && x.Directory == hostDirectory)
			.ThenBy(x => x.FullName.Length)
			.ThenBy(x => x.FullName, StringComparer.OrdinalIgnoreCase)
			.First();
	}

	/// <summary>
	/// Closes the conflicted names a plugin assembly uses another build of upward through its .deps.json, giving
	/// each assembly it must load privately with the conflicted name that makes it private.
	/// </summary>
	private static List<PrivateAssembly> ClosePrivateSet(FileReference pluginAssembly, DependencyContext deps, HashSet<string> conflictedNames,
		HashSet<string> hostAssemblyNames)
	{
		// Library names that this plugin assembly supplies, and which of them are conflicted. .deps.json keys
		// its dependency lists by library name, so the walk is over libraries rather than assemblies.
		Dictionary<string, List<string>> assembliesByLibrary = new(StringComparer.OrdinalIgnoreCase);
		foreach ((string simpleName, _, RuntimeLibrary library) in GetRuntimeAssemblies(deps))
		{
			if (!assembliesByLibrary.TryGetValue(library.Name, out List<string>? assemblyNames))
			{
				assemblyNames = [];
				assembliesByLibrary.Add(library.Name, assemblyNames);
			}
			assemblyNames.Add(simpleName);
		}

		// Each private library, mapped to the conflicted name that makes it private.
		Dictionary<string, string> conflictedNameByPrivateLibrary = new(StringComparer.OrdinalIgnoreCase);
		foreach ((string libraryName, List<string> assemblies) in assembliesByLibrary)
		{
			string? conflictedName = assemblies.FirstOrDefault(conflictedNames.Contains);
			if (conflictedName != null)
			{
				conflictedNameByPrivateLibrary.Add(libraryName, conflictedName);
			}
		}

		if (conflictedNameByPrivateLibrary.Count == 0)
		{
			return [];
		}

		// Walk references upward until nothing new becomes private. The graph is small - tens of libraries
		// per plugin assembly - so repeated passes are cheaper than building a reverse index.
		bool changed = true;
		while (changed)
		{
			changed = false;
			foreach (RuntimeLibrary library in deps.RuntimeLibraries)
			{
				if (conflictedNameByPrivateLibrary.ContainsKey(library.Name))
				{
					continue;
				}
				foreach (Dependency dependency in library.Dependencies)
				{
					if (conflictedNameByPrivateLibrary.TryGetValue(dependency.Name, out string? conflictedName))
					{
						conflictedNameByPrivateLibrary.Add(library.Name, conflictedName);
						changed = true;
						break;
					}
				}
			}
		}

		// The host's assemblies are bound before any plugin assembly loads, so they can never be private
		// however the references run. If one of them reaches a conflicted name that is an unfixable conflict,
		// reported separately, not something to paper over here. The plugin assembly's own entry depends on
		// everything it uses, so the walk always reaches it, but it is the plugin assembly rather than
		// something it loads privately.
		string ownName = pluginAssembly.GetFileNameWithoutExtension();
		Dictionary<string, string> conflictedNameByPrivateName = new(StringComparer.OrdinalIgnoreCase);
		foreach ((string libraryName, string conflictedName) in conflictedNameByPrivateLibrary)
		{
			if (!assembliesByLibrary.TryGetValue(libraryName, out List<string>? assemblies))
			{
				continue;
			}
			foreach (string simpleName in assemblies)
			{
				if (!hostAssemblyNames.Contains(simpleName) && !String.Equals(simpleName, ownName, StringComparison.OrdinalIgnoreCase))
				{
					conflictedNameByPrivateName.TryAdd(simpleName, conflictedName);
				}
			}
		}

		return [.. conflictedNameByPrivateName
			.OrderBy(x => x.Key, StringComparer.OrdinalIgnoreCase)
			.Select(x => new PrivateAssembly(x.Key, x.Value))];
	}

	/// <summary>
	/// An assembly in the host's closure or supplied by the platform it runs on, with the version it is supplied
	/// at. <see cref="File"/> is the platform's copy, or null for the host's, which resolves through the host.
	/// </summary>
	private readonly record struct HostSuppliedAssembly(Version? AssemblyVersion, string LibraryName, string LibraryVersion, bool IsPackage, FileReference? File);

	/// <summary>
	/// What was read for one plugin assembly: its dependency context, or why it could not be read, and its
	/// resolver.
	/// </summary>
	private readonly record struct LoadedPluginAssembly(DependencyContext? Deps, string? DepsFailureMessage, ResolverCreation Resolver);

	/// <summary>
	/// An assembly resolver, or why one could not be created.
	/// </summary>
	private readonly record struct ResolverCreation(AssemblyDependencyResolver? Resolver, string? FailureMessage);

	/// <summary>
	/// How one simple assembly name is supplied: whether it is a conflict, which is unfixable if it is against the
	/// host, and the file to load its shared build from, which is null for an unfixable conflict or when nothing
	/// resolves it.
	/// </summary>
	private readonly record struct NamePartition(AssemblyConflict? Conflict, bool IsUnfixable, FileReference? SharedPath, bool IsDuplicated);

	/// <summary>
	/// An assembly a plugin assembly must load privately, with the conflicted name the plugin assembly uses
	/// another build of that makes it private, which may be the assembly itself.
	/// </summary>
	private readonly record struct PrivateAssembly(string SimpleName, string ConflictedName);

	/// <summary>
	/// A plugin assembly's own file, with its own entry in its .deps.json if that was read.
	/// </summary>
	private readonly record struct PluginAssemblyFile(FileReference File, RuntimeLibrary? Library);

	/// <summary>
	/// The MVID read from a file, or why it could not be read.
	/// </summary>
	private readonly record struct ModuleVersionIdRead(Guid? ModuleVersionId, string? FailureMessage);

	/// <summary>
	/// A dependency a plugin assembly lists but cannot resolve, with the library that lists it.
	/// </summary>
	private readonly record struct UnresolvedDependency(FileReference PluginAssembly, string SimpleName, RuntimeLibrary Library);

	/// <summary>
	/// The file a plugin assembly resolves a name to.
	/// </summary>
	private readonly record struct ResolvedPath(FileReference PluginAssembly, FileReference File);

	/// <summary>
	/// A library version and whether it is a package's, which is what decides whether it can be compared.
	/// </summary>
	private readonly record struct LibraryIdentity(string Version, bool IsPackage);
}
