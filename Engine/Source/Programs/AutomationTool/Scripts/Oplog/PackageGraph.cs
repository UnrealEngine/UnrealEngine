// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Threading.Tasks;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>
	/// Opaque handle to a node in a <see cref="PackageGraph"/>.
	/// The internal representation (index) is an implementation detail that can change.
	/// Instances are only obtained via <see cref="PackageGraph"/> lookup methods.
	/// </summary>
	public readonly struct PackageNode : IEquatable<PackageNode>
	{
		/// <summary>Internal index into the graph's data arrays. Not part of the public contract.</summary>
		public readonly int Index;

		/// <summary>The graph this node belongs to. Prevents cross-graph comparisons.</summary>
		internal readonly PackageGraph Graph;

		internal PackageNode(PackageGraph graph, int index)
		{
			Graph = graph;
			Index = index;
		}

		public bool Equals(PackageNode other) => Graph == other.Graph && Index == other.Index;
		public override bool Equals(object? obj) => obj is PackageNode other && Equals(other);
		public override int GetHashCode() => HashCode.Combine(Graph, Index);

		public static bool operator ==(PackageNode left, PackageNode right) => left.Equals(right);
		public static bool operator !=(PackageNode left, PackageNode right) => !left.Equals(right);
	}

	/// <summary>Identifies which oplog array a <see cref="PackageFileInfo"/> was read from.</summary>
	public enum EPackageFileType
	{
		PackageData,   // from the packagedata array (e.g. .uasset)
		Bulk,          // from bulkdata array, type = "Standard" (e.g. .ubulk)
		BulkOptional,  // from bulkdata array, type = "Optional" (e.g. .uptnl)
	}

	/// <summary>Metadata for a single physical file associated with a cooked package.</summary>
	public readonly record struct PackageFileInfo(
		string Id,
		long Size,
		string Filename,
		EPackageFileType FileType
	);

	/// <summary>
	/// Metadata for a package node in the package graph.
	/// All fields reflect what was stored in the oplog at cook time.
	/// Fields marked "cook TODO" default to safe values until the cook step is updated to write them.
	/// </summary>
	public sealed class PackageMetadata
	{
		/// <summary>Lowercase package name (e.g. "/game/foo/bar").</summary>
		public string PackageName { get; }

		/// <summary>FPackageId value — 64-bit hash of the package name.</summary>
		public ulong PackageId { get; }

		/// <summary>EPackageStoreEntryFlags bits (HasPackageData, AutoOptional, etc.).</summary>
		public uint Flags { get; }

		/// <summary>
		/// Whether this package is a startup package that must live in chunk 0.
		/// Defaults to false until the cook step writes this field.
		/// </summary>
		public bool IsStartupPackage { get; }

		/// <summary>Full class path (e.g. "/Script/Engine.World"). Empty if unknown.</summary>
		public string Class { get; }

		/// <summary>True if the asset's class derives from UPrimaryDataAsset.</summary>
		public bool IsPrimaryAsset { get; }

		/// <summary>Files from the oplog packagedata array for this package (e.g. .uasset).</summary>
		public IReadOnlyList<PackageFileInfo> PackageFiles { get; }

		/// <summary>Files from the oplog bulkdata array for this package (e.g. .ubulk, .uptnl).</summary>
		public IReadOnlyList<PackageFileInfo> BulkDataFiles { get; }

		internal PackageMetadata(
			string packageName,
			ulong packageId,
			uint flags,
			bool isStartupPackage,
			string className = "",
			bool isPrimaryAsset = false,
			IReadOnlyList<PackageFileInfo>? packageFiles = null,
			IReadOnlyList<PackageFileInfo>? bulkDataFiles = null)
		{
			PackageName = packageName;
			PackageId = packageId;
			Flags = flags;
			IsStartupPackage = isStartupPackage;
			Class = className;
			IsPrimaryAsset = isPrimaryAsset;
			PackageFiles = packageFiles ?? [];
			BulkDataFiles = bulkDataFiles ?? [];
		}
	}

	/// <summary>
	/// Compact internal storage for the package graph.
	/// All arrays are indexed by the node's integer index.
	/// This class is an implementation detail — callers use <see cref="PackageGraph"/>.
	/// </summary>
	internal sealed class PackageGraphData
	{
		internal int NodeCount;

		// Per-node metadata — single array; adding fields to PackageMetadata does not require
		// changing this class.
		internal PackageMetadata[] Metadata;

		// Edge arrays: each element is an array of node indices
		internal int[][] HardDeps;   // importedpackageids resolved to indices
		internal int[][] SoftDeps;   // OptionalSegmentImportedPackageIds resolved to indices
		internal int[][] HardRefs;   // reverse of HardDeps (who imports this package)
		internal int[][] SoftRefs;   // reverse of SoftDeps

		// Lookup tables
		internal Dictionary<ulong, int>  IndexById;
		internal Dictionary<string, int> IndexByName;  // key is lowercase package name

		internal PackageGraphData(int capacity)
		{
			NodeCount   = 0;
			Metadata    = new PackageMetadata[capacity];
			HardDeps    = new int[capacity][];
			SoftDeps    = new int[capacity][];
			HardRefs    = new int[capacity][];
			SoftRefs    = new int[capacity][];
			IndexById   = new Dictionary<ulong, int>(capacity);
			IndexByName = new Dictionary<string, int>(capacity, StringComparer.OrdinalIgnoreCase);
		}
	}

	/// <summary>
	/// Immutable directed graph of cooked packages, built from the Zen store oplog.
	/// <para>
	/// Nodes are <see cref="PackageNode"/> handles (opaque). Use <see cref="TryGetNode"/> to obtain
	/// a handle by package name or ID, then traverse edges with <see cref="GetDependencies"/> /
	/// <see cref="GetReferencers"/> and read metadata with <see cref="GetMetadata"/>.
	/// </para>
	/// <para>
	/// The internal storage format is an implementation detail and may change.
	/// </para>
	/// </summary>
	public sealed class PackageGraph
	{
		private readonly PackageGraphData _data;

		internal PackageGraph(PackageGraphData data)
		{
			_data = data;
		}

		/// <summary>Total number of package nodes in the graph.</summary>
		public int NodeCount => _data.NodeCount;

		/// <summary>Enumerate all nodes in the graph.</summary>
		public IEnumerable<PackageNode> AllNodes
		{
			get
			{
				for (int i = 0; i < _data.NodeCount; i++)
				{
					yield return new PackageNode(this, i);
				}
			}
		}

		// ---- Lookup ----

		/// <summary>Look up a node by lowercase package name (e.g. "/game/foo/bar").</summary>
		public bool TryGetNode(string packageName, out PackageNode node)
		{
			if (_data.IndexByName.TryGetValue(packageName, out int idx))
			{
				node = new PackageNode(this, idx);
				return true;
			}
			node = default;
			return false;
		}

		/// <summary>Look up a node by FPackageId (64-bit value).</summary>
		public bool TryGetNode(ulong packageId, out PackageNode node)
		{
			if (_data.IndexById.TryGetValue(packageId, out int idx))
			{
				node = new PackageNode(this, idx);
				return true;
			}
			node = default;
			return false;
		}

		// ---- Traversal ----

		/// <summary>Returns the hard dependencies (imported packages) of the given node.</summary>
		public IReadOnlyList<PackageNode> GetDependencies(PackageNode node)
		{
			ValidateNode(node);
			return ToNodeList(_data.HardDeps[node.Index]);
		}

		/// <summary>Returns the soft dependencies (soft package references) of the given node.</summary>
		public IReadOnlyList<PackageNode> GetSoftDependencies(PackageNode node)
		{
			ValidateNode(node);
			return ToNodeList(_data.SoftDeps[node.Index]);
		}

		/// <summary>Returns all packages that hard-import the given node.</summary>
		public IReadOnlyList<PackageNode> GetReferencers(PackageNode node)
		{
			ValidateNode(node);
			return ToNodeList(_data.HardRefs[node.Index]);
		}

		/// <summary>Returns all packages that soft-reference the given node.</summary>
		public IReadOnlyList<PackageNode> GetSoftReferencers(PackageNode node)
		{
			ValidateNode(node);
			return ToNodeList(_data.SoftRefs[node.Index]);
		}

		// ---- Metadata ----

		/// <summary>Returns the metadata for the given node.</summary>
		public PackageMetadata GetMetadata(PackageNode node)
		{
			ValidateNode(node);
			return _data.Metadata[node.Index];
		}

		// ---- Metadata queries ----

		/// <summary>
		/// Filters all nodes by the given metadata predicate.
		/// <example>
		/// <code>
		/// // All primary assets of class "Texture2d"
		/// var nodes = graph.QueryNodes(m => m.IsPrimaryAsset &amp;&amp; m.ClassType == "Texture2d");
		/// </code>
		/// </example>
		/// </summary>
		public IEnumerable<PackageNode> QueryNodes(Predicate<PackageMetadata> predicate)
		{
			var Results = new ConcurrentBag<PackageNode>();
			Parallel.For(0, _data.NodeCount, Idx =>
			{
				if (predicate(_data.Metadata[Idx]))
				{
					Results.Add(new PackageNode(this, Idx));
				}
			});
			return Results;
		}

		/// <summary>Returns all startup packages (IsStartupPackage == true).</summary>
		public IEnumerable<PackageNode> GetStartupPackages()
		{
			var Results = new ConcurrentBag<PackageNode>();
			Parallel.For(0, _data.NodeCount, Idx =>
			{
				if (_data.Metadata[Idx].IsStartupPackage)
				{
					Results.Add(new PackageNode(this, Idx));
				}
			});
			return Results;
		}

		// ---- Internal helpers ----

		private void ValidateNode(PackageNode node)
		{
			if (node.Graph != this)
			{
				throw new ArgumentException("PackageNode does not belong to this graph.", nameof(node));
			}
		}

		private PackageNode[] ToNodeList(int[] indices)
		{
			if (indices == null || indices.Length == 0)
			{
				return Array.Empty<PackageNode>();
			}

			var result = new PackageNode[indices.Length];
			for (int i = 0; i < indices.Length; i++)
			{
				result[i] = new PackageNode(this, indices[i]);
			}
			return result;
		}
	}
#nullable enable
}
