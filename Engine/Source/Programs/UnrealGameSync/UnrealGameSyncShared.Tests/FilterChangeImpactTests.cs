// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using EpicGames.Core;
using Xunit;

namespace UnrealGameSync.Tests
{
	/// <summary>
	/// FilterChangeImpact groups the files a sync filter change removes by plugin or project and sizes them on disk.
	/// These tests build a throwaway workspace tree so the grouping rules are exercised against real directories.
	/// </summary>
	public sealed class FilterChangeImpactTests : IDisposable
	{
		readonly string _root;

		public FilterChangeImpactTests()
		{
			_root = Path.Combine(Path.GetTempPath(), "ugs_impact_" + Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(_root);
		}

		public void Dispose()
		{
			try
			{
				Directory.Delete(_root, true);
			}
			catch (IOException)
			{
			}
		}

		void Put(string relativePath, int bytes)
		{
			string full = Local(relativePath);
			Directory.CreateDirectory(Path.GetDirectoryName(full)!);
			File.WriteAllBytes(full, new byte[bytes]);
		}

		string Local(string relativePath) => Path.Combine(_root, relativePath.Replace('/', Path.DirectorySeparatorChar));

		(string DepotFile, string LocalPath) Removal(string relativePath) => ("//Depot/" + relativePath, Local(relativePath));

		FilterChangeImpact Measure(params string[] relativePaths)
		{
			List<(string DepotFile, string LocalPath)> removals = relativePaths.Select(Removal).ToList();
			return FilterChangeImpact.Measure(removals, new DirectoryReference(_root));
		}

		[Fact]
		public void GroupsAtNearestPluginOrProjectMarker()
		{
			Put("FortniteGame/Plugins/GameFeatures/PlugA/PlugA.uplugin", 10);
			Put("FortniteGame/Plugins/GameFeatures/PlugA/Content/x.uasset", 1000);
			Put("FortniteGame/Plugins/GameFeatures/PlugA/Content/Deep/y.uasset", 2000);
			Put("FortniteGame/Plugins/GameFeatures/PlugA/Content/Deep/Deeper/z.umap", 3000);
			Put("FortniteGame/Plugins/GameFeatures/Grp/PlugB/PlugB.uplugin", 10);
			Put("FortniteGame/Plugins/GameFeatures/Grp/PlugB/Content/b.uasset", 500);
			Put("FortniteGame/FortniteGame.uproject", 10);
			Put("FortniteGame/Content/Maps/m.umap", 4096);
			Put("Samples/Showcases/City/Content/c.uasset", 64);

			FilterChangeImpact impact = Measure(
				"FortniteGame/Plugins/GameFeatures/PlugA/Content/x.uasset",
				"FortniteGame/Plugins/GameFeatures/PlugA/Content/Deep/y.uasset",
				"FortniteGame/Plugins/GameFeatures/PlugA/Content/Deep/Deeper/z.umap",
				"FortniteGame/Plugins/GameFeatures/Grp/PlugB/Content/b.uasset",
				"FortniteGame/Content/Maps/m.umap",
				"Samples/Showcases/City/Content/c.uasset",
				"FortniteGame/Plugins/GameFeatures/PlugA/Content/missing.uasset");

			Assert.Equal(7, impact.RemoveFileCount);
			Assert.Equal(1000 + 2000 + 3000 + 500 + 4096 + 64, impact.RemoveBytes);
			Assert.Equal(1, impact.RemoveMissingOnDisk);

			Dictionary<string, FilterChangeImpactGroup> byName = impact.Groups.ToDictionary(g => g.Name, StringComparer.OrdinalIgnoreCase);
			Assert.Equal(4, impact.Groups.Count);
			Assert.Contains("FortniteGame/Plugins/GameFeatures/PlugA", byName.Keys);
			Assert.Contains("FortniteGame/Plugins/GameFeatures/Grp/PlugB", byName.Keys); // nested plugin groups at its own .uplugin, not the group folder
			Assert.Contains("FortniteGame", byName.Keys); // project content groups at the .uproject
			Assert.Contains("Samples/Showcases/City", byName.Keys); // no marker anywhere: first three components

			FilterChangeImpactGroup plugA = byName["FortniteGame/Plugins/GameFeatures/PlugA"];
			Assert.Equal(4, plugA.DepotPaths.Count); // the missing file still counts as a removal
			Assert.Equal(6000, plugA.Bytes);
			Assert.Equal("FortniteGame/Plugins/GameFeatures/PlugA", impact.Groups[0].Name); // largest first
			Assert.Equal(7, impact.Groups.Sum(g => g.DepotPaths.Count));
		}

		[Fact]
		public void ContentOwnerIsTheGroupWhenThePluginDirectoryIsGone()
		{
			// The plugin directory is already gone from disk and only the project marker above it exists.
			// The walk must stop at the directory that owns "Content" instead of attributing the files to the project.
			Put("FortniteGame/FortniteGame.uproject", 10);

			FilterChangeImpact impact = Measure(
				"FortniteGame/Plugins/GameFeatures/Gone/Content/a.uasset",
				"FortniteGame/Plugins/GameFeatures/Gone/Content/Sub/b.uasset");

			Assert.Equal(2, impact.RemoveMissingOnDisk);
			Assert.Single(impact.Groups);
			Assert.Equal("FortniteGame/Plugins/GameFeatures/Gone", impact.Groups[0].Name);
		}

		[Fact]
		public void CacheOfOneTreeDoesNotLeakIntoASibling()
		{
			// No Content component and no marker: both trees fall through to the three-component fallback,
			// whose walk climbs through the shared ancestors Samples/Showcases and Samples.
			// Caching those with the first group would give the second tree the first group's name.
			// The walks run one after the other on a shared cache, the order Measure cannot guarantee under Parallel.ForEach.
			Put("Samples/Showcases/City/Maps/c.umap", 64);
			Put("Samples/Showcases/Town/Maps/t.umap", 32);
			string rootPrefix = _root.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
			ConcurrentDictionary<string, string> cache = new ConcurrentDictionary<string, string>();

			Assert.Equal("Samples/Showcases/City", FilterChangeImpact.FindGroupName(Path.GetDirectoryName(Local("Samples/Showcases/City/Maps/c.umap"))!, rootPrefix, cache));
			Assert.Equal("Samples/Showcases/Town", FilterChangeImpact.FindGroupName(Path.GetDirectoryName(Local("Samples/Showcases/Town/Maps/t.umap"))!, rootPrefix, cache));
		}

		[Fact]
		public void EmptyRemovalSetMeasuresNothing()
		{
			FilterChangeImpact impact = FilterChangeImpact.Measure(Array.Empty<(string, string)>(), new DirectoryReference(_root));
			Assert.Equal(0, impact.RemoveFileCount);
			Assert.Equal(0, impact.RemoveBytes);
			Assert.Empty(impact.Groups);
		}
	}
}
