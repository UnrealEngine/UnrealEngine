// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.Loader;
using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase.PluginAssemblies;

namespace EpicGames.Build.Tests.PluginAssemblies;

[TestClass]
public sealed class PluginAssemblyGraphTests
{
	[TestInitialize]
	public void CreateScratchDirectory()
	{
		_scratchDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"PluginAssemblyGraphTests-{Guid.NewGuid():N}"));
		DirectoryReference.CreateDirectory(_scratchDir);
	}

	[TestCleanup]
	public void DeleteScratchDirectory()
	{
		try
		{
			DirectoryReference.Delete(_scratchDir, true);
		}
		catch (IOException)
		{
			// A leaked temp directory is not worth failing a test over.
		}
	}

	[TestMethod]
	public void NoConflictWhenEveryModuleAgrees()
	{
		FileReference first = WritePluginAssembly("First", [Package("Shared", "1.0.0", "1.0.0.0")]);
		FileReference second = WritePluginAssembly("Second", [Package("Shared", "1.0.0", "1.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([first, second]);

		Assert.IsEmpty(graph.Conflicts);
		Assert.IsEmpty(graph.PrivateAssemblies);
		Assert.IsFalse(graph.HasFindings);
		Assert.IsTrue(graph.SharedAssemblies.ContainsKey("Shared"));
	}

	[TestMethod]
	public void DifferentAssemblyVersionsConflict()
	{
		FileReference first = WritePluginAssembly("First", [Package("Divergent", "3.3.0", "3.3.0.0")]);
		FileReference second = WritePluginAssembly("Second", [Package("Divergent", "4.0.1", "4.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([first, second]);

		Assert.HasCount(1, graph.Conflicts);
		AssemblyConflict conflict = graph.Conflicts[0];
		Assert.AreEqual("Divergent", conflict.SimpleName);
		CollectionAssert.AreEquivalent(
			new[] { new Version(3, 3, 0, 0), new Version(4, 0, 0, 0) },
			conflict.Sources.Select(x => x.AssemblyVersion).ToArray());
	}

	[TestMethod]
	public void MostCommonBuildIsShared()
	{
		// Sharing the build most plugin assemblies use loads the fewest assemblies twice. Only the plugin assembly
		// on the other build loads it privately, and since that resolves the conflict, it is not a finding.
		FileReference first = WritePluginAssembly("First", [Package("Divergent", "1.0.0", s_oneBuildVersion.ToString())]);
		FileReference second = WritePluginAssembly("Second", [Package("Divergent", "2.0.0", s_anotherBuildVersion.ToString())]);
		FileReference third = WritePluginAssembly("Third", [Package("Divergent", "2.0.0", s_anotherBuildVersion.ToString())]);
		PlaceCopy(first, "Divergent", s_oneBuild);
		FileReference secondCopy = PlaceCopy(second, "Divergent", s_anotherBuild);
		FileReference thirdCopy = PlaceCopy(third, "Divergent", s_anotherBuild);

		PluginAssemblyGraph graph = AnalyseCopyLocal([first, second, third]);

		AssemblySource shared = graph.Conflicts.Single().Sources[0];
		CollectionAssert.AreEqual(new[] { second, third }, shared.PluginAssemblies.ToArray());
		CollectionAssert.Contains(new[] { secondCopy, thirdCopy }, graph.SharedAssemblies["Divergent"]);
		CollectionAssert.AreEqual(new[] { first }, graph.PrivateAssemblies.Keys.ToArray());
		Assert.Contains("Divergent", graph.PrivateAssemblies[first]);
		Assert.IsFalse(graph.HasFindings);
		Assert.IsFalse(graph.LogFindings(NullLogger.Instance, asErrors: true));
	}

	[TestMethod]
	public void DifferentBuildsOfTheMostCommonVersionAreToldApart()
	{
		// Some packages keep one assembly version across a whole major release line, so the plugin assemblies on
		// the most common assembly version can still carry different builds. Only one of those can be shared, and
		// Fourth, on the other, loads its own.
		FileReference first = WritePluginAssembly("First", [Package("Pinned", "12.0.3", "12.0.0.0")]);
		FileReference second = WritePluginAssembly("Second", [Package("Pinned", "13.0.4", "13.0.0.0")]);
		FileReference third = WritePluginAssembly("Third", [Package("Pinned", "13.0.4", "13.0.0.0")]);
		FileReference fourth = WritePluginAssembly("Fourth", [Package("Pinned", "13.0.3", "13.0.0.0")]);
		PlaceCopy(first, "Pinned", s_anotherBuild);
		FileReference secondCopy = PlaceCopy(second, "Pinned", s_oneBuild);
		FileReference thirdCopy = PlaceCopy(third, "Pinned", s_oneBuild);
		PlaceCopy(fourth, "Pinned", s_anotherBuild);

		PluginAssemblyGraph graph = AnalyseCopyLocal([first, second, third, fourth]);

		AssemblyConflict conflict = graph.Conflicts.Single();
		Assert.HasCount(3, conflict.Sources);
		CollectionAssert.AreEqual(new[] { second, third }, conflict.Sources[0].PluginAssemblies.ToArray());
		CollectionAssert.AreEquivalent(new[] { first, fourth }, graph.PrivateAssemblies.Keys.ToArray());
		CollectionAssert.Contains(new[] { secondCopy, thirdCopy }, graph.SharedAssemblies["Pinned"]);
	}

	[TestMethod]
	public void TieBetweenBuildsGoesToTheHigherAssemblyVersion()
	{
		FileReference older = WritePluginAssembly("Older", [Package("Divergent", "3.3.0", "3.3.0.0")]);
		FileReference newer = WritePluginAssembly("Newer", [Package("Divergent", "4.0.1", "4.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([older, newer]);
		PluginAssemblyGraph reversed = Analyse([newer, older]);

		Assert.AreEqual(new Version(4, 0, 0, 0), graph.Conflicts.Single().Sources[0].AssemblyVersion);
		Assert.AreEqual(new Version(4, 0, 0, 0), reversed.Conflicts.Single().Sources[0].AssemblyVersion);
		CollectionAssert.AreEqual(new[] { older }, graph.PrivateAssemblies.Keys.ToArray());
	}

	[TestMethod]
	public void PluginAssemblyIsNeverPrivateToItself()
	{
		// First's own entry depends on Divergent, of which it uses the build that is not shared, so the upward
		// walk reaches it, but a plugin assembly is not something it loads privately.
		FileReference first = WritePluginAssembly("First", [Package("Divergent", "3.3.0", "3.3.0.0")]);
		FileReference second = WritePluginAssembly("Second", [Package("Divergent", "4.0.1", "4.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([first, second]);

		Assert.DoesNotContain("First", graph.PrivateAssemblies[first]);
	}

	[TestMethod]
	public void DifferentBuildsWithOneAssemblyVersionConflict()
	{
		// Some packages keep one assembly version across a whole major release line, so plugin assemblies on
		// different package versions agree on the assembly version while carrying different code. With one
		// plugin assembly on each, the higher package version is shared.
		FileReference first = WritePluginAssembly("First", [Package("Pinned", "3.7.500", "3.3.0.0")]);
		FileReference second = WritePluginAssembly("Second", [Package("Pinned", "3.7.600", "3.3.0.0")]);
		PlaceCopy(first, "Pinned", s_oneBuild);
		PlaceCopy(second, "Pinned", s_anotherBuild);

		PluginAssemblyGraph graph = AnalyseCopyLocal([first, second]);

		Assert.HasCount(1, graph.Conflicts);
		CollectionAssert.AreEqual(
			new[] { "3.7.600", "3.7.500" },
			graph.Conflicts[0].Sources.Select(x => x.LibraryVersion).ToArray(),
			"each build should name the package version it came from");
		CollectionAssert.AreEqual(new[] { first }, graph.PrivateAssemblies.Keys.ToArray());
		Assert.Contains("Pinned", graph.PrivateAssemblies[first]);
	}

	[TestMethod]
	public void SameBuildFromDifferentPackageVersionsDoesNotConflict()
	{
		// A package release can leave an assembly untouched, for instance when only a dependency or a native
		// asset changed. The package versions differ but the file is the same build, so there is nothing to
		// isolate.
		FileReference first = WritePluginAssembly("First", [Package("Steady", "4.0.1", "4.0.0.0")]);
		FileReference second = WritePluginAssembly("Second", [Package("Steady", "4.0.18", "4.0.0.0")]);
		PlaceCopy(first, "Steady", s_oneBuild);
		PlaceCopy(second, "Steady", s_oneBuild);

		PluginAssemblyGraph graph = AnalyseCopyLocal([first, second]);

		Assert.IsEmpty(graph.Conflicts);
		Assert.IsTrue(graph.SharedAssemblies.ContainsKey("Steady"));
	}

	[TestMethod]
	public void DifferentBuildsOfOneProjectVersionConflict()
	{
		// Every project in the tree is stamped with the same assembly version, so two plugin assemblies copying
		// different builds of the same project agree on the version and are only told apart by the files.
		FileReference first = WritePluginAssembly("First", [Project("Internal")]);
		FileReference second = WritePluginAssembly("Second", [Project("Internal")]);
		FileReference third = WritePluginAssembly("Third", [Project("Internal")]);
		FileReference firstCopy = PlaceCopy(first, "Internal", s_oneBuild);
		PlaceCopy(second, "Internal", s_anotherBuild);
		FileReference thirdCopy = PlaceCopy(third, "Internal", s_oneBuild);

		PluginAssemblyGraph graph = AnalyseCopyLocal([first, second, third]);

		Assert.HasCount(1, graph.Conflicts);
		Assert.AreEqual("Internal", graph.Conflicts[0].SimpleName);
		Assert.HasCount(2, graph.Conflicts[0].Sources);
		CollectionAssert.Contains(new[] { firstCopy, thirdCopy }, graph.SharedAssemblies["Internal"]);
		CollectionAssert.AreEqual(new[] { second }, graph.PrivateAssemblies.Keys.ToArray());
		Assert.Contains("Internal", graph.PrivateAssemblies[second]);
	}

	[TestMethod]
	public void CopiesOfOneBuildDoNotConflict()
	{
		FileReference first = WritePluginAssembly("First", [Project("Internal")]);
		FileReference second = WritePluginAssembly("Second", [Project("Internal")]);
		PlaceCopy(first, "Internal", s_oneBuild);
		PlaceCopy(second, "Internal", s_oneBuild);

		PluginAssemblyGraph graph = AnalyseCopyLocal([first, second]);

		Assert.IsEmpty(graph.Conflicts);
		CollectionAssert.AreEqual(new[] { "Internal" }, graph.DuplicatedFiles.ToArray());
	}

	[TestMethod]
	public void UnreadableDependencyIsAFinding()
	{
		// Each plugin assembly resolves a file that is not there. That would fail when loaded, so it is
		// reported, naming the plugin assembly that needs it. It is no evidence of a different build, so it
		// is not also reported as a conflict.
		FileReference first = WritePluginAssembly("First", [Project("Internal")]);
		FileReference second = WritePluginAssembly("Second", [Project("Internal")]);

		PluginAssemblyGraph graph = AnalyseCopyLocal([first, second]);

		Assert.IsEmpty(graph.Conflicts);
		Assert.HasCount(2, graph.UnreadableDependencies);
		StringAssert.StartsWith(graph.UnreadableDependencies[0], "First resolves Internal to ", StringComparison.Ordinal);
		StringAssert.EndsWith(graph.UnreadableDependencies[0], "which does not exist", StringComparison.Ordinal);
		Assert.IsTrue(graph.HasFindings);
	}

	[TestMethod]
	public void BuildConflictInAProjectIsClosedUpwardThroughProjectReferences()
	{
		// Every plugin assembly references Consumer, a project that references Internal, and Second carries a
		// different build of Internal from the others. Second cannot share Consumer, which would bind the shared
		// build of Internal, but the others can.
		FileReference first = WritePluginAssembly("First",
			[Project("Internal"), Project("Consumer", dependencies: ["Internal"])]);
		FileReference second = WritePluginAssembly("Second",
			[Project("Internal"), Project("Consumer", dependencies: ["Internal"])]);
		FileReference third = WritePluginAssembly("Third",
			[Project("Internal"), Project("Consumer", dependencies: ["Internal"])]);
		PlaceCopy(first, "Internal", s_oneBuild);
		PlaceCopy(second, "Internal", s_anotherBuild);
		PlaceCopy(third, "Internal", s_oneBuild);
		PlaceCopy(first, "Consumer", s_oneBuild);
		PlaceCopy(second, "Consumer", s_oneBuild);
		PlaceCopy(third, "Consumer", s_oneBuild);

		PluginAssemblyGraph graph = AnalyseCopyLocal([first, second, third]);

		Assert.HasCount(1, graph.Conflicts, "only Internal should be reported as a conflict");
		CollectionAssert.AreEqual(new[] { second }, graph.PrivateAssemblies.Keys.ToArray());
		Assert.Contains("Consumer", graph.PrivateAssemblies[second], "Consumer must be private by closure");
		Assert.IsTrue(graph.SharedAssemblies.ContainsKey("Consumer"));
	}

	[TestMethod]
	public void ConflictIsClosedUpwardThroughReferences()
	{
		// Wrapper does not itself conflict, but it references Divergent, so First, on the build of Divergent that
		// is not shared, cannot share Wrapper either: the shared Wrapper binds the shared Divergent.
		FileReference first = WritePluginAssembly("First",
			[Package("Divergent", "3.3.0", "3.3.0.0"), Package("Wrapper", "1.0.0", "1.0.0.0", dependencies: ["Divergent"])]);
		FileReference second = WritePluginAssembly("Second",
			[Package("Divergent", "4.0.1", "4.0.0.0"), Package("Wrapper", "1.0.0", "1.0.0.0", dependencies: ["Divergent"])]);

		PluginAssemblyGraph graph = Analyse([first, second]);

		Assert.HasCount(1, graph.Conflicts, "only Divergent should be reported as a conflict");
		Assert.Contains("Wrapper", graph.PrivateAssemblies[first], "Wrapper must be private by closure");
		Assert.IsFalse(graph.PrivateAssemblies.ContainsKey(second));
		Assert.IsTrue(graph.SharedAssemblies.ContainsKey("Wrapper"));
	}

	[TestMethod]
	public void AssemblyBuiltOnlyForARuntimeIsShared()
	{
		FileReference first = WritePluginAssembly("First", [RuntimeSpecificPackage("PerRuntime", "1.0.0", "1.0.0.0", s_thisRuntime)]);
		FileReference second = WritePluginAssembly("Second", [RuntimeSpecificPackage("PerRuntime", "1.0.0", "1.0.0.0", s_thisRuntime)]);

		PluginAssemblyGraph graph = Analyse([first, second]);

		Assert.IsEmpty(graph.Conflicts);
		Assert.IsTrue(graph.SharedAssemblies.ContainsKey("PerRuntime"));
	}

	[TestMethod]
	public void AssemblyBuiltOnlyForAnotherRuntimeIsIgnored()
	{
		FileReference plugin = WritePluginAssembly("Plugin", [RuntimeSpecificPackage("ElsewhereOnly", "1.0.0", "1.0.0.0", s_otherRuntime)]);

		// Nothing resolves, as nothing would for an assembly built for another runtime.
		PluginAssemblyGraph graph = PluginAssemblyGraph.Create([plugin], null, [], [], (_, _) => null);

		Assert.IsEmpty(graph.UnresolvedDependencies);
		Assert.IsFalse(graph.SharedAssemblies.ContainsKey("ElsewhereOnly"));
	}

	[TestMethod]
	public void RuntimeSpecificBuildIsComparedRatherThanTheRuntimeAgnosticOne()
	{
		// First's package has a build for this runtime at the version Second uses, which the runtime loads instead of
		// the runtime-agnostic one.
		FileReference first = WritePluginAssembly("First", [PackageWithRuntimeSpecificBuild("Divergent", "1.0.0", "1.0.0.0", s_thisRuntime, "2.0.0.0")]);
		FileReference second = WritePluginAssembly("Second", [Package("Divergent", "2.0.0", "2.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([first, second]);

		Assert.IsEmpty(graph.Conflicts);
		Assert.IsEmpty(graph.PrivateAssemblies);
	}

	[TestMethod]
	public void RuntimeSpecificBuildIsTheOneTheRuntimeChooses()
	{
		// Each runtime's build of Divergent has its own version, and Second uses the version of the build the runtime's
		// own resolver chooses for First, so the two only agree if the analysis chooses the same build. Removing each
		// choice in turn compares the whole order in which this machine falls back through runtimes.
		string[] runtimeIdentifiers = ["win-x64", "win-arm64", "win", "osx-x64", "osx-arm64", "osx", "linux-x64", "linux-arm64",
			"linux-musl-x64", "linux-musl-arm64", "linux-musl", "linux", "unix-x64", "unix-arm64", "unix", "any"];
		List<string> remaining = [.. runtimeIdentifiers];
		while (true)
		{
			FileReference first = WriteRuntimeSpecificPluginAssembly("First", runtimeIdentifiers, remaining);
			string? resolved = new AssemblyDependencyResolver(first.FullName).ResolveAssemblyToPath(new AssemblyName("Divergent"));
			string? chosen = remaining.FirstOrDefault(x => resolved?.Contains(
				$"{Path.DirectorySeparatorChar}runtimes{Path.DirectorySeparatorChar}{x}{Path.DirectorySeparatorChar}", StringComparison.OrdinalIgnoreCase) == true);
			string chosenVersion = chosen == null ? RuntimeAgnosticVersion : RuntimeSpecificVersion(runtimeIdentifiers, chosen);
			FileReference second = WritePluginAssembly("Second", [Package("Divergent", "1.0.0", chosenVersion)]);

			PluginAssemblyGraph graph = Analyse([first, second]);

			Assert.IsEmpty(graph.Conflicts, $"the runtime chose the build for {chosen ?? "any runtime"}");
			if (chosen == null)
			{
				break;
			}
			remaining.Remove(chosen);
		}
	}

	[TestMethod]
	public void ConflictIsClosedUpwardThroughAssembliesBuiltOnlyForARuntime()
	{
		// As in ConflictIsClosedUpwardThroughReferences, but Wrapper is only built for a particular runtime.
		FileReference first = WritePluginAssembly("First",
			[Package("Divergent", "3.3.0", "3.3.0.0"), RuntimeSpecificPackage("Wrapper", "1.0.0", "1.0.0.0", s_thisRuntime, dependencies: ["Divergent"])]);
		FileReference second = WritePluginAssembly("Second",
			[Package("Divergent", "4.0.1", "4.0.0.0"), RuntimeSpecificPackage("Wrapper", "1.0.0", "1.0.0.0", s_thisRuntime, dependencies: ["Divergent"])]);

		PluginAssemblyGraph graph = Analyse([first, second]);

		Assert.Contains("Wrapper", graph.PrivateAssemblies[first], "Wrapper must be private by closure");
		Assert.IsTrue(graph.SharedAssemblies.ContainsKey("Wrapper"));
	}

	[TestMethod]
	public void NameOnlyLoadedPrivatelyIsNotShared()
	{
		// Only First uses Wrapper, and it loads it privately, so nothing would load it from the shared entry.
		FileReference first = WritePluginAssembly("First",
			[Package("Divergent", "3.3.0", "3.3.0.0"), Package("Wrapper", "1.0.0", "1.0.0.0", dependencies: ["Divergent"])]);
		FileReference second = WritePluginAssembly("Second", [Package("Divergent", "4.0.1", "4.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([first, second]);

		Assert.Contains("Wrapper", graph.PrivateAssemblies[first]);
		Assert.IsFalse(graph.SharedAssemblies.ContainsKey("Wrapper"));
		Assert.IsTrue(graph.SharedAssemblies.ContainsKey("Divergent"));
	}

	[TestMethod]
	public void PluginAssemblyLoadedPrivatelyByAnotherIsAFinding()
	{
		// Third references First, which depends on Divergent, and Third is on the build of Divergent that is not
		// shared, so it would load First privately as well as First being loaded in its own right. Every file is
		// real, so that nothing else is a finding.
		FileReference first = WritePluginAssembly("First", [Package("Divergent", "2.0.0", s_anotherBuildVersion.ToString())]);
		FileReference second = WritePluginAssembly("Second", [Package("Divergent", "2.0.0", s_anotherBuildVersion.ToString())]);
		FileReference third = WritePluginAssembly("Third",
			[Package("Divergent", "1.0.0", s_oneBuildVersion.ToString()), Project("First", dependencies: ["Divergent"])]);
		PlaceCopy(first, "First", s_oneBuild);
		PlaceCopy(third, "First", s_oneBuild);
		PlaceCopy(first, "Divergent", s_anotherBuild);
		PlaceCopy(second, "Divergent", s_anotherBuild);
		PlaceCopy(third, "Divergent", s_oneBuild);

		PluginAssemblyGraph graph = AnalyseCopyLocal([first, second, third]);

		CollectionAssert.AreEqual(new[] { "First would also be loaded privately by Third, which uses a build of Divergent other than the shared one" },
			graph.DuplicatedPluginAssemblies.ToArray());
		Assert.IsEmpty(graph.UnfixableConflicts);
		Assert.IsEmpty(graph.UnanalysableAssemblies);
		Assert.IsEmpty(graph.UnreadableDependencies);
		Assert.IsEmpty(graph.UnresolvedDependencies);
		Assert.IsTrue(graph.HasFindings);
	}

	[TestMethod]
	public void PluginAssemblyCopiedInAnotherBuildIsAFinding()
	{
		// Fourth carries a different build of First from First's own file, which the others copy, so it would load
		// that build privately.
		FileReference first = WritePluginAssembly("First", []);
		FileReference second = WritePluginAssembly("Second", [Project("First")]);
		FileReference third = WritePluginAssembly("Third", [Project("First")]);
		FileReference fourth = WritePluginAssembly("Fourth", [Project("First")]);
		PlaceCopy(first, "First", s_oneBuild);
		PlaceCopy(second, "First", s_oneBuild);
		PlaceCopy(third, "First", s_oneBuild);
		PlaceCopy(fourth, "First", s_anotherBuild);

		PluginAssemblyGraph graph = AnalyseCopyLocal([first, second, third, fourth]);

		CollectionAssert.AreEqual(new[] { "First would also be loaded privately by Fourth, which uses a build of First other than the shared one" },
			graph.DuplicatedPluginAssemblies.ToArray());
		Assert.IsTrue(graph.HasFindings);
	}

	[TestMethod]
	public void PluginAssemblyCopiedByMostOthersInAnotherBuildIsAFinding()
	{
		// First is loaded from its own file whatever the others copy, so its build is the one shared, however many
		// of them carry another. The copies are recorded by file, with a library version First's own entry does not
		// have.
		FileReference first = WritePluginAssembly("First", []);
		FileReference second = WritePluginAssembly("Second", [Reference("First", "6.0.0.0")]);
		FileReference third = WritePluginAssembly("Third", [Reference("First", "6.0.0.0")]);
		PlaceCopy(first, "First", s_oneBuild);
		PlaceCopy(second, "First", s_anotherBuild);
		PlaceCopy(third, "First", s_anotherBuild);

		PluginAssemblyGraph graph = AnalyseCopyLocal([first, second, third]);

		CollectionAssert.AreEqual(new[]
			{
				"First would also be loaded privately by Second, which uses a build of First other than the shared one",
				"First would also be loaded privately by Third, which uses a build of First other than the shared one",
			},
			graph.DuplicatedPluginAssemblies.ToArray());
		AssemblySource shared = graph.Conflicts.Single().Sources[0];
		CollectionAssert.AreEqual(new[] { first }, shared.PluginAssemblies.ToArray());
		Assert.AreEqual("First", shared.LibraryName);
		Assert.AreEqual("1.0.0", shared.LibraryVersion, "the shared build is described by First's own entry, not the copies'");
		Assert.AreEqual(first, graph.SharedAssemblies["First"], "First's own file is loaded in its own right, so it stays shared");
	}

	[TestMethod]
	public void PluginAssemblyIsSharedFromItsOwnFile()
	{
		// The copies are the same build and have shorter paths, but First's own file is the one loaded anyway.
		FileReference first = WritePluginAssembly("First", []);
		FileReference b = WritePluginAssembly("B", [Project("First")]);
		FileReference c = WritePluginAssembly("C", [Project("First")]);
		PlaceCopy(first, "First", s_oneBuild);
		PlaceCopy(b, "First", s_oneBuild);
		PlaceCopy(c, "First", s_oneBuild);

		PluginAssemblyGraph graph = AnalyseCopyLocal([first, b, c]);

		Assert.IsEmpty(graph.Conflicts);
		Assert.AreEqual(first, graph.SharedAssemblies["First"]);
		CollectionAssert.AreEqual(new[] { "First" }, graph.DuplicatedFiles.ToArray());
	}

	[TestMethod]
	public void AssemblyUnrelatedToTheConflictStaysShared()
	{
		FileReference first = WritePluginAssembly("First",
			[Package("Divergent", "3.3.0", "3.3.0.0"), Package("Unrelated", "2.0.0", "2.0.0.0")]);
		FileReference second = WritePluginAssembly("Second",
			[Package("Divergent", "4.0.1", "4.0.0.0"), Package("Unrelated", "2.0.0", "2.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([first, second]);

		Assert.IsTrue(graph.SharedAssemblies.ContainsKey("Unrelated"));
		Assert.DoesNotContain("Unrelated", graph.PrivateAssemblies[first]);
	}

	[TestMethod]
	public void ConflictReachableFromTheHostIsUnfixable()
	{
		// The host has already bound its version before any plugin assembly loads, so no isolation of plugin
		// assemblies can help. This has to be a hard error rather than a conflict to be worked around.
		FileReference host = WritePluginAssembly("Host", [Package("Divergent", "3.3.0", "3.3.0.0")]);
		FileReference first = WritePluginAssembly("First", [Package("Divergent", "3.3.0", "3.3.0.0")]);
		FileReference second = WritePluginAssembly("Second", [Package("Divergent", "4.0.1", "4.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([first, second], host);

		CollectionAssert.AreEqual(new[] { "Divergent" }, graph.UnfixableConflicts.ToArray());
		Assert.IsTrue(graph.HasFindings);
		Assert.IsTrue(graph.LogFindings(NullLogger.Instance, asErrors: true),
			"an unfixable conflict must be reported as a finding");

		// The host's copy comes first, then only the plugin assembly that differs from it.
		AssemblyConflict conflict = graph.Conflicts.Single(x => x.SimpleName == "Divergent");
		CollectionAssert.AreEqual(new[] { host, second }, conflict.Sources.Select(x => x.PluginAssemblies.Single()).ToArray());
	}

	[TestMethod]
	public void PluginAssembliesAgreeingOnAVersionOtherThanTheHostsAreUnfixable()
	{
		// Nothing disagrees among the plugin assemblies, so only comparing against the host finds this.
		FileReference host = WritePluginAssembly("Host", [Package("Divergent", "3.3.0", "3.3.0.0")]);
		FileReference first = WritePluginAssembly("First", [Package("Divergent", "4.0.1", "4.0.0.0")]);
		FileReference second = WritePluginAssembly("Second", [Package("Divergent", "4.0.1", "4.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([first, second], host);

		CollectionAssert.AreEqual(new[] { "Divergent" }, graph.UnfixableConflicts.ToArray());
		Assert.IsTrue(graph.HasFindings);
		Assert.IsTrue(graph.LogFindings(NullLogger.Instance, asErrors: true),
			"an unfixable conflict must be reported as a finding");
	}

	[TestMethod]
	public void NewerPackageWithTheHostsAssemblyVersionIsUnfixable()
	{
		// The reference binds, since the assembly versions agree, but to the host's older code.
		FileReference host = WritePluginAssembly("Host", [Package("Pinned", "3.7.500", "3.3.0.0")]);
		FileReference plugin = WritePluginAssembly("Plugin", [Package("Pinned", "3.7.600", "3.3.0.0")]);

		PluginAssemblyGraph graph = Analyse([plugin], host);

		CollectionAssert.AreEqual(new[] { "Pinned" }, graph.UnfixableConflicts.ToArray());
	}

	[TestMethod]
	public void LibraryVersionsOfDifferentKindsAreNotCompared()
	{
		// The host's project library carries the project's own version, 1.0.0, and the plugin assembly's raw
		// reference carries the assembly version. Comparing those would call every raw reference different.
		FileReference host = WritePluginAssembly("Host", [Project("Internal")]);
		FileReference plugin = WritePluginAssembly("Plugin", [Reference("Internal", "6.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([plugin], host);

		Assert.IsEmpty(graph.UnfixableConflicts);
		Assert.IsTrue(graph.SharedAssemblies.ContainsKey("Internal"));
	}

	[TestMethod]
	public void PackageVersionsDifferingOnlyInTrailingZeroesAreEqual()
	{
		FileReference host = WritePluginAssembly("Host", [Package("Steady", "2.4.1", "2.4.1.0")]);
		FileReference plugin = WritePluginAssembly("Plugin", [Package("Steady", "2.4.1.0", "2.4.1.0")]);

		PluginAssemblyGraph graph = Analyse([plugin], host);

		Assert.IsEmpty(graph.UnfixableConflicts);
	}

	[TestMethod]
	public void OlderVersionThanTheHostIsUnfixable()
	{
		// The reference binds to the host's newer copy, so nothing fails at load, but the plugin assembly then
		// runs against a version it was not built against, and it cannot load its own copy privately because
		// the host's has to stay shared.
		FileReference host = WritePluginAssembly("Host", [Package("Divergent", "4.0.1", "4.0.0.0")]);
		FileReference first = WritePluginAssembly("First", [Package("Divergent", "3.3.0", "3.3.0.0")]);
		FileReference second = WritePluginAssembly("Second", [Package("Divergent", "4.0.1", "4.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([first, second], host);

		CollectionAssert.AreEqual(new[] { "Divergent" }, graph.UnfixableConflicts.ToArray());
		AssemblyConflict conflict = graph.Conflicts.Single(x => x.SimpleName == "Divergent");
		CollectionAssert.AreEqual(new[] { host, first }, conflict.Sources.Select(x => x.PluginAssemblies.Single()).ToArray(),
			"only the plugin assembly that differs from the host should be named");
	}

	[TestMethod]
	public void OlderPackageWithTheHostsAssemblyVersionIsUnfixable()
	{
		FileReference host = WritePluginAssembly("Host", [Package("Pinned", "3.7.600", "3.3.0.0")]);
		FileReference plugin = WritePluginAssembly("Plugin", [Package("Pinned", "3.7.500", "3.3.0.0")]);

		PluginAssemblyGraph graph = Analyse([plugin], host);

		CollectionAssert.AreEqual(new[] { "Pinned" }, graph.UnfixableConflicts.ToArray());
	}

	[TestMethod]
	public void PrereleaseOfTheHostsPackageVersionIsUnfixable()
	{
		// 1.0.0-beta is a different release from 1.0.0, even though the numeric parts agree.
		FileReference host = WritePluginAssembly("Host", [Package("Steady", "1.0.0", "1.0.0.0")]);
		FileReference plugin = WritePluginAssembly("Plugin", [Package("Steady", "1.0.0-beta", "1.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([plugin], host);

		CollectionAssert.AreEqual(new[] { "Steady" }, graph.UnfixableConflicts.ToArray());
	}

	[TestMethod]
	public void AllowedHostConflictIsNotAFinding()
	{
		FileReference host = WritePluginAssembly("Host", [Package("Divergent", "4.0.1", "4.0.0.0")]);
		FileReference plugin = WritePluginAssembly("Plugin", [Package("Divergent", "3.3.0", "3.3.0.0")]);

		PluginAssemblyGraph graph = PluginAssemblyGraph.Create([plugin], host, [],
			[new AllowedHostConflict("Divergent", new Version(3, 3, 0, 0), "3.3.0")], (_, _) => null);

		Assert.IsEmpty(graph.UnfixableConflicts);
		CollectionAssert.AreEqual(new[] { "Divergent" }, graph.AllowedConflicts.ToArray());
		Assert.AreEqual("Divergent", graph.Conflicts.Single().SimpleName);
		Assert.IsEmpty(graph.UnmatchedAllowedHostConflicts);
		Assert.IsFalse(graph.HasFindings);
		Assert.IsFalse(graph.LogFindings(NullLogger.Instance, asErrors: true));
	}

	[TestMethod]
	public void OtherPackageWithAnAllowedAssemblyVersionIsUnfixable()
	{
		// Second's package keeps the allowed assembly version but carries different code, which the entry does not
		// allow, so the conflict still fails even though First's side of it is allowed.
		FileReference host = WritePluginAssembly("Host", [Package("Divergent", "4.0.1", "4.0.0.0")]);
		FileReference first = WritePluginAssembly("First", [Package("Divergent", "3.3.0", "3.3.0.0")]);
		FileReference second = WritePluginAssembly("Second", [Package("Divergent", "3.3.1", "3.3.0.0")]);

		PluginAssemblyGraph graph = PluginAssemblyGraph.Create([first, second], host, [],
			[new AllowedHostConflict("Divergent", new Version(3, 3, 0, 0), "3.3.0")], (_, _) => null);

		CollectionAssert.AreEqual(new[] { "Divergent" }, graph.UnfixableConflicts.ToArray());
		Assert.IsEmpty(graph.AllowedConflicts);
		Assert.IsEmpty(graph.UnmatchedAllowedHostConflicts);
		Assert.IsTrue(graph.HasFindings);
	}

	[TestMethod]
	public void UnmatchedAllowedHostConflictIsReportedButNotAFinding()
	{
		AllowedHostConflict allowed = new("Divergent", new Version(3, 3, 0, 0), "3.3.0");
		FileReference host = WritePluginAssembly("Host", [Package("Divergent", "4.0.1", "4.0.0.0")]);
		FileReference plugin = WritePluginAssembly("Plugin", []);

		PluginAssemblyGraph graph = PluginAssemblyGraph.Create([plugin], host, [], [allowed], (_, _) => null);

		CollectionAssert.AreEqual(new[] { allowed }, graph.UnmatchedAllowedHostConflicts.ToArray());
		Assert.IsFalse(graph.HasFindings);
	}

	[TestMethod]
	public void UnmatchedAllowedHostConflictIsOnlyWarnedAboutWhenChecking()
	{
		// Outside a check, the plugin assemblies that need the entry may just not be among those analysed.
		AllowedHostConflict allowed = new("Divergent", new Version(3, 3, 0, 0), "3.3.0");
		FileReference host = WritePluginAssembly("Host", [Package("Divergent", "4.0.1", "4.0.0.0")]);
		FileReference plugin = WritePluginAssembly("Plugin", []);
		PluginAssemblyGraph graph = PluginAssemblyGraph.Create([plugin], host, [], [allowed], (_, _) => null);
		CapturingLogger running = new();
		CapturingLogger checking = new();

		graph.LogFindings(running, asErrors: false);
		graph.LogFindings(checking, asErrors: true);

		Assert.IsFalse(running.Entries.Any(x => x.Level > LogLevel.Debug), "nothing should be logged above debug verbosity outside a check");
		CollectionAssert.Contains(running.Entries.Where(x => x.Level == LogLevel.Debug).Select(x => x.Message).ToArray(), allowed.Describe());
		CollectionAssert.Contains(checking.Entries.Where(x => x.Level == LogLevel.Warning).Select(x => x.Message).ToArray(), allowed.Describe());
	}

	[TestMethod]
	public void AllowedHostConflictForAPlatformNameNothingUsesIsUnmatched()
	{
		// The platform's names count whether or not a plugin assembly uses them, so an entry outlasting every use
		// of its name is still reported.
		AllowedHostConflict allowed = new("InBox", new Version(3, 3, 0, 0), "3.3.0");
		FileReference platform = PlacePlatformCopy("InBox");
		FileReference plugin = WritePluginAssembly("Plugin", []);

		PluginAssemblyGraph graph = PluginAssemblyGraph.Create([plugin], null, [platform], [allowed], (_, _) => null);

		CollectionAssert.AreEqual(new[] { allowed }, graph.UnmatchedAllowedHostConflicts.ToArray());
	}

	[TestMethod]
	public void AllowedHostConflictForANameNothingSuppliesIsNotUnmatched()
	{
		// As on macOS for a name only the Windows Desktop framework supplies: the plugin assemblies' version conflicts
		// with nothing here, which says nothing about whether the entry is still needed elsewhere.
		AllowedHostConflict allowed = new("Divergent", new Version(3, 3, 0, 0), "3.3.0");
		FileReference host = WritePluginAssembly("Host", []);
		FileReference plugin = WritePluginAssembly("Plugin", [Package("Divergent", "3.3.0", "3.3.0.0")]);

		PluginAssemblyGraph graph = PluginAssemblyGraph.Create([plugin], host, [], [allowed],
			(resolving, simpleName) => FileReference.Combine(resolving.Directory, $"{simpleName}.dll"));

		Assert.IsEmpty(graph.UnmatchedAllowedHostConflicts);
		Assert.IsEmpty(graph.Conflicts);
		Assert.IsFalse(graph.HasFindings);
	}

	[TestMethod]
	public void HostSuppliedAssemblyIsSharedFromTheHostsCopy()
	{
		// The plugin assembly declares a dependency the host also has, at the same version. It is shared like
		// any other name, but from the host's copy, since that is the one already bound.
		FileReference host = WritePluginAssembly("Host", [Package("HostOwned", "1.0.0", "1.0.0.0")]);
		FileReference plugin = WritePluginAssembly("Plugin", [Package("HostOwned", "1.0.0", "1.0.0.0")]);

		PluginAssemblyGraph graph = PluginAssemblyGraph.Create([plugin], host, [], [],
			(resolving, simpleName) => FileReference.Combine(resolving.Directory, $"{simpleName}.dll"));

		Assert.AreEqual(FileReference.Combine(host.Directory, "HostOwned.dll"), graph.SharedAssemblies["HostOwned"]);
		Assert.IsFalse(graph.LogFindings(NullLogger.Instance, asErrors: true));
	}

	[TestMethod]
	public void CopiesOfOneBuildChooseTheSameFileWhateverTheModuleOrder()
	{
		FileReference first = WritePluginAssembly("First", [Package("Copied", "1.0.0", "1.0.0.0")]);
		FileReference second = WritePluginAssembly("Second", [Package("Copied", "1.0.0", "1.0.0.0")]);
		PlaceCopy(first, "Copied", s_oneBuild);
		PlaceCopy(second, "Copied", s_oneBuild);

		PluginAssemblyGraph graph = AnalyseCopyLocal([first, second]);
		PluginAssemblyGraph reversed = AnalyseCopyLocal([second, first]);

		Assert.AreEqual(graph.SharedAssemblies["Copied"], reversed.SharedAssemblies["Copied"]);
	}

	[TestMethod]
	public void HostDirectoryWinsWhenAnAssemblyResolvesToSeveralFiles()
	{
		// The plugin assembly's copy has the shorter path, so it would win the tie-break if the host's
		// directory were not preferred first.
		FileReference host = WritePluginAssembly("Host", []);
		FileReference pluginAssembly = WritePluginAssembly("M", [Package("Copied", "1.0.0", "1.0.0.0")]);
		FileReference other = WritePluginAssembly("Other", [Package("Copied", "1.0.0", "1.0.0.0")]);
		FileReference inHostDirectory = PlaceCopy(host, "Copied", s_oneBuild);
		PlaceCopy(pluginAssembly, "Copied", s_oneBuild);

		PluginAssemblyGraph graph = PluginAssemblyGraph.Create([pluginAssembly, other], host, [], [],
			(resolving, simpleName) => resolving == other ? inHostDirectory : FileReference.Combine(resolving.Directory, $"{simpleName}.dll"));

		Assert.AreEqual(inHostDirectory, graph.SharedAssemblies["Copied"]);
	}

	[TestMethod]
	public void PluginAssemblyWithoutADependencyFileIsAFinding()
	{
		// Nothing says what it depends on, so it cannot be vouched for. The rest are still analysed.
		FileReference withDeps = WritePluginAssembly("First", [Package("Shared", "1.0.0", "1.0.0.0")]);
		FileReference withoutDeps = FileReference.Combine(_scratchDir, "Absent", "Absent.dll");

		PluginAssemblyGraph graph = Analyse([withDeps, withoutDeps]);

		Assert.HasCount(1, graph.UnanalysableAssemblies);
		StringAssert.Contains(graph.UnanalysableAssemblies[0], "Absent.deps.json", StringComparison.Ordinal);
		Assert.IsTrue(graph.HasFindings);
		Assert.IsTrue(graph.LogFindings(NullLogger.Instance, asErrors: true));
		Assert.IsTrue(graph.SharedAssemblies.ContainsKey("Shared"));
	}

	[TestMethod]
	public void PluginAssemblyWithoutAResolverIsAFinding()
	{
		// The .deps.json is there but the assembly is not, so no resolver can be created for it and none of
		// its paths can be found. Uses the real resolver, since that is what fails.
		FileReference plugin = WritePluginAssembly("Plugin", [Package("Shared", "1.0.0", "1.0.0.0")]);

		PluginAssemblyGraph graph = PluginAssemblyGraph.Create([plugin], null, [], []);

		Assert.HasCount(1, graph.UnanalysableAssemblies);
		StringAssert.Contains(graph.UnanalysableAssemblies[0], "Plugin.dll", StringComparison.Ordinal);
		StringAssert.Contains(graph.UnanalysableAssemblies[0], "resolver", StringComparison.Ordinal);
		Assert.IsTrue(graph.HasFindings);
	}

	[TestMethod]
	public void UnresolvableDependencyIsAFinding()
	{
		// The plugin assembly lists Borrowed but cannot find it, so it only works while some other plugin
		// assembly's output happens to hold it.
		FileReference plugin = WritePluginAssembly("Plugin", [Package("Borrowed", "1.0.0", "1.0.0.0")]);

		PluginAssemblyGraph graph = PluginAssemblyGraph.Create([plugin], null, [], [], (_, _) => null);

		CollectionAssert.AreEqual(new[] { "Plugin depends on Borrowed but cannot resolve it: Plugin -> Borrowed 1.0.0" },
			graph.UnresolvedDependencies.ToArray());
		Assert.IsTrue(graph.HasFindings);
	}

	[TestMethod]
	public void UnresolvableDependencyNamesTheChainThatNeedsIt()
	{
		// Borrowed is only a dependency of Wrapper, so the plugin assembly's project file does not mention it.
		FileReference plugin = WritePluginAssembly("Plugin",
			[Package("Wrapper", "1.0.0", "1.0.0.0", ["Borrowed"]), Package("Borrowed", "1.0.0", "1.0.0.0")], ["Wrapper"]);

		PluginAssemblyGraph graph = PluginAssemblyGraph.Create([plugin], null, [], [], (_, _) => null);

		CollectionAssert.Contains(graph.UnresolvedDependencies.ToArray(), "Plugin depends on Borrowed but cannot resolve it: Plugin -> Wrapper 1.0.0 -> Borrowed 1.0.0");
	}

	[TestMethod]
	public void PlatformSuppliedDependencyNeedNotResolve()
	{
		FileReference platform = PlacePlatformCopy("InBox");
		FileReference plugin = WritePluginAssembly("Plugin", [Package("InBox", "1.0.0", s_anotherBuildVersion.ToString())]);

		PluginAssemblyGraph graph = PluginAssemblyGraph.Create([plugin], null, [platform], [], (_, _) => null);

		Assert.IsEmpty(graph.UnresolvedDependencies);
		Assert.IsFalse(graph.HasFindings);
	}

	[TestMethod]
	public void PlatformSuppliedNameIsSharedFromThePlatformCopy()
	{
		// The platform's copy binds first, so plugin assemblies carrying different builds of the same version,
		// as package copies of a framework assembly do, are not a conflict: neither copy is ever loaded.
		FileReference platform = PlacePlatformCopy("InBox");
		string version = s_anotherBuildVersion.ToString();
		FileReference first = WritePluginAssembly("First", [Package("InBox", "10.0.10", version)]);
		FileReference second = WritePluginAssembly("Second", [Package("InBox", "10.0.12", version)]);
		PlaceCopy(first, "InBox", s_oneBuild);
		PlaceCopy(second, "InBox", s_anotherBuild);

		PluginAssemblyGraph graph = PluginAssemblyGraph.Create([first, second], null, [platform], [],
			(pluginAssembly, simpleName) => FileReference.Combine(pluginAssembly.Directory, $"{simpleName}.dll"));

		Assert.IsEmpty(graph.Conflicts);
		Assert.AreEqual(platform, graph.SharedAssemblies["InBox"]);
		Assert.IsFalse(graph.PrivateAssemblies.ContainsKey(first));
	}

	[TestMethod]
	public void PlatformSuppliedNameWithADifferentVersionIsUnfixable()
	{
		// Isolation cannot help: the platform's copy binds whatever version the plugin assembly was built against.
		FileReference platform = PlacePlatformCopy("InBox");
		FileReference plugin = WritePluginAssembly("Plugin", [Package("InBox", "4.4.1", "4.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([plugin], null, [platform]);

		CollectionAssert.AreEqual(new[] { "InBox" }, graph.UnfixableConflicts.ToArray());
		AssemblySource platformSource = graph.Conflicts.Single().Sources[0];
		Assert.AreEqual(s_anotherBuildVersion, platformSource.AssemblyVersion);
		Assert.AreEqual("Framework", platformSource.LibraryName);
	}

	[TestMethod]
	public void HostSuppliedDependencyNeedNotResolveFromThePluginAssembly()
	{
		// Only the host can resolve it, which is enough: the host's copy is the one that binds.
		FileReference host = WritePluginAssembly("Host", [Package("HostOwned", "1.0.0", "1.0.0.0")]);
		FileReference plugin = WritePluginAssembly("Plugin", [Package("HostOwned", "1.0.0", "1.0.0.0")]);

		PluginAssemblyGraph graph = PluginAssemblyGraph.Create([plugin], host, [], [],
			(resolving, simpleName) => resolving == host ? FileReference.Combine(host.Directory, $"{simpleName}.dll") : null);

		Assert.IsEmpty(graph.UnresolvedDependencies);
		Assert.AreEqual(FileReference.Combine(host.Directory, "HostOwned.dll"), graph.SharedAssemblies["HostOwned"]);
	}

	[TestMethod]
	public void HostWithoutADependencyFileIsAFinding()
	{
		// Without the host's closure there is nothing to compare host-supplied names against.
		FileReference host = FileReference.Combine(_scratchDir, "Host", "Host.dll");
		FileReference plugin = WritePluginAssembly("Plugin", [Package("Shared", "1.0.0", "1.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([plugin], host);

		Assert.HasCount(1, graph.UnanalysableAssemblies);
		StringAssert.Contains(graph.UnanalysableAssemblies[0], "Host.deps.json", StringComparison.Ordinal);
		Assert.IsTrue(graph.HasFindings);
	}

	[TestMethod]
	public void ConflictContradictedByTheFileOnDiskIsReported()
	{
		// A dependency file that was not regenerated still names the reference versions from whenever it was
		// last written, which invents a conflict. Checking the file makes that a fact rather than something to
		// be deduced. The first claim matches its file; the second does not.
		FileReference first = WritePluginAssembly("First", [Package("Divergent", "1.0.0", s_oneBuildVersion.ToString())]);
		FileReference second = WritePluginAssembly("Second", [Package("Divergent", "2.0.0", "1.2.3.4")]);
		PlaceCopy(first, "Divergent", s_oneBuild);
		PlaceCopy(second, "Divergent", s_anotherBuild);

		PluginAssemblyGraph graph = AnalyseCopyLocal([first, second]);

		Assert.HasCount(1, graph.Conflicts);
		Assert.HasCount(1, graph.MisreportedVersions, "only the claim contradicted by its file should be reported");
		Assert.StartsWith("Second ", graph.MisreportedVersions[0], StringComparison.Ordinal);
		Assert.Contains("1.2.3.4", graph.MisreportedVersions[0], StringComparison.Ordinal);
		Assert.Contains(s_anotherBuildVersion.ToString(), graph.MisreportedVersions[0], StringComparison.Ordinal);
	}

	[TestMethod]
	public void ConflictConsistentWithDiskIsNotReportedAsMisreported()
	{
		// The file each plugin assembly resolves really has the version its .deps.json claims, so the
		// conflict is real.
		FileReference first = WritePluginAssembly("First", [Package("Divergent", "1.0.0", s_oneBuildVersion.ToString())]);
		FileReference second = WritePluginAssembly("Second", [Package("Divergent", "2.0.0", s_anotherBuildVersion.ToString())]);
		PlaceCopy(first, "Divergent", s_oneBuild);
		PlaceCopy(second, "Divergent", s_anotherBuild);

		PluginAssemblyGraph graph = AnalyseCopyLocal([first, second]);

		Assert.HasCount(1, graph.Conflicts);
		Assert.IsEmpty(graph.MisreportedVersions);
	}

	[TestMethod]
	public void ConflictNamesTheChainsThatLeadToEachBuild()
	{
		// First only reaches Divergent through Wrapper, so its project file does not mention it. Second's build is
		// shared, being the higher version, so it comes first.
		FileReference first = WritePluginAssembly("First",
			[Package("Wrapper", "1.0.0", "1.0.0.0", ["Divergent"]), Package("Divergent", "1.0.0", "1.0.0.0")], ["Wrapper"]);
		FileReference second = WritePluginAssembly("Second", [Package("Divergent", "2.0.0", "2.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([first, second]);

		CollectionAssert.AreEqual(new[] { "Second -> Divergent 2.0.0", "First -> Wrapper 1.0.0 -> Divergent 1.0.0" },
			graph.Conflicts.Single().DescribeChains().ToArray());
	}

	[TestMethod]
	public void PluginAssembliesAreNamedInFull()
	{
		// Script module names contain dots, and stopping at the first would turn PS5.FlexContent.Automation into PS5,
		// which another module could equally be.
		FileReference first = WritePluginAssembly("Platform.Automation", [Package("Divergent", "1.0.0", "1.0.0.0")]);
		FileReference second = WritePluginAssembly("Platform.Extra.Automation", [Package("Divergent", "2.0.0", "2.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([first, second]);

		string description = graph.Conflicts.Single().Describe();
		StringAssert.Contains(description, "used by Platform.Automation)", StringComparison.Ordinal);
		StringAssert.Contains(description, "used by Platform.Extra.Automation)", StringComparison.Ordinal);
	}

	[TestMethod]
	public void ConflictWithTheHostStartsWithTheHostsChain()
	{
		// The host's copy is the one that binds, so how the host comes to have it matters as much as how the plugin
		// assembly does. It comes first, as the host's version does, even though its name sorts last.
		FileReference host = WritePluginAssembly("TheHost",
			[Package("Wrapper", "1.0.0", "1.0.0.0", ["Pinned"]), Package("Pinned", "3.7.500", "3.3.0.0")], ["Wrapper"]);
		FileReference plugin = WritePluginAssembly("Plugin", [Package("Pinned", "3.7.600", "3.3.0.0")]);

		PluginAssemblyGraph graph = Analyse([plugin], host);

		CollectionAssert.AreEqual(new[] { "TheHost -> Wrapper 1.0.0 -> Pinned 3.7.500", "Plugin -> Pinned 3.7.600" },
			graph.Conflicts.Single().DescribeChains().ToArray());
	}

	[TestMethod]
	public void ConflictIsLoggedAsOneMessageWithItsChains()
	{
		// The chains are detail of the conflict, so structured logging should see one event rather than one per line.
		FileReference first = WritePluginAssembly("First", [Package("Divergent", "1.0.0", "1.0.0.0")]);
		FileReference second = WritePluginAssembly("Second", [Package("Divergent", "2.0.0", "2.0.0.0")]);
		PluginAssemblyGraph graph = Analyse([first, second]);
		CapturingLogger logger = new();

		graph.LogFindings(logger, asErrors: true);

		string message = logger.Entries.Single(x => x.Level == LogLevel.Information && x.Message.StartsWith("Plugin assemblies disagree about Divergent", StringComparison.Ordinal)).Message;
		StringAssert.EndsWith(message, "\n    Second -> Divergent 2.0.0\n    First -> Divergent 1.0.0", StringComparison.Ordinal);
	}

	[TestMethod]
	public void CopiedDependencyIsAttributedToThePluginAssemblyItWasCopiedFrom()
	{
		// Copier references Origin, whose output it copies. The SDK records each copied assembly as a reference
		// library carrying the assembly version, with nothing saying where it came from, so without following it
		// into Origin it would look like a second source, versioned 4.0.0.0, that nothing in Copier explains.
		FileReference host = WritePluginAssembly("Host", [Package("Leaf", "10.0.0", "10.0.0.0")]);
		FileReference origin = WritePluginAssembly("Origin",
			[Package("Mid", "6.10.9", "6.10.9.0", ["Leaf"]), Package("Leaf", "4.4.1", "4.0.0.0")], ["Mid"]);
		FileReference copier = WritePluginAssembly("Copier",
			[Project("Origin"), Reference("Mid", "6.10.9.0"), Reference("Leaf", "4.0.0.0")], ["Origin"]);

		PluginAssemblyGraph graph = Analyse([copier, origin], host);

		CollectionAssert.AreEqual(new[] { "Leaf" }, graph.UnfixableConflicts.ToArray());
		AssemblyConflict conflict = graph.Conflicts.Single();
		Assert.HasCount(2, conflict.Sources, "the copy should be the same source as the package it was copied from");
		Assert.AreEqual("4.4.1", conflict.Sources[1].LibraryVersion);
		CollectionAssert.AreEqual(new[] { copier, origin }, conflict.Sources[1].PluginAssemblies.ToArray());
		CollectionAssert.AreEqual(new[] { "Host -> Leaf 10.0.0", "Origin -> Mid 6.10.9 -> Leaf 4.4.1, and copied from Origin to Copier" },
			conflict.DescribeChains().ToArray());
	}

	[TestMethod]
	public void FileReferenceNothingExplainsEndsTheChain()
	{
		// An assembly referenced directly by its path is recorded the same way as a copy, but no referenced plugin
		// assembly supplies it, so the chain can only end at the reference.
		FileReference first = WritePluginAssembly("First", [Reference("Loose", "2.0.0.0")]);
		FileReference second = WritePluginAssembly("Second", [Package("Loose", "3.0.0", "3.0.0.0")]);

		PluginAssemblyGraph graph = Analyse([first, second]);

		CollectionAssert.AreEqual(new[] { "Second -> Loose 3.0.0", "First -> Loose 2.0.0.0 (file reference)" },
			graph.Conflicts.Single().DescribeChains().ToArray());
	}

	[TestMethod]
	public void ModuleOwnAssemblyIsNotTreatedAsADependency()
	{
		// Every plugin assembly lists itself as a project-type runtime asset with no assembly version. Two
		// plugin assemblies doing that must not look like a conflict over the name of either.
		FileReference first = WritePluginAssembly("First", []);
		FileReference second = WritePluginAssembly("Second", []);

		PluginAssemblyGraph graph = Analyse([first, second]);

		Assert.IsEmpty(graph.Conflicts);
		Assert.IsFalse(graph.SharedAssemblies.ContainsKey("First"));
		Assert.IsFalse(graph.SharedAssemblies.ContainsKey("Second"));
	}

	// Two real assemblies, standing in for two builds of one assembly. They are different compilations, so
	// their MVIDs differ, and they carry different assembly versions, so the tests that read versions from
	// disk see a real difference too.
	// A runtime identifier whose assets this process uses, and one whose assets it never does
	private static readonly string s_thisRuntime = OperatingSystem.IsWindows() ? "win" : "unix";
	private static readonly string s_otherRuntime = OperatingSystem.IsWindows() ? "linux-x64" : "win-x64";
	/// <summary>
	/// The version of the runtime-agnostic build WriteRuntimeSpecificPluginAssembly writes.
	/// </summary>
	private const string RuntimeAgnosticVersion = "1.0.0.0";
	private static readonly FileReference s_oneBuild = new(typeof(PluginAssemblyGraphTests).Assembly.Location);
	private static readonly Version s_oneBuildVersion = typeof(PluginAssemblyGraphTests).Assembly.GetName().Version!;
	private static readonly FileReference s_anotherBuild = new(typeof(NullLogger).Assembly.Location);
	private static readonly Version s_anotherBuildVersion = typeof(NullLogger).Assembly.GetName().Version!;

	private DirectoryReference _scratchDir = null!;

	/// <summary>
	/// Resolves each assembly to a file beside the plugin assembly, as copy-local lays it out. Pair with
	/// <see cref="PlaceCopy"/> to decide which build each plugin assembly sees.
	/// </summary>
	private static PluginAssemblyGraph AnalyseCopyLocal(IEnumerable<FileReference> pluginAssemblies)
	{
		return PluginAssemblyGraph.Create(pluginAssemblies, null, [], [],
			(pluginAssembly, simpleName) => FileReference.Combine(pluginAssembly.Directory, $"{simpleName}.dll"));
	}

	private static FileReference PlaceCopy(FileReference pluginAssembly, string simpleName, FileReference build)
	{
		FileReference copy = FileReference.Combine(pluginAssembly.Directory, $"{simpleName}.dll");
		FileReference.Copy(build, copy);
		return copy;
	}

	/// <summary>
	/// Lays out a platform assembly the way a shared framework does, as Framework/10.0.0/name.dll, using
	/// <see cref="s_anotherBuild"/> so that it carries <see cref="s_anotherBuildVersion"/>.
	/// </summary>
	private FileReference PlacePlatformCopy(string simpleName)
	{
		FileReference copy = FileReference.Combine(_scratchDir, "Framework", "10.0.0", $"{simpleName}.dll");
		DirectoryReference.CreateDirectory(copy.Directory);
		FileReference.Copy(s_anotherBuild, copy);
		return copy;
	}

	private PluginAssemblyGraph Analyse(IEnumerable<FileReference> pluginAssemblies, FileReference? host = null,
		IEnumerable<FileReference>? platformAssemblies = null)
	{
		// Resolve every assembly to a single notional file that does not exist. With one file per name there
		// are no builds to compare, so the partition by .deps.json version is all the assertions are about.
		// Checking a version conflict against disk reports that missing file as unreadable, which the tests
		// using this ignore.
		return PluginAssemblyGraph.Create(pluginAssemblies, host, platformAssemblies ?? [], [],
			(_, simpleName) => FileReference.Combine(_scratchDir, "Store", $"{simpleName}.dll"));
	}

	private static LibraryFixture Package(
		string name, string version, string? assemblyVersion, string[]? dependencies = null)
	{
		return new LibraryFixture(name, version, assemblyVersion, dependencies ?? [], "package");
	}

	/// <summary>
	/// A package whose assembly is only built for a particular runtime, which .deps.json lists under runtimeTargets.
	/// </summary>
	private static LibraryFixture RuntimeSpecificPackage(
		string name, string version, string assemblyVersion, string runtimeIdentifier, string[]? dependencies = null)
	{
		return new LibraryFixture(name, version, null, dependencies ?? [], "package", runtimeIdentifier, assemblyVersion);
	}

	/// <summary>
	/// A package with a runtime-agnostic assembly and a build of it for a particular runtime at another assembly version.
	/// </summary>
	private static LibraryFixture PackageWithRuntimeSpecificBuild(
		string name, string version, string assemblyVersion, string runtimeIdentifier, string runtimeAssemblyVersion)
	{
		return new LibraryFixture(name, version, assemblyVersion, [], "package", runtimeIdentifier, runtimeAssemblyVersion);
	}

	private static LibraryFixture Project(string name, string[]? dependencies = null)
	{
		return new LibraryFixture(name, "1.0.0", "6.0.0.0", dependencies ?? [], "project");
	}

	/// <summary>
	/// A raw assembly reference, which .deps.json records with the assembly version as the library version.
	/// </summary>
	private static LibraryFixture Reference(string name, string assemblyVersion)
	{
		return new LibraryFixture(name, assemblyVersion, assemblyVersion, [], "reference");
	}

	/// <summary>
	/// Writes a .deps.json shaped like the ones the SDK emits for a plugin assembly: the plugin assembly
	/// itself as a project library with an unversioned runtime asset, and each dependency as a project or
	/// package library. The plugin assembly depends directly on the libraries named in
	/// <paramref name="directDependencies"/>, or on every library if that is null.
	///
	/// The "path" of a package library is written verbatim rather than lower-cased as NuGet does, because
	/// nothing under test reads it and lower-casing it trips CA1308.
	/// </summary>
	private FileReference WritePluginAssembly(string name,
		IReadOnlyList<LibraryFixture> packages, string[]? directDependencies = null)
	{
		FileReference pluginAssembly = FileReference.Combine(_scratchDir, name, $"{name}.dll");
		DirectoryReference.CreateDirectory(pluginAssembly.Directory);

		StringBuilder targets = new();
		StringBuilder libraries = new();

		string pluginAssemblyDependencies = String.Join(", ", packages
			.Where(x => directDependencies == null || directDependencies.Contains(x.Name))
			.Select(x => $"\"{x.Name}\": \"{x.Version}\""));
		targets.Append($$"""
					"{{name}}/1.0.0": {
						"dependencies": { {{pluginAssemblyDependencies}} },
						"runtime": { "{{name}}.dll": {} }
					}
			""");
		libraries.Append($$"""
					"{{name}}/1.0.0": { "type": "project", "serviceable": false, "sha512": "" }
			""");

		static string VersionProperties(string? assemblyVersion) => assemblyVersion == null
			? String.Empty
			: $"\"assemblyVersion\": \"{assemblyVersion}\", \"fileVersion\": \"{assemblyVersion}\"";

		foreach ((string packageName, string packageVersion, string? assemblyVersion, string[] dependencies, string type, string? runtimeIdentifier, string? runtimeAssemblyVersion) in packages)
		{
			string dependencyProperty = dependencies.Length == 0
				? String.Empty
				: $"\"dependencies\": {{ {String.Join(", ", dependencies.Select(x => $"\"{x}\": \"1.0.0\""))} }}, ";
			bool isPackage = type == "package";
			string runtimeAssetPath = isPackage ? $"lib/net10.0/{packageName}.dll" : $"{packageName}.dll";
			List<string> assetProperties = [];
			if (runtimeIdentifier == null || assemblyVersion != null)
			{
				assetProperties.Add($"\"runtime\": {{ \"{runtimeAssetPath}\": {{ {VersionProperties(assemblyVersion)} }} }}");
			}
			if (runtimeIdentifier != null)
			{
				assetProperties.Add($"\"runtimeTargets\": {{ \"runtimes/{runtimeIdentifier}/lib/net10.0/{packageName}.dll\": {{ \"rid\": \"{runtimeIdentifier}\", \"assetType\": \"runtime\", {VersionProperties(runtimeAssemblyVersion)} }} }}");
			}
			string assetProperty = String.Join(", ", assetProperties);
			string libraryProperties = isPackage
				? $"\"type\": \"package\", \"serviceable\": true, \"sha512\": \"\", \"path\": \"{packageName}/{packageVersion}\""
				: $"\"type\": \"{type}\", \"serviceable\": false, \"sha512\": \"\"";

			targets.Append(",\n");
			targets.Append($$"""
						"{{packageName}}/{{packageVersion}}": {
							{{dependencyProperty}}{{assetProperty}}
						}
				""");
			libraries.Append(",\n");
			libraries.Append($$"""
						"{{packageName}}/{{packageVersion}}": { {{libraryProperties}} }
				""");
		}

		string depsJson = $$"""
			{
				"runtimeTarget": { "name": ".NETCoreApp,Version=v10.0", "signature": "" },
				"compilationOptions": {},
				"targets": {
					".NETCoreApp,Version=v10.0": {
			{{targets}}
					}
				},
				"libraries": {
			{{libraries}}
				}
			}
			""";

		FileReference.WriteAllText(pluginAssembly.ChangeExtension(".deps.json"), depsJson);
		return pluginAssembly;
	}

	/// <summary>
	/// The version of the build for a runtime that <see cref="WriteRuntimeSpecificPluginAssembly"/> writes, distinct for
	/// each runtime and from the runtime-agnostic build's.
	/// </summary>
	private static string RuntimeSpecificVersion(string[] runtimeIdentifiers, string runtimeIdentifier)
	{
		return $"1.0.0.{Array.IndexOf(runtimeIdentifiers, runtimeIdentifier) + 1}";
	}

	/// <summary>
	/// Writes a real plugin assembly whose <c>.deps.json</c> lists package Divergent with a runtime-agnostic build and a
	/// build for each of the given runtimes.
	/// </summary>
	private FileReference WriteRuntimeSpecificPluginAssembly(string name, string[] allRuntimeIdentifiers, IEnumerable<string> runtimeIdentifiers)
	{
		FileReference pluginAssembly = FileReference.Combine(_scratchDir, name, $"{name}.dll");
		DirectoryReference.CreateDirectory(pluginAssembly.Directory);
		FileReference.Copy(s_oneBuild, pluginAssembly, true);
		FileReference.Copy(s_oneBuild, FileReference.Combine(pluginAssembly.Directory, "Divergent.dll"), true);

		List<string> runtimeTargets = [];
		foreach (string runtimeIdentifier in runtimeIdentifiers)
		{
			string assetPath = $"runtimes/{runtimeIdentifier}/lib/net10.0/Divergent.dll";
			FileReference asset = FileReference.Combine(pluginAssembly.Directory, assetPath);
			DirectoryReference.CreateDirectory(asset.Directory);
			FileReference.Copy(s_oneBuild, asset, true);
			runtimeTargets.Add($"\"{assetPath}\": {{ \"rid\": \"{runtimeIdentifier}\", \"assetType\": \"runtime\", \"assemblyVersion\": \"{RuntimeSpecificVersion(allRuntimeIdentifiers, runtimeIdentifier)}\" }}");
		}

		string depsJson = $$"""
			{
				"runtimeTarget": { "name": ".NETCoreApp,Version=v10.0", "signature": "" },
				"compilationOptions": {},
				"targets": {
					".NETCoreApp,Version=v10.0": {
						"{{name}}/1.0.0": { "dependencies": { "Divergent": "1.0.0" }, "runtime": { "{{name}}.dll": {} } },
						"Divergent/1.0.0": {
							"runtime": { "lib/net10.0/Divergent.dll": { "assemblyVersion": "{{RuntimeAgnosticVersion}}" } },
							"runtimeTargets": { {{String.Join(", ", runtimeTargets)}} }
						}
					}
				},
				"libraries": {
					"{{name}}/1.0.0": { "type": "project", "serviceable": false, "sha512": "" },
					"Divergent/1.0.0": { "type": "package", "serviceable": true, "sha512": "", "path": "Divergent/1.0.0" }
				}
			}
			""";
		FileReference.WriteAllText(pluginAssembly.ChangeExtension(".deps.json"), depsJson);
		return pluginAssembly;
	}

	/// <summary>
	/// A library to write into a fixture <c>.deps.json</c>.
	/// </summary>
	/// <param name="Name">Library name, which is also its assembly's simple name.</param>
	/// <param name="Version">Library version.</param>
	/// <param name="AssemblyVersion">Null if there's no non-RID-specific assembly.</param>
	/// <param name="Dependencies">Names of the libraries it depends on.</param>
	/// <param name="Type">The .deps.json library type: package, project or reference.</param>
	/// <param name="RuntimeIdentifier">Null if there's no RID-specific assembly. If set, <see cref="RuntimeAssemblyVersion"/> must also be set.</param>
	/// <param name="RuntimeAssemblyVersion">Null if there's no RID-specific assembly. If set, <see cref="RuntimeIdentifier"/> must also be set.</param>
	private readonly record struct LibraryFixture(
		string Name,
		string Version,
		string? AssemblyVersion,
		string[] Dependencies,
		string Type,
		string? RuntimeIdentifier = null,
		string? RuntimeAssemblyVersion = null);
}
