// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// =============================================================================
//  SelectorFileUtils.cs — selector-file resolution engine
// =============================================================================
//  Turns authored selector documents (SelectorFile) into a concrete SelectorResolution
//  against a cooked PackageGraph: which packages carry which tags, and the per-payload
//  on-demand opinion. Policies run in file order then policy order; on-demand opinions are
//  last-writer-wins per payload. The core Resolve() takes an already-built class
//  hierarchy so it is unit-testable with no oplog or ini; ResolveConfigured() is the
//  convenience entry point that reads config, loads the files, and builds the hierarchy
//  from the oplog op collection.
// =============================================================================

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading.Tasks;
using AutomationScripts;
using UnrealBuildBase;
using EpicGames.Core;
using EpicGames.IoStore;
using Microsoft.Extensions.Logging;
using UnrealBuildTool;

namespace AutomationScripts.Oplog
{
#nullable enable

	/// <summary>
	/// Class-path → descendant expansion used by the resolver.
	/// <c>ExpandClass</c>: a class always expands to itself, plus its transitive descendants when
	/// <c>includeSubclasses</c> is set and the hierarchy carries them. Decoupled from the oplog op so
	/// the resolver can be exercised with a hand-built hierarchy.
	/// </summary>
	public sealed class SelectorClassHierarchy
	{
		private readonly Dictionary<string, HashSet<string>> _parentToDescendants;

		public SelectorClassHierarchy(IReadOnlyDictionary<string, HashSet<string>> parentToDescendants)
		{
			_parentToDescendants = new Dictionary<string, HashSet<string>>(StringComparer.OrdinalIgnoreCase);
			foreach (KeyValuePair<string, HashSet<string>> kv in parentToDescendants)
			{
				_parentToDescendants[kv.Key] = kv.Value;
			}
		}

		/// <summary>Builds a hierarchy from the cook op; an absent op yields an empty (self-only) hierarchy.</summary>
		public static SelectorClassHierarchy FromOp(SelectorClassHierarchyOp? op) =>
			new SelectorClassHierarchy(op?.ClassPathToDescendants
				?? new Dictionary<string, HashSet<string>>(StringComparer.OrdinalIgnoreCase));

		/// <summary>Expand each class to itself ∪ its descendants (when <paramref name="includeSubclasses"/>).</summary>
		public HashSet<string> ExpandClasses(IEnumerable<string> classPaths, bool includeSubclasses)
		{
			HashSet<string> result = new(StringComparer.OrdinalIgnoreCase);
			foreach (string cls in classPaths)
			{
				if (string.IsNullOrWhiteSpace(cls))
				{
					continue;
				}
				result.Add(cls);
				if (includeSubclasses && _parentToDescendants.TryGetValue(cls, out HashSet<string>? descendants))
				{
					foreach (string d in descendants)
					{
						result.Add(d);
					}
				}
			}
			return result;
		}
	}

	/// <summary>
	/// One ordered resolution scope: the selector files to apply and, optionally, the package nodes the
	/// scope's policies may touch. <see cref="AllowedNodes"/> null = unrestricted (the global scope);
	/// non-null = the scope is masked to that set, so even a broad selection (<c>regex:^/</c>, a folder
	/// root, a whole-class seed) captures only those nodes — used to confine an install item's selector to
	/// the packages it strictly owns.
	/// </summary>
	public sealed class ResolveScope
	{
		public ResolveScope(IReadOnlyList<SelectorFile> files, IReadOnlySet<PackageNode>? allowedNodes = null)
		{
			Files = files;
			AllowedNodes = allowedNodes;
		}

		public IReadOnlyList<SelectorFile> Files { get; }
		public IReadOnlySet<PackageNode>? AllowedNodes { get; }
	}

	/// <summary>
	/// A per-install-item selector scope at the <see cref="SelectorFileUtils.ResolveConfigured"/> boundary:
	/// the selector files (as paths, loaded inside ResolveConfigured) and the packages that item owns. The
	/// caller resolves the paths (it knows the project/plugin directories); ResolveConfigured loads them and
	/// applies them after the global scope, masked to <see cref="AllowedNodes"/>.
	/// </summary>
	public sealed class ScopedSelectorFiles
	{
		public ScopedSelectorFiles(IReadOnlyList<FileReference> files, IReadOnlySet<PackageNode> allowedNodes)
		{
			Files = files;
			AllowedNodes = allowedNodes;
		}

		public IReadOnlyList<FileReference> Files { get; }
		public IReadOnlySet<PackageNode> AllowedNodes { get; }
	}

	/// <summary>Resolution engine for authored selector files</summary>
	public static class SelectorFileUtils
	{
		private const string TextureClassPath = "/Script/Engine.Texture";
		private const string StaticMeshClassPath = "/Script/Engine.StaticMesh";
		private const string WidthTag = "Width";
		private const string LodGroupTag = "LODGroup";
		private const string QualityTag = "Quality";
		private const string NaniteTag = "Nanite";
		private const string LodIdxTag = "LodIdx";

		/// <summary>
		/// Convenience entry point for the chunk assigners: reads the global <c>[OplogChunkAssignment]
		/// +SelectorFile=</c> list from <paramref name="gameIni"/> (resolved against
		/// <paramref name="projectDir"/>), then applies any per-install-item scopes in
		/// <paramref name="itemScopes"/> after it — each item scope loaded and masked to the packages that
		/// item owns. Builds the class hierarchy from the <see cref="SelectorClassHierarchyOp"/> among
		/// <paramref name="oplogEntries"/> and resolves the whole ordered set with one continuous generation
		/// counter (so item opinions win over the global pass). Any <paramref name="extraScopes"/> (already-loaded
		/// selector files, e.g. the per-GFP selectors) apply last, so they carry the latest generation and win
		/// over the global and item passes. A configured-but-missing file is a build error (load failures
		/// propagate). Returns an empty resolution when nothing is configured — global, item, and extra all
		/// empty — (ship dark). Policies matching <paramref name="skipPolicy"/> are not applied.
		/// </summary>
		public static SelectorResolution ResolveConfigured(
			ConfigHierarchy gameIni,
			DirectoryReference projectDir,
			PackageGraph graph,
			UnrealTargetPlatform platform,
			IEnumerable<OplogEntry> oplogEntries,
			ILogger logger,
			PluginHierarchy? plugins = null,
			IReadOnlyList<ScopedSelectorFiles>? itemScopes = null,
			IReadOnlyList<ResolveScope>? extraScopes = null,
			Predicate<SelectorPolicy>? skipPolicy = null)
		{
			// Global scope: the +SelectorFile= list, spanning all content. May be empty (item scopes only).
			var globalFiles = new List<SelectorFile>();
			if (gameIni != null
				&& gameIni.GetArray("OplogChunkAssignment", "SelectorFile", out List<string>? configured)
				&& configured != null)
			{
				foreach (string entry in configured)
				{
					if (string.IsNullOrWhiteSpace(entry))
					{
						continue;
					}
					FileReference path = Path.IsPathRooted(entry)
						? new FileReference(entry)
						: FileReference.Combine(projectDir, entry);
					globalFiles.Add(SelectorFile.Load(path, logger));
				}
			}

			var scopes = new List<ResolveScope>();
			if (globalFiles.Count > 0)
			{
				scopes.Add(new ResolveScope(globalFiles));
			}
			if (itemScopes != null)
			{
				foreach (ScopedSelectorFiles item in itemScopes)
				{
					var itemFiles = new List<SelectorFile>(item.Files.Count);
					foreach (FileReference file in item.Files)
					{
						itemFiles.Add(SelectorFile.Load(file, logger));
					}
					if (itemFiles.Count > 0)
					{
						scopes.Add(new ResolveScope(itemFiles, item.AllowedNodes));
					}
				}
			}

			// Pre-built scopes (already-loaded selector files — e.g. each GFP's parsed selector masked to that
			// plugin's nodes) apply after the global and item passes, so they carry the latest generation and
			// win. Folded into the empty-guard below, so nothing configured still ships dark.
			if (extraScopes != null)
			{
				scopes.AddRange(extraScopes);
			}

			if (scopes.Count == 0)
			{
				return SelectorResolution.Empty;
			}

			SelectorClassHierarchyOp? op = oplogEntries?.OfType<SelectorClassHierarchyOp>().FirstOrDefault();
			SelectorClassHierarchy classes = SelectorClassHierarchy.FromOp(op);
			IReadOnlySet<string>? engineMounts = plugins != null ? GatherEngineMountPoints(plugins) : null;
			SelectorResolution resolution = Resolve(graph, scopes, platform, classes, logger, engineMounts, skipPolicy);
			{
				FileReference reportPath = FileReference.Combine(
					projectDir, "Saved", "Logs", $"selector_policy_captures_{platform}.json");
				WritePolicyCaptureReport(resolution, reportPath, logger);
			}

			return resolution;
		}

		/// <summary>
		/// Builds one scope per <see cref="SelectorFileGFPOp"/>, masked to the packages under that plugin's mount point.
		/// Public because the FortniteGame.Automation ChunkAssignerShared forwarder has no InternalsVisibleTo grant.
		/// </summary>
		public static List<ResolveScope> BuildGfpSelectorScopes(PackageGraph graph, IEnumerable<SelectorFileGFPOp> gfpOps, string logContext)
		{
			List<SelectorFileGFPOp> ops = new List<SelectorFileGFPOp>(gfpOps);
			var gfpScopes = new List<ResolveScope>(ops.Count);
			if (ops.Count == 0)
			{
				return gfpScopes;
			}

			// Case-insensitive: cooked mount points are lowercase but op-key plugin names keep the authored case.
			var pluginToNodes = new Dictionary<string, HashSet<PackageNode>>(StringComparer.OrdinalIgnoreCase);
			foreach (PackageNode node in graph.AllNodes)
			{
				string mount = PackageGraph.ExtractMountPoint(graph.GetMetadata(node).PackageName);
				if (mount.Length == 0)
				{
					continue;
				}
				if (!pluginToNodes.TryGetValue(mount, out HashSet<PackageNode>? set))
				{
					set = new HashSet<PackageNode>();
					pluginToNodes[mount] = set;
				}
				set.Add(node);
			}

			foreach (SelectorFileGFPOp op in ops)
			{
				HashSet<PackageNode> owned = pluginToNodes.TryGetValue(op.PluginName, out HashSet<PackageNode>? nodes)
					? nodes : new HashSet<PackageNode>();
				Log.Logger.LogInformation(
					"{Context}: GFP '{Plugin}' selector scoped to {Count} owned package(s).",
					logContext, op.PluginName, owned.Count);
				gfpScopes.Add(new ResolveScope(new[] { op.Selector }, owned));
			}
			return gfpScopes;
		}

		/// <summary>
		/// Resolves <paramref name="files"/> against <paramref name="graph"/> for a single
		/// <paramref name="platform"/> in one unrestricted scope. Policies are evaluated in file order then
		/// authored order.
		/// </summary>
		public static SelectorResolution Resolve(
			PackageGraph graph,
			IReadOnlyList<SelectorFile> files,
			UnrealTargetPlatform platform,
			SelectorClassHierarchy classes,
			ILogger logger,
			IReadOnlySet<string>? engineMounts = null) =>
			Resolve(graph, new[] { new ResolveScope(files) }, platform, classes, logger, engineMounts);

		/// <summary>
		/// Resolves an ordered list of <paramref name="scopes"/> against <paramref name="graph"/> for a
		/// single <paramref name="platform"/>. Scopes apply in order, files in file order, policies in
		/// authored order, sharing one monotonic generation counter — so a later scope's opinion wins over an
		/// earlier one (last-writer-wins) exactly as later policies win within a scope. A scope with a
		/// non-null <see cref="ResolveScope.AllowedNodes"/> masks its policies (seeds and their dependency
		/// closure) to that node set. Policies matching <paramref name="skipPolicy"/> are not applied.
		/// </summary>
		public static SelectorResolution Resolve(
			PackageGraph graph,
			IReadOnlyList<ResolveScope> scopes,
			UnrealTargetPlatform platform,
			SelectorClassHierarchy classes,
			ILogger logger,
			IReadOnlySet<string>? engineMounts = null,
			Predicate<SelectorPolicy>? skipPolicy = null)
		{
			var builders = new Dictionary<string, SelectionBuilder>(StringComparer.OrdinalIgnoreCase);
			var tagToPackages = new Dictionary<string, SortedSet<string>>(StringComparer.OrdinalIgnoreCase);

			bool loggedEngineExclusion = false;
			var policyOrder = new List<string>();
			var policyOrderSeen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			int generation = 0;
			foreach (ResolveScope scope in scopes)
			{
				foreach (SelectorFile file in scope.Files)
				{
					// AllowEnginePaths (default false) excludes /Engine + engine-plugin mounts from scanning.
					IReadOnlySet<string>? fileEngineExclude = (!file.AllowEnginePaths && engineMounts is { Count: > 0 }) ? engineMounts : null;
					if (fileEngineExclude != null && !loggedEngineExclusion)
					{
						logger.LogInformation(
							"SelectorFileUtils: AllowEnginePaths=false — excluding {Count} engine mount point(s) (/Engine + engine plugins); no engine paths will be scanned.",
							fileEngineExclude.Count);
						loggedEngineExclusion = true;
					}

					foreach (SelectorPolicy policy in file.Policies)
					{
						if (!string.IsNullOrEmpty(policy.Name) && policyOrderSeen.Add(policy.Name))
						{
							policyOrder.Add(policy.Name);
						}

						// Per policy so on-demand opinions respect authored order across
						// granularities: a later whole-bulk can override an earlier per-payload opinion and
						// vice versa (last-writer-wins), which is what lets a later policy remove/flip earlier ones
						if (skipPolicy == null || !skipPolicy(policy))
						{
							ApplyPolicy(graph, policy, platform, classes, generation, fileEngineExclude, scope.AllowedNodes, builders, tagToPackages);
						}
						generation++;
					}
				}
			}

			var tagSets = new Dictionary<string, IReadOnlyList<string>>(StringComparer.OrdinalIgnoreCase);
			foreach (KeyValuePair<string, SortedSet<string>> kv in tagToPackages)
			{
				tagSets[kv.Key] = kv.Value.ToArray();
			}

			var selections = new Dictionary<string, PackageSelection>(StringComparer.OrdinalIgnoreCase);
			foreach (KeyValuePair<string, SelectionBuilder> kv in builders)
			{
				SelectionBuilder b = kv.Value;
				var payloads = new Dictionary<int, (BulkDirective Directive, int Generation)>(b.Payloads.Count);
				foreach (KeyValuePair<int, (BulkDirective Directive, int Generation, string PolicyName)> pkv in b.Payloads)
				{
					payloads[pkv.Key] = (pkv.Value.Directive, pkv.Value.Generation);
				}
				selections[kv.Key] = new PackageSelection(
					b.PackageName,
					b.Tags.OrderBy(t => t, StringComparer.Ordinal).ToArray(),
					b.WholeBulk,
					b.WholeBulkGeneration,
					b.AssetData,
					payloads);
			}

			IReadOnlyList<PolicyCapture> policyCaptures = ComputePolicyCaptures(graph, policyOrder, builders, logger);
			return new SelectorResolution(tagSets, selections, policyCaptures);
		}

		// -------------------------------------------------------------------------
		//  Per-policy pipeline
		// -------------------------------------------------------------------------

		private static void ApplyPolicy(
			PackageGraph graph,
			SelectorPolicy policy,
			UnrealTargetPlatform platform,
			SelectorClassHierarchy classes,
			int generation,
			IReadOnlySet<string>? engineMountsToExclude,
			IReadOnlySet<PackageNode>? allowedNodes,
			Dictionary<string, SelectionBuilder> builders,
			Dictionary<string, SortedSet<string>> tagToPackages)
		{
			// Enabled gate (C#-only; the cook-time class harvest ignores this).
			if (!policy.Enabled)
			{
				return;
			}

			// Platform gate.
			if (policy.Platforms != null
				&& !policy.Platforms.Contains(platform))
			{
				return;
			}
			if (policy.ExcludePlatforms != null
				&& policy.ExcludePlatforms.Contains(platform))
			{
				return;
			}

			// Seed set. Class scope (searchClasses) and path scope (folder/paths) INTERSECT when both are
			// present. When only one is present it is the selection source on its own. Assets are always an explicit union. 
			var seedOrder = new List<PackageNode>();
			var seedSeen = new HashSet<PackageNode>();
			bool IsEngineExcluded(PackageNode n) =>
				engineMountsToExclude != null
				&& engineMountsToExclude.Contains(PackageGraph.ExtractMountPoint(graph.GetMetadata(n).PackageName));
			// Ownership mask: outside a scope's AllowedNodes a policy captures nothing. Restricting to only the allowed nodes
			bool IsAllowed(PackageNode n) => allowedNodes == null || allowedNodes.Contains(n);
			void Add(PackageNode n) { if (!IsEngineExcluded(n) && IsAllowed(n) && seedSeen.Add(n)) { seedOrder.Add(n); } }
			void AddAll(IEnumerable<PackageNode> ns) { foreach (PackageNode n in ns) { Add(n); } }

			HashSet<string>? classScope = policy.SearchClasses is { Count: > 0 }
				? classes.ExpandClasses(policy.SearchClasses, policy.RecursiveClasses)
				: null;
			bool hasPathScope = (policy.Folder is { Count: > 0 }) || (policy.Paths is { Count: > 0 });

			if (hasPathScope)
			{
				// Path/folder scope, gated to the class set when searchClasses is also present (the intersection).
				Predicate<PackageMetadata>? classGate = classScope == null ? null : meta => classScope.Contains(meta.Class);
				if (policy.Folder != null)
				{
					foreach (string folder in policy.Folder)
					{
						AddAll(graph.QueryNodesUnderPath(folder, recursive: false, classGate));
					}
				}
				if (policy.Paths != null)
				{
					foreach (string pattern in policy.Paths)
					{
						AddAll(ResolvePath(graph, pattern, classGate));
					}
				}
			}
			else if (classScope != null)
			{
				// Class scope only — all mounts.
				AddAll(graph.GetNodesOfClasses(classScope));
			}

			if (policy.Assets != null)
			{
				foreach (string asset in policy.Assets)
				{
					if (graph.TryGetNode(asset, out PackageNode node))
					{
						Add(node);
					}
				}
			}

			if (seedOrder.Count == 0)
			{
				return;
			}

			// Dependency closure
			IReadOnlyList<PackageNode> candidates = policy.IncludeDependencies
				? graph.GetForwardDependencyClosure(seedOrder, includeRuntimeDependencies: true, includeSoftDependencies: true)
				: seedOrder;
			if (policy.IncludeDependencies && (engineMountsToExclude != null || allowedNodes != null))
			{
				// The closure can reach engine deps from non-engine seeds (drop them so no engine path is kept)
				// and, in a scoped item pass, packages another item owns (drop them so the item selector stays
				// confined to its own content).
				candidates = candidates.Where(n => !IsEngineExcluded(n) && IsAllowed(n)).ToList();
			}

			// Filters narrow to payloads; actions tag and/or set the on-demand opinion. Each candidate is a
			// distinct package, so the filter/payload evaluation is independent per package and runs in
			// parallel; the (cheap) merge into the shared accumulators is done single-threaded in candidate
			// order, which keeps the result deterministic and last-writer-wins intact. Class gates are
			// hoisted here since they depend only on the policy, not the package.
			HashSet<string>?[]? filterGates = null;
			if (policy.Filters is { Count: > 0 } policyFilters)
			{
				filterGates = new HashSet<string>?[policyFilters.Count];
				for (int f = 0; f < policyFilters.Count; f++)
				{
					filterGates[f] = FilterClassGate(policyFilters[f], classes);
				}
			}

			var computed = new PackageComputation?[candidates.Count];
			Parallel.For(0, candidates.Count, i =>
			{
				PackageMetadata meta = graph.GetMetadata(candidates[i]);
				computed[i] = ComputeForPackage(policy, filterGates, meta);
			});

			foreach (PackageComputation? result in computed)
			{
				if (result != null)
				{
					MergeComputation(policy, result, generation, builders, tagToPackages);
				}
			}
		}

		private static PackageComputation? ComputeForPackage(
			SelectorPolicy policy,
			HashSet<string>?[]? filterGates,
			PackageMetadata meta)
		{
			// A policy's action is either MoveToPak (a named pak) or MoveOnDemand (on-demand true / installed
			// false); MoveToPak wins when both are authored. Asset-data keeps the on-demand-only opinion.
			BulkDirective directive =
				policy.Actions?.MoveToPak is { Name: { Length: > 0 } pakName } pak ? BulkDirective.Pak(pakName, pak.OnDemand)
				: policy.Actions?.MoveOnDemand is bool moveOnDemand ? BulkDirective.OnDemandOpinion(moveOnDemand)
				: BulkDirective.None;
			bool hasDirective = directive.HasValue;
			bool? assetOnDemand = policy.Actions?.MoveOnDemand;

			bool selected = false;
			BulkDirective wholeBulk = BulkDirective.None;
			bool? assetData = null;
			Dictionary<int, BulkDirective>? payloads = null;

			if (filterGates == null)
			{
				// No filters: the package is captured (so its tier-1 selection is still tagged), but no payload
				// is selected — bulkData and assetData default to false, so nothing moves on demand without a
				// filter that explicitly selects it.
				selected = true;
			}
			else
			{
				IReadOnlyList<SelectorFilter> filters = policy.Filters!;
				for (int f = 0; f < filters.Count; f++)
				{
					SelectorFilter filter = filters[f];
					HashSet<string>? classGate = filterGates[f];
					if (classGate != null && !classGate.Contains(meta.Class))
					{
						continue;
					}

					bool hasTextureCriteria = filter.TextureDimensions != null
						|| filter.TextureQuality != null
						|| (filter.TextureLodGroups is { Count: > 0 });

					// Whole-bulk: BulkData.All with no per-payload narrowing (texture criteria or bulkOptional) —
					// id-stable, all payloads.
					bool hasMeshCriteria = filter.Nanite || filter.MeshLod != null;
					if (filter.BulkData is { All: true } && !hasTextureCriteria && !hasMeshCriteria && !filter.BulkOptional)
					{
						selected = true;
						if (hasDirective) { wholeBulk = directive; }
					}

					if (filter.AssetData)
					{
						selected = true;
						if (assetOnDemand.HasValue) { assetData = assetOnDemand; }
					}

					// Per-payload narrowing: index range (bulkData object form) AND/OR optional-bulk (.uptnl)
					// AND/OR texture width AND/OR quality level AND/OR LOD group AND/OR nanite AND/OR mesh LOD
					// index — criteria within the filter AND together.
					// A literal bulkData:false (or empty object) is NOT a range — it selects nothing.
					bool bulkRange = filter.BulkData is not null && filter.BulkData.IsRange;
					bool optionalCriteria = filter.BulkOptional;
					bool widthCriteria = filter.TextureDimensions != null;
					bool qualityCriteria = filter.TextureQuality != null;
					bool lodCriteria = filter.TextureLodGroups is { Count: > 0 };
					bool naniteCriteria = filter.Nanite;
					bool meshLodCriteria = filter.MeshLod != null;
					if (bulkRange || optionalCriteria || widthCriteria || qualityCriteria || lodCriteria || naniteCriteria || meshLodCriteria)
					{
						for (int idx = 0; idx < meta.BulkDataPayloadMetaData.Count; idx++)
						{
							BulkDataPayloadMetaData payload = meta.BulkDataPayloadMetaData[idx];
							if (bulkRange && !IndexInRange(idx, filter.BulkData!))
							{
								continue;
							}
							if (optionalCriteria && !payload.IsOptional)
							{
								continue;
							}
							if (widthCriteria && !WidthInRange(payload, filter.TextureDimensions!))
							{
								continue;
							}
							if (qualityCriteria && !QualityInRange(payload, filter.TextureQuality!))
							{
								continue;
							}
							if (lodCriteria && !LodGroupMatches(payload, filter.TextureLodGroups!))
							{
								continue;
							}
							if (naniteCriteria && !IsNanite(payload))
							{
								continue;
							}
							if (meshLodCriteria && !LodIndexInRange(payload, filter.MeshLod!))
							{
								continue;
							}
							selected = true;
							if (hasDirective)
							{
								payloads ??= new Dictionary<int, BulkDirective>();
								payloads[idx] = directive;
							}
						}
					}
				}
			}

			// A named policy always records its selection (to auto-tag it); an unnamed policy needs an
			// explicit tag or an on-demand opinion to be worth recording.
			bool hasAction = (!string.IsNullOrEmpty(policy.Name))
				|| (!string.IsNullOrEmpty(policy.Actions?.TagWith))
				|| wholeBulk.HasValue
				|| assetData.HasValue
				|| (payloads is { Count: > 0 });
			if (!selected || !hasAction)
			{
				return null;
			}

			return new PackageComputation(meta.PackageName, policy.Name ?? string.Empty, wholeBulk, assetData, payloads);
		}

		// Merges one package's parallel-computed result into the shared accumulators. Called single-threaded
		// in candidate order, so the dictionaries need no locking and last-writer-wins per target holds.
		private static void MergeComputation(
			SelectorPolicy policy,
			PackageComputation result,
			int generation,
			Dictionary<string, SelectionBuilder> builders,
			Dictionary<string, SortedSet<string>> tagToPackages)
		{
			SelectionBuilder builder = GetOrAdd(builders, result.PackageName);

			// Every captured package is auto-tagged with the policy's own name;
			if (!string.IsNullOrEmpty(policy.Name))
			{
				builder.Tags.Add(policy.Name);
				GetTagSet(tagToPackages, policy.Name).Add(result.PackageName);
			}
			if (!string.IsNullOrEmpty(policy.Actions?.TagWith))
			{
				builder.Tags.Add(policy.Actions.TagWith);
				GetTagSet(tagToPackages, policy.Actions.TagWith).Add(result.PackageName);
			}

			// Last-writer-wins per target across policies; the generation stamp additionally lets a later
			// whole-bulk opinion win over an earlier per-payload one (and vice versa) when they are resolved.
			// The policy name is stamped alongside each target for per-policy debug attribution.
			if (result.WholeBulk.HasValue)
			{
				builder.WholeBulk = result.WholeBulk;
				builder.WholeBulkGeneration = generation;
				builder.WholeBulkPolicyName = result.PolicyName;
			}
			if (result.AssetData.HasValue)
			{
				builder.AssetData = result.AssetData;
				builder.AssetDataPolicyName = result.PolicyName;
			}
			if (result.Payloads != null)
			{
				foreach (KeyValuePair<int, BulkDirective> kv in result.Payloads)
				{
					builder.Payloads[kv.Key] = (kv.Value, generation, result.PolicyName);
				}
			}
		}

		// -------------------------------------------------------------------------
		//  Path grammar + payload matching
		// -------------------------------------------------------------------------

		/// <summary>
		/// Maps one authored <c>Paths</c> entry to graph nodes:
		/// <list type="bullet">
		/// <item><c>regex:&lt;pattern&gt;</c> → <see cref="PackageGraph.QueryNodesByRegex"/> on the remainder.</item>
		/// <item>ends with <c>...</c> (or <c>/...</c>) → recursive folder query on the stripped prefix.</item>
		/// <item>otherwise → non-recursive folder query (single-segment <c>*</c> wildcards are handled by the query).</item>
		/// </list>
		/// </summary>
		private static IEnumerable<PackageNode> ResolvePath(PackageGraph graph, string pattern, Predicate<PackageMetadata>? extraFilter = null)
		{
			if (string.IsNullOrWhiteSpace(pattern))
			{
				return Array.Empty<PackageNode>();
			}

			if (pattern.StartsWith(SelectorFile.RegexPathPrefix, StringComparison.OrdinalIgnoreCase))
			{
				return graph.QueryNodesByRegex(pattern.Substring(SelectorFile.RegexPathPrefix.Length), extraFilter);
			}

			if (pattern.EndsWith("...", StringComparison.Ordinal))
			{
				string prefix = pattern.Substring(0, pattern.Length - 3).TrimEnd('/');
				return graph.QueryNodesUnderPath(prefix, recursive: true, extraFilter);
			}

			return graph.QueryNodesUnderPath(pattern, recursive: false, extraFilter);
		}

		/// <summary>
		/// The class set a filter applies to, or null for "any package". Explicit <c>Classes</c> expand per
		/// <c>Recursive</c>; a filter with texture criteria and no explicit classes implies the recursive
		/// Texture class gate, and a filter with mesh criteria (nanite / meshLod) implies the recursive
		/// StaticMesh class gate.
		/// </summary>
		private static HashSet<string>? FilterClassGate(SelectorFilter filter, SelectorClassHierarchy classes)
		{
			if (filter.Classes is { Count: > 0 })
			{
				return classes.ExpandClasses(filter.Classes, filter.Recursive);
			}
			bool textureImplied = filter.TextureDimensions != null
				|| filter.TextureQuality != null
				|| (filter.TextureLodGroups is { Count: > 0 });
			if (textureImplied)
			{
				return classes.ExpandClasses(new[] { TextureClassPath }, includeSubclasses: true);
			}
			bool staticMeshImplied = filter.Nanite || filter.MeshLod != null;
			if (staticMeshImplied)
			{
				return classes.ExpandClasses(new[] { StaticMeshClassPath }, includeSubclasses: true);
			}
			return null;
		}

		private static bool IndexInRange(int index, BulkDataSelector selector)
		{
			int min = selector.MinIndex ?? int.MinValue;
			int max = selector.MaxIndex ?? int.MaxValue;
			return index >= min && index <= max;
		}

		private static bool WidthInRange(BulkDataPayloadMetaData payload, TextureDimensions dimensions)
		{
			if (!payload.Tags.TryGetValue(WidthTag, out string? widthText) || !int.TryParse(widthText, out int width))
			{
				return false;
			}
			int min = dimensions.MinWidth ?? int.MinValue;
			int max = dimensions.MaxWidth ?? int.MaxValue;
			return width >= min && width <= max;
		}

		private static bool QualityInRange(BulkDataPayloadMetaData payload, TextureQuality quality)
		{
			if (!payload.Tags.TryGetValue(QualityTag, out string? qualityText) || !int.TryParse(qualityText, out int level))
			{
				return false;
			}

			int min = quality.MinQuality ?? int.MinValue;
			int max = quality.MaxQuality ?? int.MaxValue;

			return level >= min && level <= max;
		}

		private static bool LodGroupMatches(BulkDataPayloadMetaData payload, IReadOnlyList<string> lodGroups)
		{
			if (!payload.Tags.TryGetValue(LodGroupTag, out string? lodGroup))
			{
				return false;
			}
			foreach (string group in lodGroups)
			{
				if (string.Equals(group, lodGroup, StringComparison.OrdinalIgnoreCase))
				{
					return true;
				}
			}
			return false;
		}

		private static bool IsNanite(BulkDataPayloadMetaData payload) =>
			payload.Tags.TryGetValue(NaniteTag, out string? tagValue) && tagValue == "true";

		private static bool LodIndexInRange(BulkDataPayloadMetaData payload, MeshLod meshLod)
		{
			if (!payload.Tags.TryGetValue(LodIdxTag, out string? lodText) || !int.TryParse(lodText, out int lod))
			{
				return false;
			}
			int min = meshLod.MinLod ?? int.MinValue;
			int max = meshLod.MaxLod ?? int.MaxValue;
			return lod >= min && lod <= max;
		}

		// -------------------------------------------------------------------------
		//  Accumulation helpers
		// -------------------------------------------------------------------------

		private static SelectionBuilder GetOrAdd(Dictionary<string, SelectionBuilder> builders, string packageName)
		{
			if (!builders.TryGetValue(packageName, out SelectionBuilder? builder))
			{
				builder = new SelectionBuilder(packageName);
				builders[packageName] = builder;
			}
			return builder;
		}

		private static SortedSet<string> GetTagSet(Dictionary<string, SortedSet<string>> tagToPackages, string tag)
		{
			if (!tagToPackages.TryGetValue(tag, out SortedSet<string>? set))
			{
				set = new SortedSet<string>(StringComparer.Ordinal);
				tagToPackages[tag] = set;
			}
			return set;
		}

		/// <summary>
		/// The engine mount-point set excluded when AllowEnginePaths is false: the <c>Engine</c> content mount
		/// plus every plugin whose .uplugin lives under the engine directory. Mirrors
		/// <see cref="IndividualAssetDownloadGather.GatherProjectMountPoints"/>, but for the engine tree.
		/// </summary>
		private static HashSet<string> GatherEngineMountPoints(PluginHierarchy plugins)
		{
			HashSet<string> result = new(StringComparer.OrdinalIgnoreCase) { "Engine" };
			string engineRoot = Unreal.EngineDirectory.FullName + Path.DirectorySeparatorChar;
			foreach (string pluginName in plugins.AllPluginNames)
			{
				if (plugins.TryGetPluginFile(pluginName, out FileReference? file)
					&& file != null
					&& file.FullName.StartsWith(engineRoot, StringComparison.OrdinalIgnoreCase))
				{
					result.Add(pluginName);
				}
			}
			return result;
		}

		// -------------------------------------------------------------------------
		//  Per-policy debug attribution
		// -------------------------------------------------------------------------

		/// <summary>
		/// Attributes each finally-owned target (whole-bulk / per-payload / asset-data) back to the policy
		/// whose opinion last won it, giving each policy the set of packages it ultimately captured and an
		/// estimate of the owned bytes. A package split across policies is counted under each. Always logs a
		/// one-line summary per policy; the full package lists ride on the returned captures for the debug dump.
		/// </summary>
		private static IReadOnlyList<PolicyCapture> ComputePolicyCaptures(
			PackageGraph graph,
			IReadOnlyList<string> policyOrder,
			Dictionary<string, SelectionBuilder> builders,
			ILogger logger)
		{
			var packages = new Dictionary<string, SortedSet<string>>(StringComparer.OrdinalIgnoreCase);
			var bytes = new Dictionary<string, long>(StringComparer.OrdinalIgnoreCase);
			foreach (string name in policyOrder)
			{
				packages[name] = new SortedSet<string>(StringComparer.Ordinal);
				bytes[name] = 0;
			}

			void Attribute(string? policyName, string packageName, long size)
			{
				if (string.IsNullOrEmpty(policyName))
				{
					return;
				}
				if (!packages.TryGetValue(policyName, out SortedSet<string>? set))
				{
					set = new SortedSet<string>(StringComparer.Ordinal);
					packages[policyName] = set;
					bytes[policyName] = 0;
				}
				set.Add(packageName);
				bytes[policyName] += size;
			}

			foreach (SelectionBuilder b in builders.Values)
			{
				if (!graph.TryGetNode(b.PackageName, out PackageNode node))
				{
					continue;
				}
				PackageMetadata meta = graph.GetMetadata(node);

				// Bulk axis: each payload's bytes go to its effective owner — the per-payload opinion wins when
				// its generation is not older than the whole-bulk opinion, otherwise whole-bulk owns it.
				IReadOnlyList<BulkDataPayloadMetaData> payloadMeta = meta.BulkDataPayloadMetaData;
				if (payloadMeta.Count > 0 && (b.WholeBulk.HasValue || b.Payloads.Count > 0))
				{
					for (int idx = 0; idx < payloadMeta.Count; idx++)
					{
						if (b.Payloads.TryGetValue(idx, out (BulkDirective Directive, int Generation, string PolicyName) p)
							&& p.Generation >= b.WholeBulkGeneration)
						{
							Attribute(p.PolicyName, b.PackageName, payloadMeta[idx].Size);
						}
						else if (b.WholeBulk.HasValue)
						{
							Attribute(b.WholeBulkPolicyName, b.PackageName, payloadMeta[idx].Size);
						}
					}
				}
				else if (b.WholeBulk.HasValue)
				{
					// No per-payload metadata to size against: attribute the whole bulk-file total instead.
					long bulkBytes = 0;
					foreach (PackageFileInfo file in meta.BulkDataFiles)
					{
						bulkBytes += file.Size;
					}
					Attribute(b.WholeBulkPolicyName, b.PackageName, bulkBytes);
				}

				// Asset-data axis (the package/export-bundle files).
				if (b.AssetData.HasValue)
				{
					long pkgBytes = 0;
					foreach (PackageFileInfo file in meta.PackageFiles)
					{
						pkgBytes += file.Size;
					}
					Attribute(b.AssetDataPolicyName, b.PackageName, pkgBytes);
				}
			}

			// Authored order first; any names only seen via attribution (e.g. cross-file) appended after.
			var orderedNames = new List<string>(policyOrder);
			var seen = new HashSet<string>(policyOrder, StringComparer.OrdinalIgnoreCase);
			foreach (string name in packages.Keys)
			{
				if (seen.Add(name))
				{
					orderedNames.Add(name);
				}
			}

			var captures = new List<PolicyCapture>(orderedNames.Count);
			foreach (string name in orderedNames)
			{
				SortedSet<string> set = packages.TryGetValue(name, out SortedSet<string>? s) ? s : new SortedSet<string>(StringComparer.Ordinal);
				long total = bytes.TryGetValue(name, out long t) ? t : 0;
				logger.LogInformation(
					"SelectorFileUtils: policy '{Policy}' captured {Count} package(s), ~{Bytes} byte(s).",
					name, set.Count, total);
				captures.Add(new PolicyCapture(name, set.Count, total, set.ToArray()));
			}
			return captures;
		}

		/// <summary>Writes the per-policy capture lists to <paramref name="path"/> as JSON (debug mode).</summary>
		public static void WritePolicyCaptureReport(SelectorResolution resolution, FileReference path, ILogger logger)
		{
			try
			{
				DirectoryReference.CreateDirectory(path.Directory);
				string json = JsonSerializer.Serialize(resolution.PolicyCaptures, new JsonSerializerOptions { WriteIndented = true });
				FileReference.WriteAllText(path, json);
				logger.LogInformation(
					"SelectorFileUtils: wrote policy capture report → {Path} ({Count} policies).", path, resolution.PolicyCaptures.Count);
			}
			catch (Exception ex) when (ex is IOException or NotSupportedException)
			{
				logger.LogWarning("SelectorFileUtils: failed to write policy capture report '{Path}': {Message}", path, ex.Message);
			}
		}

		/// <summary>Mutable accumulator for one package's cross-policy resolution.</summary>
		private sealed class SelectionBuilder
		{
			public SelectionBuilder(string packageName) { PackageName = packageName; }

			public string PackageName { get; }
			public HashSet<string> Tags { get; } = new(StringComparer.Ordinal);
			public BulkDirective WholeBulk { get; set; }
			// Authored-order stamp of the policy that last set WholeBulk; -1 = never set. Ordered against
			// each payload's stamp at resolve time.
			public int WholeBulkGeneration { get; set; } = -1;
			public string? WholeBulkPolicyName { get; set; }
			public bool? AssetData { get; set; }
			public string? AssetDataPolicyName { get; set; }
			public Dictionary<int, (BulkDirective Directive, int Generation, string PolicyName)> Payloads { get; } = new();
		}

		/// <summary>
		/// Immutable per-package result of the parallel <see cref="ComputeForPackage"/> pass, merged into the
		/// shared accumulators single-threaded by <see cref="MergeComputation"/>.
		/// </summary>
		private sealed class PackageComputation
		{
			public PackageComputation(string packageName, string policyName, BulkDirective wholeBulk, bool? assetData, Dictionary<int, BulkDirective>? payloads)
			{
				PackageName = packageName;
				PolicyName = policyName;
				WholeBulk = wholeBulk;
				AssetData = assetData;
				Payloads = payloads;
			}

			public string PackageName { get; }
			public string PolicyName { get; }
			public BulkDirective WholeBulk { get; }
			public bool? AssetData { get; }
			public Dictionary<int, BulkDirective>? Payloads { get; }
		}
	}

	/// <summary>
	/// The resolved output of one policy pass through the resolve function: tag membership plus the
	/// per-package on-demand resolution consumed downstream by the chunk assigner.
	/// </summary>
	public sealed class SelectorResolution
	{
		/// <summary>The empty resolution (nothing configured / nothing selected).</summary>
		public static readonly SelectorResolution Empty = new SelectorResolution(
			new Dictionary<string, IReadOnlyList<string>>(StringComparer.OrdinalIgnoreCase),
			new Dictionary<string, PackageSelection>(StringComparer.OrdinalIgnoreCase));

		private readonly Dictionary<string, PackageSelection> _selections;

		internal SelectorResolution(
			IReadOnlyDictionary<string, IReadOnlyList<string>> tagSets,
			Dictionary<string, PackageSelection> selections,
			IReadOnlyList<PolicyCapture>? policyCaptures = null)
		{
			TagSets = tagSets;
			_selections = selections;
			PolicyCaptures = policyCaptures ?? Array.Empty<PolicyCapture>();
		}

		/// <summary>Tag name → the package names carrying it (sorted, deduped, union across policies).</summary>
		public IReadOnlyDictionary<string, IReadOnlyList<string>> TagSets { get; }

		/// <summary>Per-policy debug attribution: which packages each policy ultimately captured, and estimated owned bytes.</summary>
		public IReadOnlyList<PolicyCapture> PolicyCaptures { get; }

		/// <summary>Look up a package's selection by name.</summary>
		public bool TryGetSelection(string packageName, out PackageSelection selection) =>
			_selections.TryGetValue(packageName, out selection!);

		/// <summary>All packages the selector touched (tagged and/or given an on-demand opinion).</summary>
		public IReadOnlyCollection<PackageSelection> Selections => _selections.Values;

		public bool IsEmpty => _selections.Count == 0 && TagSets.Count == 0;
	}

	/// <summary>
	/// Debug attribution for one policy: the packages it ultimately captured (as the last-winning owner of at
	/// least one of their targets) and an estimate of the bulk/asset bytes it owns.
	/// </summary>
	public sealed class PolicyCapture
	{
		internal PolicyCapture(string name, int packageCount, long estimatedBytes, IReadOnlyList<string> packages)
		{
			Name = name;
			PackageCount = packageCount;
			EstimatedBytes = estimatedBytes;
			Packages = packages;
		}

		public string Name { get; }
		public int PackageCount { get; }
		public long EstimatedBytes { get; }
		public IReadOnlyList<string> Packages { get; }
	}

	/// <summary>The container action the selector resolves for one bulk payload.</summary>
	public enum EBulkPayloadAction
	{
		/// <summary>No selector opinion — the assigner falls back to its IAD/package routing.</summary>
		None,
		/// <summary>Move the payload to the chunk's on-demand container.</summary>
		MoveToOnDemand,
		/// <summary>Move the payload (optional .uptnl only) to the chunk's optional pak.</summary>
		MoveToOptional,
		/// <summary>Move the payload to the named pak in <see cref="BulkPayloadAssignment.PakChunkPostFix"/>.</summary>
		MoveToPak,
	}

	/// <summary>A resolved bulk-payload assignment: the action and, for MoveToPak, its target pak name.</summary>
	public readonly struct BulkPayloadAssignment
	{
		internal BulkPayloadAssignment(EBulkPayloadAction action, string? pakChunkName = null, bool pakOnDemand = false)
		{
			Action = action;
			PakChunkPostFix = pakChunkName;
			PakOnDemand = pakOnDemand;
		}

		public EBulkPayloadAction Action { get; }

		/// <summary>The target pak name postfix — non-null only when <see cref="Action"/> is MoveToPak.</summary>
		public string? PakChunkPostFix { get; }

		/// <summary>Whether the MoveToPak target pak is on-demand. Meaningful only when <see cref="Action"/> is MoveToPak.</summary>
		public bool PakOnDemand { get; }

		public static readonly BulkPayloadAssignment None = new BulkPayloadAssignment(EBulkPayloadAction.None);
	}

	/// <summary>
	/// A resolved directive stamped per payload (or whole-bulk): either an on-demand opinion (move
	/// on-demand = true / force-not-on-demand = false) or a target pak name. The two are mutually
	/// exclusive; <see cref="HasValue"/> is false when neither is set (no opinion).
	/// </summary>
	internal readonly struct BulkDirective
	{
		private BulkDirective(bool? onDemand, string? pakNamePostfix, bool pakOnDemand)
		{
			OnDemand = onDemand;
			PakNamePostfix = pakNamePostfix;
			PakOnDemand = pakOnDemand;
		}

		public bool? OnDemand { get; }
		public string? PakNamePostfix { get; }
		/// <summary>On-demand flag for the target pak — meaningful only when <see cref="PakName"/> is set.</summary>
		public bool PakOnDemand { get; }
		public bool HasValue => OnDemand.HasValue || PakNamePostfix != null;

		public static BulkDirective OnDemandOpinion(bool value) => new BulkDirective(value, null, false);
		public static BulkDirective Pak(string namePostfix, bool onDemand) => new BulkDirective(null, namePostfix, onDemand);
		public static readonly BulkDirective None = default;
	}

	/// <summary>One package's resolved selection: its tags and its per-payload bulk directive.</summary>
	public sealed class PackageSelection
	{
		private readonly Dictionary<int, (BulkDirective Directive, int Generation)> _payloads;
		private readonly BulkDirective _wholeBulk;
		private readonly int _wholeBulkGeneration;
		private readonly Dictionary<int, bool?> _effectivePayloadsOnDemand;

		internal PackageSelection(
			string packageName,
			IReadOnlyList<string> tags,
			BulkDirective wholeBulk,
			int wholeBulkGeneration,
			bool? assetDataOnDemand,
			Dictionary<int, (BulkDirective Directive, int Generation)> payloads)
		{
			PackageName = packageName;
			Tags = tags;
			_wholeBulk = wholeBulk;
			_wholeBulkGeneration = wholeBulkGeneration;
			AssetDataOnDemand = assetDataOnDemand;
			_payloads = payloads;

			// On-demand-only view (parity/debug): a MoveToPak payload reads as null (no on-demand opinion).
			_effectivePayloadsOnDemand = new Dictionary<int, bool?>(payloads.Count);
			foreach (KeyValuePair<int, (BulkDirective Directive, int Generation)> kv in payloads)
			{
				BulkDirective effective = kv.Value.Generation >= _wholeBulkGeneration ? kv.Value.Directive : _wholeBulk;
				_effectivePayloadsOnDemand[kv.Key] = effective.OnDemand;
			}
		}

		public string PackageName { get; }

		public IReadOnlyList<string> Tags { get; }

		/// <summary>Whole-bulk on-demand opinion (null when unset or when the whole-bulk rule targets a pak).</summary>
		public bool? WholeBulkOnDemand => _wholeBulk.OnDemand;

		/// <summary>Set when an asset-data rule applied to this package.</summary>
		public bool? AssetDataOnDemand { get; }

		/// <summary>Per-payload-index on-demand opinions (on-demand dimension only), resolved by authored order.</summary>
		public IReadOnlyDictionary<int, bool?> BulkPayloadOnDemand => _effectivePayloadsOnDemand;

		/// <summary>
		/// The container action for one bulk payload, resolved against the whole-bulk rule by authored order
		/// (a later per-payload rule wins the tie, being more specific). MoveToOptional is returned only for
		/// optional (.uptnl) payloads; a force-not-on-demand opinion on a non-optional payload yields None so
		/// the assigner installs it. None also means the selector had no opinion.
		/// </summary>
		public BulkPayloadAssignment ResolveBulkPayloadAssignment(int payloadIndex, BulkDataPayloadMetaData payload)
		{
			BulkDirective d = _payloads.TryGetValue(payloadIndex, out (BulkDirective Directive, int Generation) entry)
				&& entry.Generation >= _wholeBulkGeneration
					? entry.Directive
					: _wholeBulk;

			if (d.PakNamePostfix != null)
			{
				return new BulkPayloadAssignment(EBulkPayloadAction.MoveToPak, d.PakNamePostfix, d.PakOnDemand);
			}
			if (d.OnDemand == true)
			{
				return new BulkPayloadAssignment(EBulkPayloadAction.MoveToOnDemand);
			}
			if (d.OnDemand == false)
			{
				return payload.IsOptional
					? new BulkPayloadAssignment(EBulkPayloadAction.MoveToOptional)
					: BulkPayloadAssignment.None;
			}
			return BulkPayloadAssignment.None;
		}

		/// <summary>
		/// The resolved on-demand opinion (on-demand dimension only) for one bulk payload — null when the
		/// selector had no opinion or the resolved directive is a MoveToPak. A convenience/parity view over
		/// <see cref="ResolveBulkPayloadAssignment"/> that does not need the payload metadata.
		/// </summary>
		public bool? ResolveBulkPayloadOnDemand(int payloadIndex) =>
			_payloads.TryGetValue(payloadIndex, out (BulkDirective Directive, int Generation) entry) && entry.Generation >= _wholeBulkGeneration
				? entry.Directive.OnDemand
				: _wholeBulk.OnDemand;
	}
}
