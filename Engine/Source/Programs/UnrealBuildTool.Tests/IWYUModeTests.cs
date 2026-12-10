// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace UnrealBuildTool.Tests;

[TestClass]
public class IWYUModeTests
{
	// Every spelling below is taken from a real include in Engine/Source.
	private static void AssertCandidates(string includeText, params string[] expected)
	{
		CollectionAssert.AreEqual(expected, IWYUMode.GetCompiledPlatformHeaderCandidates(includeText, "Windows"));
	}

	[TestMethod]
	public void TestEveryModuleIsUpdatedWithoutModuleToUpdate()
	{
		CollectionAssert.AreEqual(new[] { "ModuleA", "ModuleB" }, IWYUMode.GetModuleToUpdateNames(null, ["ModuleA", "ModuleB"]));
		CollectionAssert.AreEqual(new[] { "ModuleB" }, IWYUMode.GetModuleToUpdateNames("ModuleB", ["ModuleA", "ModuleB"]));
		CollectionAssert.AreEqual(Array.Empty<string>(), IWYUMode.GetModuleToUpdateNames("", []));
	}

	[TestMethod]
	public void TestPlainFormExpandsToDirectoryAndExtensionForms()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER(PlatformString.h)",
			"Windows/WindowsPlatformString.h", "WindowsPlatformString.h");
	}

	[TestMethod]
	public void TestPlainFormIgnoresTrailingPragmaComment()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER(PlatformFile.h) // IWYU pragma: export",
			"Windows/WindowsPlatformFile.h", "WindowsPlatformFile.h");
	}

	[TestMethod]
	public void TestPlainFormKeepsSuffixExtension()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER(StaticShaderPlatform.inl)",
			"Windows/WindowsStaticShaderPlatform.inl", "WindowsStaticShaderPlatform.inl");
	}

	[TestMethod]
	public void TestGeneratedFormIsNeverInADirectory()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER_GENERATED(RHIShaderPlatform.h)",
			"WindowsRHIShaderPlatform.h");
	}

	[TestMethod]
	public void TestPrefixedFormWithSpaceAfterComma()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER_WITH_PREFIX(Framework/Text, PlatformTextField.h)",
			"Framework/Text/Windows/WindowsPlatformTextField.h", "Framework/Text/WindowsPlatformTextField.h");
	}

	[TestMethod]
	public void TestPrefixedFormWithoutSpaceAfterComma()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER_WITH_PREFIX(Platform,TestRunner.h)",
			"Platform/Windows/WindowsTestRunner.h", "Platform/WindowsTestRunner.h");
	}

	[TestMethod]
	public void TestPrefixedFormWithNestedPrefix()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER_WITH_PREFIX(Apple/Platform, PlatformDynamicRHI.h)",
			"Apple/Platform/Windows/WindowsPlatformDynamicRHI.h", "Apple/Platform/WindowsPlatformDynamicRHI.h");
	}

	[TestMethod]
	public void TestUnrelatedMacroExpandsToNothing()
	{
		AssertCandidates("UE_INLINE_GENERATED_CPP_BY_NAME(JsonObject)");
		AssertCandidates("MY_SPECIAL_INCLUDE");
		AssertCandidates("\"HAL/PlatformString.h\"");
		AssertCandidates("<string.h>");
	}

	[TestMethod]
	public void TestMalformedMacroExpandsToNothing()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER");
		AssertCandidates("COMPILED_PLATFORM_HEADER(PlatformString.h");
		AssertCandidates("COMPILED_PLATFORM_HEADER_WITH_PREFIX(PlatformTextField.h)");
	}

	private static IWYUInfo Info(string file)
	{
		return new IWYUInfo { File = "d:/p/" + file };
	}

	private static IWYUIncludeEntry Sees(IWYUInfo includer, IWYUInfo? included, string printable)
	{
		IWYUIncludeEntry entry = new() { Full = included?.File ?? "d:/p/ThirdParty/" + printable, Printable = printable, Resolved = included };
		includer.IncludesSeenInFile.Add(entry);
		return entry;
	}

	// The entered counts of a graph that one unit states
	private static Dictionary<string, StrongBox<int>> EnteredByOneUnit(Dictionary<string, ConcurrentDictionary<string, StrongBox<int>>> graph)
	{
		return graph.Values.SelectMany(includedFiles => includedFiles.Keys).Distinct().ToDictionary(file => file, _ => new StrongBox<int>(1));
	}

	[TestMethod]
	public void TestGeneratedSourceReachSkipsTheOwnerHeader()
	{
		IWYUInfo generated = Info("X.gen.cpp");
		IWYUInfo cppIncludes = Info("UObject/GeneratedCppIncludes.h");
		IWYUInfo package = Info("UObject/Package.h");
		IWYUInfo owner = Info("X.h");
		IWYUInfo ownerOnly = Info("OwnerOnly.h");
		Sees(cppIncludes, package, "UObject/Package.h");
		Sees(owner, ownerOnly, "OwnerOnly.h");
		Sees(generated, cppIncludes, "UObject/GeneratedCppIncludes.h");
		Sees(generated, owner, "X.h");
		HashSet<string> reach = IWYUMode.GeneratedSourceReach(generated, owner, new Dictionary<string, List<IWYUIncludeEntry>>());
		Assert.IsTrue(reach.Contains(package.File));
		Assert.IsFalse(reach.Contains(ownerOnly.File));
	}

	[TestMethod]
	public void TestSpelledNeedIsSwappedOnlyForAnUnspelledExcuser()
	{
		IWYUIncludeEntry excuser = new() { Full = "d:/p/A.h", Printable = "A.h" };
		IWYUIncludeEntry excused = new() { Full = "d:/p/B.h", Printable = "B.h" };
		Assert.IsTrue(IWYUMode.IsSpelledNeedSwappedForAdd(new Dictionary<string, int> { [excused.Full] = 3 }, excuser, excused));
		Assert.IsFalse(IWYUMode.IsSpelledNeedSwappedForAdd(new Dictionary<string, int> { [excused.Full] = 3, [excuser.Full] = 2 }, excuser, excused));
		Assert.IsFalse(IWYUMode.IsSpelledNeedSwappedForAdd(new Dictionary<string, int>(), excuser, excused));
	}

	[TestMethod]
	public void TestAddKeptForItsOwnNeedExcusesASpelledNeedAsItWillOnceSpelled()
	{
		IWYUIncludeEntry netDriver = new() { Full = "d:/p/Engine/NetDriver.h", Printable = "Engine/NetDriver.h" };
		IWYUIncludeEntry world = new() { Full = "d:/p/Engine/World.h", Printable = "Engine/World.h" };
		Dictionary<string, int> passOne = new() { [world.Full] = 7 };
		Assert.IsTrue(IWYUMode.IsSpelledNeedSwappedForAdd(passOne, netDriver, world, new HashSet<string>()));
		Assert.IsFalse(IWYUMode.IsSpelledNeedSwappedForAdd(passOne, netDriver, world, new HashSet<string> { netDriver.Full }));
		Dictionary<string, int> rerun = new() { [netDriver.Full] = 6, [world.Full] = 7 };
		Assert.IsFalse(IWYUMode.IsSpelledNeedSwappedForAdd(rerun, netDriver, world));
	}

	[TestMethod]
	public void TestKeptSpellingAtOrAboveTheRequiredLineKeepsTheIncludeInPlace()
	{
		IWYUInfo cpp = Info("A.cpp");
		IWYUInfo pawn = Info("Pawn.h");
		IWYUIncludeEntry earlier = Sees(cpp, pawn, "Pawn.h");
		earlier.Line = 4;
		Assert.IsTrue(IWYUMode.IsDeliveredByKeptSpelling(cpp.IncludesSeenInFile, pawn.File, 8, _ => false));
		Assert.IsFalse(IWYUMode.IsDeliveredByKeptSpelling(cpp.IncludesSeenInFile, pawn.File, 8, index => index == 3));
		Assert.IsFalse(IWYUMode.IsDeliveredByKeptSpelling(cpp.IncludesSeenInFile, pawn.File, 3, _ => false));
	}

	[TestMethod]
	public void TestSpellingAtTheBeforeLineDoesNotDeliverTheIncludeAheadOfIt()
	{
		// NessTestUpgrades.cpp: NessBuild.h has before=NessInternalUpgrade.h, spelled at line 12, which enters NessBuild.h only after its own text starts
		IWYUInfo cpp = Info("NessTestUpgrades.cpp");
		IWYUInfo upgrade = Info("NessInternalUpgrade.h");
		IWYUInfo build = Info("NessBuild.h");
		IWYUIncludeEntry seenUpgrade = Sees(cpp, upgrade, "NessInternalUpgrade.h");
		seenUpgrade.Line = 12;
		upgrade.SeenTransitiveIncludes = [build.File];
		IWYUIncludeEntry seenBuild = Sees(cpp, build, "NessBuild.h");
		seenBuild.Line = 14;
		Assert.AreEqual(12, IWYUMode.GetRequiredBeforeLine(new IWYUIncludeEntry { Full = build.File, Printable = "NessBuild.h", RequiredBeforeLine = 208, Before = [upgrade.File] }, null,
			new Dictionary<string, int> { [upgrade.File] = 12, [build.File] = 14 }));
		Assert.IsFalse(IWYUMode.IsDeliveredByKeptSpelling(cpp.IncludesSeenInFile, build.File, 12, _ => false));
		Assert.IsTrue(IWYUMode.IsDeliveredByKeptSpelling(cpp.IncludesSeenInFile, build.File, 13, _ => false));
	}

	[TestMethod]
	public void TestOnlyUhtGeneratedHeadersAreSkippedAsGenerated()
	{
		Assert.IsTrue(IWYUMode.IsUhtGeneratedHeader("d:/p/Classes/Foo.generated.h"));
		Assert.IsTrue(IWYUMode.IsUhtGeneratedHeader("Foo.generated.h"));
		Assert.IsFalse(IWYUMode.IsUhtGeneratedHeader("d:/p/Intermediate/DetailPoseModelPoseSearch.ispc.generated.h"));
		Assert.IsFalse(IWYUMode.IsUhtGeneratedHeader("d:/p/Classes/Foo.h"));
		Assert.IsFalse(IWYUMode.IsUhtGeneratedHeader("d:/p/Classes/.generated.h"));
	}

	[TestMethod]
	public void TestPostEditClosureDropsWhatARewrittenHeaderRemovesAndKeepsTheRestAsWritten()
	{
		IWYUInfo cpp = Info("RigUnit_FullbodyIK.cpp");
		IWYUInfo defines = Info("Units/RigUnitContext.h");
		IWYUInfo outside = Info("Outside.h");
		IWYUInfo stats = Info("Stats/StatsHierarchical.h");
		IWYUIncludeEntry seenDefines = Sees(cpp, defines, "Units/RigUnitContext.h");
		seenDefines.Line = 3;
		IWYUIncludeEntry seenOutside = Sees(cpp, outside, "Outside.h");
		seenOutside.Line = 10;
		cpp.Includes.Add(seenDefines);
		cpp.Includes.Add(seenOutside);
		Sees(defines, stats, "Stats/StatsHierarchical.h");
		Sees(outside, stats, "Stats/StatsHierarchical.h");
		Sees(stats, defines, "Units/RigUnitContext.h");
		defines.Projected = true;
		defines.RewrittenThisPass = true;
		outside.Projected = true;

		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new()
		{
			[defines] = new IWYUMode.PlannedIncludeEdits { Removed = [stats.File] },
			[outside] = new IWYUMode.PlannedIncludeEdits { Removed = [stats.File] },
		};
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> postEditMemo = new();
		ConcurrentDictionary<IWYUInfo, HashSet<string>> asWrittenMemo = new();
		HashSet<string>? PostEditOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, plans, postEditMemo);
		HashSet<string>? AsWrittenOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, noPlans, asWrittenMemo);

		Assert.IsFalse(PostEditOf(seenDefines)!.Contains(stats.File));
		Assert.IsTrue(PostEditOf(seenOutside)!.Contains(stats.File));
		Assert.IsTrue(AsWrittenOf(seenDefines)!.Contains(stats.File));
		Assert.IsTrue(AsWrittenOf(seenOutside)!.Contains(defines.File));

		Assert.IsTrue(IWYUMode.IsDeliveredByKeptSpelling(cpp.IncludesSeenInFile, stats.File, 8, _ => false, AsWrittenOf));
		Assert.IsFalse(IWYUMode.IsDeliveredByKeptSpelling(cpp.IncludesSeenInFile, stats.File, 8, _ => false, PostEditOf));

		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(cpp, stats.File, false, null, PostEditOf, new HashSet<string> { defines.File }));
		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(cpp, stats.File, false, null, PostEditOf, new HashSet<string> { defines.File, outside.File }));
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(cpp, stats.File, false, null, PostEditOf, new HashSet<string>()));

		defines.RewrittenThisPass = false;
		postEditMemo.Clear();
		Assert.IsTrue(PostEditOf(seenDefines)!.Contains(stats.File));
		Assert.IsTrue(IWYUMode.IsDeliveredByKeptSpelling(cpp.IncludesSeenInFile, stats.File, 8, _ => false, PostEditOf));
		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(cpp, stats.File, false, null, PostEditOf, new HashSet<string> { defines.File }));
	}

	[TestMethod]
	public void TestRewrittenHeaderGainsWhatItAddsAndLosesWhatItMovesToTheDeprecatedBlock()
	{
		IWYUInfo header = Info("Header.h");
		IWYUInfo moved = Info("Moved.h");
		IWYUInfo movedOnly = Info("MovedOnly.h");
		IWYUInfo added = Info("Added.h");
		IWYUInfo addedOnly = Info("AddedOnly.h");
		IWYUInfo stays = Info("Stays.h");
		IWYUIncludeEntry includer = new() { Full = header.File, Printable = "Header.h", Resolved = header };
		Sees(header, moved, "Moved.h");
		Sees(header, stays, "Stays.h");
		Sees(moved, movedOnly, "MovedOnly.h");
		Sees(added, addedOnly, "AddedOnly.h");
		header.Includes.Add(new IWYUIncludeEntry { Full = added.File, Printable = "Added.h", Resolved = added });
		header.Projected = true;
		header.RewrittenThisPass = true;

		// The include moved under UE_ENABLE_INCLUDE_ORDER_DEPRECATED is planned as a removal; the added need and an add no entry describes are planned adds
		string unknown = "d:/p/Unknown.h";
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new()
		{
			[header] = new IWYUMode.PlannedIncludeEdits { Removed = [moved.File], Added = [added.File, unknown] },
		};
		CollectionAssert.AreEquivalent(new[] { stays.File, added.File, unknown }, IWYUMode.IncludesAfterEditsOf(header, plans).Select(include => include.Full).ToArray());
		Assert.AreSame(added, IWYUMode.IncludesAfterEditsOf(header, plans).Single(include => include.Full == added.File).Resolved);

		HashSet<string> postEdit = IWYUMode.ClosureAfterEditsOf(includer, plans, new ConcurrentDictionary<IWYUInfo, HashSet<string>>())!;
		CollectionAssert.AreEquivalent(new[] { stays.File, added.File, addedOnly.File, unknown }, postEdit.ToArray());

		header.RewrittenThisPass = false;
		Assert.AreSame(header.IncludesSeenInFile, IWYUMode.IncludesAfterEditsOf(header, plans));
		HashSet<string> asWritten = IWYUMode.ClosureAfterEditsOf(includer, plans, new ConcurrentDictionary<IWYUInfo, HashSet<string>>())!;
		CollectionAssert.AreEquivalent(new[] { moved.File, movedOnly.File, stays.File }, asWritten.ToArray());
	}

	[TestMethod]
	public void TestIncludeMovedToTheDeprecatedBlockExcusesNoDependentNeed()
	{
		// ISequencerModule.h: a need it spells is not written by its plan, the line moves under UE_ENABLE_INCLUDE_ORDER_DEPRECATED, and a cpp needing what it reaches adds it
		IWYUInfo cpp = Info("MovieSceneToolsModule.cpp");
		IWYUInfo header = Info("ISequencerModule.h");
		IWYUInfo moved = Info("AnimatedPropertyKey.h");
		IWYUInfo needed = Info("Needed.h");
		IWYUInfo stays = Info("Stays.h");
		IWYUIncludeEntry seenHeader = Sees(cpp, header, "ISequencerModule.h");
		cpp.Includes.Add(new IWYUIncludeEntry { Full = needed.File, Printable = "Needed.h", Resolved = needed });
		IWYUIncludeEntry seenMoved = Sees(header, moved, "AnimatedPropertyKey.h");
		Sees(header, stays, "Stays.h");
		Sees(moved, needed, "Needed.h");
		header.Includes.Add(seenMoved);
		header.RecommendedIncludePaths.Add(moved.File);
		header.Includes.Add(new IWYUIncludeEntry { Full = stays.File, Printable = "Stays.h", Resolved = stays });
		header.RecommendedIncludePaths.Add(stays.File);
		header.Projected = true;
		header.RewrittenThisPass = true;

		HashSet<string> planned = [];
		IWYUMode.CalculateTransitive(header, header, planned, null, true, true);
		Assert.IsTrue(planned.Contains(needed.File));

		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new()
		{
			[header] = new IWYUMode.PlannedIncludeEdits { Removed = [moved.File] },
		};
		Assert.IsTrue(IWYUMode.RecordPlannedKeeps(header, plans[header].Removed));
		Assert.IsTrue(header.IsPendingRemoval(moved.File));
		Assert.IsFalse(header.IsPendingRemoval(stays.File));
		header.SeenTransitiveIncludes.Clear();
		IWYUMode.CalculateTransitive(header, header, header.SeenTransitiveIncludes, null, true, true);
		CollectionAssert.AreEquivalent(new[] { stays.File }, header.SeenTransitiveIncludes.ToArray());

		HashSet<string>? PostEditOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, plans, new ConcurrentDictionary<IWYUInfo, HashSet<string>>());
		Assert.IsFalse(PostEditOf(seenHeader)!.Contains(needed.File));
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(cpp, needed.File, false, null, PostEditOf, new HashSet<string> { header.File }));
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(cpp, needed.File, false, null, null, new HashSet<string> { header.File }));

		Assert.IsFalse(IWYUMode.RecordPlannedKeeps(header, plans[header].Removed));
		header.KeptForDependents = [moved.File];
		Assert.IsTrue(IWYUMode.RecordPlannedKeeps(header, plans[header].Removed));
		Assert.IsFalse(header.IsPendingRemoval(moved.File));
	}

	[TestMethod]
	public void TestRewrittenHeaderStillIncludesWhatItKeepsForDependents()
	{
		IWYUInfo header = Info("RigVMUserWorkflow.h");
		IWYUInfo kept = Info("RigVMTraits.h");
		IWYUInfo gone = Info("Gone.h");
		Sees(header, kept, "RigVMTraits.h");
		Sees(header, gone, "Gone.h");
		header.Projected = true;
		header.RewrittenThisPass = true;
		header.KeptForDependents = [kept.File];
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new()
		{
			[header] = new IWYUMode.PlannedIncludeEdits { Removed = [kept.File, gone.File] },
		};
		CollectionAssert.AreEqual(new[] { kept.File }, IWYUMode.IncludesAfterEditsOf(header, plans).Select(include => include.Full).ToArray());
	}

	[TestMethod]
	public void TestForwardDeclarationPlannedInARewrittenHeaderSuppliesOnlyOnceItsPlanAddsIt()
	{
		// PlayCheckMp4Muxer.cpp: the header planned to declare struct IUnknown; drops the provider, so the cpp's skipped forward is supplied by nobody once written
		const string Declaration = "struct IUnknown;";
		IWYUInfo cpp = Info("PlayCheckMp4Muxer.cpp");
		IWYUInfo header = Info("PlayCheckMp4Muxer.h");
		IWYUInfo provider = Info("Unknwn.h");
		IWYUIncludeEntry seenHeader = Sees(cpp, header, "PlayCheckMp4Muxer.h");
		cpp.Includes.Add(new IWYUIncludeEntry { Full = header.File, Printable = "PlayCheckMp4Muxer.h", Resolved = header });
		cpp.ForwardDeclarations.Add(new IWYUForwardEntry { Printable = Declaration, Present = false, Providers = [provider.File] });
		Sees(header, provider, "Unknwn.h");
		header.SeenTransitiveIncludes = [];
		header.SeenTransitiveForwardDeclarations = [Declaration];
		foreach (IWYUInfo info in new[] { cpp, header })
		{
			info.Projected = true;
			info.RewrittenThisPass = true;
		}
		ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
		plans[header] = new IWYUMode.PlannedIncludeEdits { Removed = [provider.File] };
		ConcurrentDictionary<IWYUInfo, HashSet<string>> memo = new();
		HashSet<string>? PostEditOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, plans, memo);
		Dictionary<string, List<string>> declarers = IWYUMode.GetWrittenForwardDeclarers([cpp, header, provider], plans);
		bool ForwardAfterEdits(IWYUIncludeEntry include, string printable) => IWYUMode.SuppliesForwardAfterEdits(include, printable, declarers, PostEditOf);

		Assert.IsFalse(IWYUMode.SuppliesForwardAfterEdits(seenHeader, Declaration, declarers, PostEditOf));
		Assert.IsTrue(IWYUMode.PlannedSupplyDiverges(cpp, PostEditOf, ForwardAfterEdits));
		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(cpp, Declaration, true));
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(cpp, Declaration, true, null, PostEditOf, null, ForwardAfterEdits));

		plans[header].ForwardsAdded.Add(Declaration);
		declarers = IWYUMode.GetWrittenForwardDeclarers([cpp, header, provider], plans);
		Assert.IsFalse(IWYUMode.PlannedSupplyDiverges(cpp, PostEditOf, ForwardAfterEdits));
		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(cpp, Declaration, true, null, PostEditOf, null, ForwardAfterEdits));
	}

	[TestMethod]
	public void TestKeepForDependentsIsReleasedOnceAnotherPlanStillDeliversTheProvider()
	{
		IWYUInfo dependent = Info("Game/Dependent.cpp");
		IWYUInfo first = Info("Plugin/First.h");
		IWYUInfo second = Info("Plugin/Second.h");
		IWYUInfo provider = Info("Plugin/Provider.h");
		foreach (IWYUInfo info in new[] { dependent, first, second })
		{
			info.Source = new IWYUFile();
		}
		Sees(dependent, first, "First.h");
		Sees(dependent, second, "Second.h");
		dependent.RecommendedIncludePaths.Add(first.File);
		dependent.RecommendedIncludePaths.Add(second.File);
		dependent.Includes.Add(new IWYUIncludeEntry { Full = provider.File, Printable = "Provider.h", Resolved = provider });
		Sees(first, provider, "Provider.h");
		Sees(second, provider, "Provider.h");
		foreach (IWYUInfo info in new[] { first, second })
		{
			info.Projected = true;
			info.RewrittenThisPass = true;
		}
		Dictionary<string, IWYUInfo> infos = new[] { dependent, first, second, provider }.ToDictionary(info => info.File);
		ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
		plans[first] = new IWYUMode.PlannedIncludeEdits { Removed = [provider.File] };
		plans[second] = new IWYUMode.PlannedIncludeEdits { Removed = [provider.File] };
		IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
		IWYUInfo[] holders = [.. new[] { first, second }.Where(info => info.KeptForDependents?.Contains(provider.File) == true)];
		Assert.AreEqual(1, holders.Length);
		IWYUInfo holder = holders[0];
		IWYUInfo other = holder == first ? second : first;

		Assert.AreEqual(0, IWYUMode.ReleaseUnneededKeeps(infos, plans, NullLogger.Instance).Count);
		CollectionAssert.AreEqual(new[] { provider.File }, holder.KeptForDependents!.ToArray());

		// The other header's confirmed plan keeps the provider after all; the earlier keep is then a removal the next plan would make
		plans[other] = new IWYUMode.PlannedIncludeEdits();
		CollectionAssert.AreEqual(new[] { holder }, IWYUMode.ReleaseUnneededKeeps(infos, plans, NullLogger.Instance));
		Assert.IsNull(holder.KeptForDependents);
	}

	[TestMethod]
	public void TestNeedUnderABranchWithASkippedSiblingIsPlacedUnderTheChainAboveIt()
	{
		string[] lines =
		[
			"#pragma once",
			"#include \"Utilities.h\"",
			"#if !UE_MERGED_MODULES",
			"#if PLATFORM_COMPILER_CLANG",
			"extern template class TBoundingVolume<FAccelerationStructureHandle>;",
			"#else",
			"extern template class CHAOS_API TBoundingVolume<FAccelerationStructureHandle>;",
			"#endif",
			"#if WITH_EDITOR",
			"extern template class TEditorVolume<FAccelerationStructureHandle>;",
			"#endif",
			"#endif",
			"#if PLATFORM_WINDOWS",
			"extern template class TWindowsVolume<FAccelerationStructureHandle>;",
			"#else",
			"#endif",
		];
		IWYUIncludeEntry clangBranch = new() { Full = "Chaos/ParticleHandle.h", ConditionLines = [3, 4] };
		IWYUIncludeEntry onlyBranch = new() { Full = "Chaos/EditorVolume.h", ConditionLines = [3, 9] };
		IWYUIncludeEntry twoChains = new() { Full = "Chaos/Volume.h", ConditionLines = [3], ConditionChains = [[3, 4], [3, 9]] };
		IWYUIncludeEntry outermost = new() { Full = "Chaos/WindowsVolume.h", ConditionLines = [13] };
		List<IWYUIncludeEntry> needs = [clangBranch, onlyBranch, twoChains, outermost];

		IWYUMode.CutConditionsAtSiblingBranches(lines, needs);

		CollectionAssert.AreEqual(new[] { 3 }, clangBranch.ConditionLines);
		CollectionAssert.AreEqual(new[] { 3, 9 }, onlyBranch.ConditionLines, "a branch without a sibling keeps its condition");
		CollectionAssert.AreEqual(new[] { 3 }, twoChains.ConditionLines);
		Assert.AreEqual(0, twoChains.ConditionChains.Length, "chains cut to the same lines are one");
		Assert.AreEqual(0, outermost.ConditionLines.Length, "a sibling at the outermost branch leaves the need unconditional");

		IWYUMode.CutConditionsAtSiblingBranches(lines, needs);
		CollectionAssert.AreEqual(new[] { 3 }, clangBranch.ConditionLines);
		CollectionAssert.AreEqual(new[] { 3, 9 }, onlyBranch.ConditionLines);
	}

	[TestMethod]
	public void TestConditionalAddSuppliesADependentAsTheNextRunSeesItWritten()
	{
		// MovieSceneChannelEditorData.h: one run adds TrackInstancePropertyBindings.h under WITH_EDITOR and keeps the unconditional route for a
		// dependent; the next run sees the add as an include of the live branch, releases the route and the dependent's include goes a run late
		foreach (bool written in new[] { false, true })
		{
			IWYUInfo dependent = Info("Game/Dependent.cpp");
			IWYUInfo header = Info("Plugin/Header.h");
			IWYUInfo utilities = Info("Plugin/Utilities.h");
			IWYUInfo provider = Info("Plugin/Provider.h");
			foreach (IWYUInfo info in new[] { dependent, header, utilities })
			{
				info.Source = new IWYUFile();
			}
			Sees(dependent, header, "Header.h");
			dependent.RecommendedIncludePaths.Add(header.File);
			dependent.Includes.Add(new IWYUIncludeEntry { Full = provider.File, Printable = "Provider.h", Resolved = provider });
			Sees(header, utilities, "Utilities.h");
			Sees(utilities, provider, "Provider.h");
			if (written)
			{
				Sees(header, provider, "Provider.h");
			}
			foreach (IWYUInfo info in new[] { header, utilities })
			{
				info.Projected = true;
				info.RewrittenThisPass = true;
			}
			Dictionary<string, IWYUInfo> infos = new[] { dependent, header, utilities, provider }.ToDictionary(info => info.File);
			ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
			plans[utilities] = new IWYUMode.PlannedIncludeEdits { Removed = [provider.File] };
			plans[header] = written ? new IWYUMode.PlannedIncludeEdits() : new IWYUMode.PlannedIncludeEdits { Added = [provider.File] };

			Assert.IsTrue(IWYUMode.IncludesAfterEditsOf(header, plans).Exists(include => include.Full == provider.File));
			IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
			Assert.IsFalse(utilities.KeptForDependents?.Contains(provider.File) == true,
				written ? "the add written in a live branch supplies the dependent" : "the planned add supplies it as the next run sees it written");
		}
	}

	[TestMethod]
	public void TestKeepForDependentsIsReleasedAgainAfterAConfirmedPlanChangesSinceTheRelease()
	{
		IWYUInfo dependent = Info("Game/Dependent.cpp");
		IWYUInfo first = Info("Plugin/First.h");
		IWYUInfo second = Info("Plugin/Second.h");
		IWYUInfo provider = Info("Plugin/Provider.h");
		foreach (IWYUInfo info in new[] { dependent, first, second })
		{
			info.Source = new IWYUFile();
		}
		Sees(dependent, first, "First.h");
		Sees(dependent, second, "Second.h");
		dependent.RecommendedIncludePaths.Add(first.File);
		dependent.RecommendedIncludePaths.Add(second.File);
		dependent.Includes.Add(new IWYUIncludeEntry { Full = provider.File, Printable = "Provider.h", Resolved = provider });
		Sees(first, provider, "Provider.h");
		Sees(second, provider, "Provider.h");
		foreach (IWYUInfo info in new[] { first, second })
		{
			info.Projected = true;
			info.RewrittenThisPass = true;
		}
		Dictionary<string, IWYUInfo> infos = new[] { dependent, first, second, provider }.ToDictionary(info => info.File);
		ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
		plans[first] = new IWYUMode.PlannedIncludeEdits { Removed = [provider.File] };
		plans[second] = new IWYUMode.PlannedIncludeEdits { Removed = [provider.File] };
		IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
		IWYUInfo holder = first.KeptForDependents?.Contains(provider.File) == true ? first : second;
		IWYUInfo other = holder == first ? second : first;
		// A keep an earlier plan made that the plans no longer need, so the first release changes keeps and its files are confirmed
		other.KeptForDependents = [provider.File];

		int releases = 0;
		List<IWYUInfo> ReleaseKeeps()
		{
			releases++;
			return IWYUMode.ReleaseUnneededKeeps(infos, plans, NullLogger.Instance);
		}
		// Confirming the released file gives it the plan that keeps the provider, after the release decided the holder's keep
		List<IWYUInfo>? ConfirmRound(List<IWYUInfo> toConfirm)
		{
			if (toConfirm.Contains(other) && plans[other].Removed.Count != 0)
			{
				plans[other] = new IWYUMode.PlannedIncludeEdits();
				return [];
			}
			return null;
		}
		Assert.AreEqual(0, IWYUMode.ConfirmPlans([], 8, ConfirmRound, ReleaseKeeps).Count);
		Assert.AreEqual(2, releases);
		Assert.IsNull(holder.KeptForDependents);
		Assert.IsNull(other.KeptForDependents);
	}

	[TestMethod]
	public void TestKeepForDependentsKeptAgainAfterItsReleaseStaysKept()
	{
		// A release takes the holder's keep back for a planned add; re-planning the holder drops the add and confirming keeps the include again,
		// confirming the adder brings the add back, and a release that took the keep back again would leave the rounds taking turns on it
		IWYUInfo dependent = Info("Game/Dependent.cpp");
		IWYUInfo holder = Info("Plugin/Holder.h");
		IWYUInfo adder = Info("Plugin/Adder.h");
		IWYUInfo provider = Info("Plugin/Provider.h");
		foreach (IWYUInfo info in new[] { dependent, holder, adder })
		{
			info.Source = new IWYUFile();
		}
		Sees(dependent, holder, "Holder.h");
		Sees(dependent, adder, "Adder.h");
		dependent.RecommendedIncludePaths.Add(holder.File);
		dependent.RecommendedIncludePaths.Add(adder.File);
		dependent.Includes.Add(new IWYUIncludeEntry { Full = provider.File, Printable = "Provider.h", Resolved = provider });
		Sees(holder, provider, "Provider.h");
		foreach (IWYUInfo info in new[] { holder, adder })
		{
			info.Projected = true;
			info.RewrittenThisPass = true;
		}
		Dictionary<string, IWYUInfo> infos = new[] { dependent, holder, adder, provider }.ToDictionary(info => info.File);
		ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
		plans[holder] = new IWYUMode.PlannedIncludeEdits { Removed = [provider.File] };
		plans[adder] = new IWYUMode.PlannedIncludeEdits();
		IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
		Assert.IsTrue(holder.KeptForDependents?.Contains(provider.File) == true, "only the holder's include supplies the dependent");
		plans[adder] = new IWYUMode.PlannedIncludeEdits { Added = [provider.File] };

		int releases = 0;
		Dictionary<IWYUInfo, HashSet<string>> releasedBefore = [];
		List<IWYUInfo> ReleaseKeeps()
		{
			releases++;
			return IWYUMode.ReleaseUnneededKeeps(infos, plans, NullLogger.Instance, null, null, releasedBefore);
		}
		List<IWYUInfo>? ConfirmRound(List<IWYUInfo> toConfirm)
		{
			if (toConfirm.Contains(holder))
			{
				plans[adder] = new IWYUMode.PlannedIncludeEdits();
				IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
				return [adder];
			}
			plans[adder] = new IWYUMode.PlannedIncludeEdits { Added = [provider.File] };
			return [];
		}
		Assert.AreEqual(0, IWYUMode.ConfirmPlans([], 8, ConfirmRound, ReleaseKeeps).Count, "the keep made again is not released again");
		Assert.AreEqual(2, releases);
		Assert.IsTrue(holder.KeptForDependents?.Contains(provider.File) == true);
	}

	[TestMethod]
	public void TestConfirmPlansReleasesDoNotUseUpRounds()
	{
		// Three releases each hand back a file whose confirm round changes its plan and propagates nothing, making the next release due; three rounds confirm them all, as the releases take none
		IWYUInfo file = Info("Plugin/File.h");
		int releases = 0;
		int rounds = 0;
		List<IWYUInfo> ReleaseKeeps() => ++releases <= 3 ? [file] : [];
		List<IWYUInfo>? ConfirmRound(List<IWYUInfo> toConfirm)
		{
			rounds++;
			return [];
		}
		Assert.AreEqual(0, IWYUMode.ConfirmPlans([], 3, ConfirmRound, ReleaseKeeps).Count);
		Assert.AreEqual(4, releases);
		Assert.AreEqual(3, rounds);
	}

	[TestMethod]
	public void TestIncludeKeptForDependentsProvidesAForwardDeclarationsEntity()
	{
		// CommonActivatablePanelLegacy.h: a forward is not added for an entity whose provider a seen include kept for dependents still delivers
		IWYUInfo header = Info("Header.h");
		IWYUInfo kept = Info("Kept.h");
		IWYUInfo provider = Info("Provider.h");
		Sees(header, kept, "Kept.h");
		Sees(kept, provider, "Provider.h");
		kept.SeenTransitiveIncludes = [provider.File];
		IWYUForwardEntry forward = new() { Printable = "class FProvided;", Present = false, Providers = [provider.File] };
		Dictionary<string, string> cleanedupIncludePaths = [];

		Assert.IsFalse(IWYUMode.IsProvidedByKeptInclude(header, forward, keptSeen: IWYUMode.GetKeptSeenForForwards(header, cleanedupIncludePaths)));
		header.KeptForDependents = [kept.File];
		Assert.IsTrue(IWYUMode.IsProvidedByKeptInclude(header, forward, keptSeen: IWYUMode.GetKeptSeenForForwards(header, cleanedupIncludePaths)));
	}

	[TestMethod]
	public void TestPostEditClosureOfAnIncludeCycleTerminates()
	{
		IWYUInfo first = Info("First.h");
		IWYUInfo second = Info("Second.h");
		IWYUInfo leaf = Info("Leaf.h");
		Sees(first, second, "Second.h");
		Sees(second, first, "First.h");
		Sees(second, leaf, "Leaf.h");
		Sees(first, first, "First.h");
		first.Projected = true;
		first.RewrittenThisPass = true;
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new() { [first] = new IWYUMode.PlannedIncludeEdits { Added = [leaf.File] } };
		ConcurrentDictionary<IWYUInfo, HashSet<string>> memo = new();

		CollectionAssert.AreEquivalent(new[] { first.File, second.File, leaf.File }, IWYUMode.ClosureAfterEditsOf(first, plans, memo).ToArray());
		CollectionAssert.AreEquivalent(new[] { first.File, second.File, leaf.File }, IWYUMode.ClosureAfterEditsOf(second, plans, memo).ToArray());
		Assert.AreSame(IWYUMode.ClosureAfterEditsOf(first, plans, memo), IWYUMode.ClosureAfterEditsOf(first, plans, memo));
	}

	[TestMethod]
	public void TestNeedRoutedThroughAHeaderTheRunStripsIsNoLongerSupplied()
	{
		// DNACalib: the cpp got <array> only through a header this run rewrites without it, so the cpp itself has to add <array>
		IWYUInfo cpp = Info("DNACalib/Commands/CalculateMeshLowerLODsCommand.cpp");
		IWYUInfo defs = Info("DNACalib/Defs.h");
		IWYUIncludeEntry seenDefs = Sees(cpp, defs, "DNACalib/Defs.h");
		seenDefs.Line = 2;
		cpp.Includes.Add(seenDefs);
		IWYUIncludeEntry array = Sees(defs, null, "array");
		defs.Projected = true;
		defs.RewrittenThisPass = true;
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new() { [defs] = new IWYUMode.PlannedIncludeEdits { Removed = [array.Full] } };
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> postEditMemo = new();
		ConcurrentDictionary<IWYUInfo, HashSet<string>> asWrittenMemo = new();
		HashSet<string>? PostEditOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, plans, postEditMemo);
		HashSet<string>? AsWrittenOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, noPlans, asWrittenMemo);
		HashSet<string> kept = [defs.File];

		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(cpp, array.Full, false, null, AsWrittenOf, kept));
		Assert.IsTrue(IWYUMode.IsDeliveredByKeptSpelling(cpp.IncludesSeenInFile, array.Full, 5, _ => false, AsWrittenOf));
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(cpp, array.Full, false, null, PostEditOf, kept));
		Assert.IsFalse(IWYUMode.IsDeliveredByKeptSpelling(cpp.IncludesSeenInFile, array.Full, 5, _ => false, PostEditOf));
	}

	[TestMethod]
	public void TestUnspelledExternalWhoseRecordedCarrierIsStrippedIsAdded()
	{
		// DNACalibLibTest: TestRemoveMeshCommand.cpp used std::array, which it got only through MeshDNAReader.h > DNA.h > <array>. The run strips DNA.h
		// from MeshDNAReader.h; <array> has a record, so no header without a .wio stands in for it and the cpp has to spell <array> itself.
		IWYUInfo cpp = Info("DNACalibLibTest/TestRemoveMeshCommand.cpp");
		IWYUInfo reader = Info("DNACalibLibTest/MeshDNAReader.h");
		IWYUInfo dna = Info("DNACalibLib/DNA.h");
		IWYUInfo arrayHeader = Info("ThirdParty/array");
		IWYUIncludeEntry seenReader = Sees(cpp, reader, "dnactests/commands/MeshDNAReader.h");
		cpp.Includes.Add(seenReader);
		Sees(reader, dna, "dnacalib/dna/DNA.h");
		Sees(dna, arrayHeader, "array").System = true;
		IWYUIncludeEntry external = new() { Full = arrayHeader.File, Printable = "array", System = true, Resolved = arrayHeader };
		reader.RewrittenThisPass = true;
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new() { [reader] = new IWYUMode.PlannedIncludeEdits { Removed = [dna.File] } };
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> postEditMemo = new();
		ConcurrentDictionary<IWYUInfo, HashSet<string>> asWrittenMemo = new();
		HashSet<string>? PostEditOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, plans, postEditMemo);
		HashSet<string>? AsWrittenOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, noPlans, asWrittenMemo);
		HashSet<string> kept = [reader.File];

		SortedSet<string> cleanedupIncludes = [];
		Dictionary<string, string> cleanedupIncludePaths = [];
		IWYUMode.KeepUnspelledExternalInclude(cpp, external, cleanedupIncludes, cleanedupIncludePaths, PostEditOf, kept, AsWrittenOf);
		CollectionAssert.AreEqual(new[] { "<array>" }, cleanedupIncludes.ToArray());
		Assert.AreEqual(arrayHeader.File, cleanedupIncludePaths["<array>"]);

		// Kept as written, MeshDNAReader.h still delivers it
		reader.RewrittenThisPass = false;
		postEditMemo.Clear();
		cleanedupIncludes.Clear();
		cleanedupIncludePaths.Clear();
		IWYUMode.KeepUnspelledExternalInclude(cpp, external, cleanedupIncludes, cleanedupIncludePaths, PostEditOf, kept, AsWrittenOf);
		Assert.AreEqual(0, cleanedupIncludes.Count);
	}

	private const string SdkMinWindef = "c:/sdk/shared/minwindef.h";

	// Windows.h enters minwindef.h > winnt.h in every unit entering it and winbase.h in one of two; d3d12.h is entered on its own
	private static HashSet<string> WindowsSdkInternals()
	{
		Dictionary<string, ConcurrentDictionary<string, StrongBox<int>>> graph = new()
		{
			["d:/p/Windows/MinWindows.h"] = new() { ["c:/sdk/um/windows.h"] = new(2) },
			["c:/sdk/um/windows.h"] = new() { [SdkMinWindef] = new(2), ["c:/sdk/um/winbase.h"] = new(1), ["c:/vc/include/excpt.h"] = new(2) },
			[SdkMinWindef] = new() { ["c:/sdk/um/winnt.h"] = new(2) },
			["d:/p/D3D12RHI/D3D12ThirdParty.h"] = new() { ["c:/sdk/um/d3d12.h"] = new(1) },
			["c:/sdk/um/d3d12.h"] = new() { ["c:/sdk/um/d3dcommon.h"] = new(1) },
		};
		Dictionary<string, StrongBox<int>> entered = new()
		{
			["c:/sdk/um/windows.h"] = new(2), [SdkMinWindef] = new(2), ["c:/sdk/um/winbase.h"] = new(1), ["c:/sdk/um/winnt.h"] = new(2),
			["c:/vc/include/excpt.h"] = new(2), ["c:/sdk/um/d3d12.h"] = new(1), ["c:/sdk/um/d3dcommon.h"] = new(1),
		};
		return IWYUMode.GetEnteredOnlyInside("windows.h", graph, entered, ["c:/vc/include/", "c:/sdk/"]);
	}

	[TestMethod]
	public void TestUnspelledWindowsSdkInternalIsAddedThroughTheWindowsEntry()
	{
		// WindowsOpenGLFunctions.h: -Write added bare <minwindef.h> and <windef.h>, which fail in winnt.h with "No Target Architecture"
		// outside Windows.h's setup. A need on a header Windows.h alone enters is added as the Unreal Windows entry.
		HashSet<string> internals = WindowsSdkInternals();
		CollectionAssert.AreEquivalent(new[] { SdkMinWindef, "c:/sdk/um/winnt.h" }, internals.ToArray());

		IWYUInfo cpp = Info("OpenGLDrv/WindowsOpenGLFunctions.h");
		IWYUInfo platform = Info("OpenGLDrv/OpenGLPlatform.h");
		IWYUInfo wrapper = Info("Windows/WindowsHWrapper.h");
		IWYUIncludeEntry seenPlatform = Sees(cpp, platform, "OpenGLPlatform.h");
		cpp.Includes.Add(seenPlatform);
		Sees(platform, wrapper, "Windows/WindowsHWrapper.h");
		wrapper.IncludesSeenInFile.Add(new IWYUIncludeEntry { Full = SdkMinWindef, Printable = "minwindef.h", System = true });
		IWYUIncludeEntry windowsEntry = new() { Full = wrapper.File, Printable = "Windows/WindowsHWrapper.h", Resolved = wrapper };
		IWYUIncludeEntry external = new() { Full = SdkMinWindef, Printable = "minwindef.h", System = true, WrittenThrough = internals.Contains(SdkMinWindef) ? windowsEntry : null };
		platform.RewrittenThisPass = true;
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new() { [platform] = new IWYUMode.PlannedIncludeEdits { Removed = [wrapper.File] } };
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> postEditMemo = new();
		ConcurrentDictionary<IWYUInfo, HashSet<string>> asWrittenMemo = new();
		HashSet<string>? PostEditOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, plans, postEditMemo);
		HashSet<string>? AsWrittenOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, noPlans, asWrittenMemo);
		HashSet<string> kept = [platform.File];

		SortedSet<string> cleanedupIncludes = [];
		Dictionary<string, string> cleanedupIncludePaths = [];
		IWYUMode.KeepUnspelledExternalInclude(cpp, external, cleanedupIncludes, cleanedupIncludePaths, PostEditOf, kept, AsWrittenOf);
		CollectionAssert.AreEqual(new[] { "\"Windows/WindowsHWrapper.h\"" }, cleanedupIncludes.ToArray());
		Assert.AreEqual(wrapper.File, cleanedupIncludePaths["\"Windows/WindowsHWrapper.h\""]);

		// The Windows entry itself, or a header it reaches, writes the internal as it is
		Assert.AreSame(external, IWYUMode.WrittenEntryOf(wrapper, external));
	}

	[TestMethod]
	public void TestUnspelledWindowsSdkHeaderEnteredOnItsOwnIsAddedDirectly()
	{
		// d3d12.h is entered by an Unreal header, not inside Windows.h, so a need on it is written as itself
		HashSet<string> internals = WindowsSdkInternals();
		Assert.IsFalse(internals.Contains("c:/sdk/um/d3d12.h"));
		Assert.IsFalse(internals.Contains("c:/sdk/um/winbase.h"));
		Assert.IsFalse(internals.Contains("c:/vc/include/excpt.h"));

		IWYUInfo cpp = Info("D3D12RHI/D3D12Device.h");
		IWYUInfo thirdParty = Info("D3D12RHI/D3D12ThirdParty.h");
		IWYUIncludeEntry seenThirdParty = Sees(cpp, thirdParty, "D3D12ThirdParty.h");
		cpp.Includes.Add(seenThirdParty);
		thirdParty.IncludesSeenInFile.Add(new IWYUIncludeEntry { Full = "c:/sdk/um/d3d12.h", Printable = "d3d12.h", System = true });
		IWYUIncludeEntry external = new() { Full = "c:/sdk/um/d3d12.h", Printable = "d3d12.h", System = true };
		thirdParty.RewrittenThisPass = true;
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new() { [thirdParty] = new IWYUMode.PlannedIncludeEdits { Removed = ["c:/sdk/um/d3d12.h"] } };
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> postEditMemo = new();
		ConcurrentDictionary<IWYUInfo, HashSet<string>> asWrittenMemo = new();
		HashSet<string>? PostEditOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, plans, postEditMemo);
		HashSet<string>? AsWrittenOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, noPlans, asWrittenMemo);

		SortedSet<string> cleanedupIncludes = [];
		Dictionary<string, string> cleanedupIncludePaths = [];
		IWYUMode.KeepUnspelledExternalInclude(cpp, external, cleanedupIncludes, cleanedupIncludePaths, PostEditOf, new HashSet<string> { thirdParty.File }, AsWrittenOf);
		CollectionAssert.AreEqual(new[] { "<d3d12.h>" }, cleanedupIncludes.ToArray());
	}

	[TestMethod]
	public void TestUnspelledWindowsSdkInternalIsNotAddedWhenAWindowsEntryIsKept()
	{
		// The file already includes the Unreal Windows entry, which enters minwindef.h through Windows.h, so nothing is added
		IWYUInfo cpp = Info("OpenGLDrv/WindowsOpenGLFunctions.h");
		IWYUInfo wrapper = Info("Windows/WindowsHWrapper.h");
		IWYUIncludeEntry seenWrapper = Sees(cpp, wrapper, "Windows/WindowsHWrapper.h");
		cpp.Includes.Add(seenWrapper);
		IWYUIncludeEntry windows = new() { Full = "c:/sdk/um/windows.h", Printable = "windows.h", System = true, UnrecordedIncludes = [new IWYUIncludeEntry { Full = SdkMinWindef, Printable = "minwindef.h", System = true }] };
		wrapper.IncludesSeenInFile.Add(windows);
		IWYUIncludeEntry windowsEntry = new() { Full = wrapper.File, Printable = "Windows/WindowsHWrapper.h", Resolved = wrapper };
		IWYUIncludeEntry external = new() { Full = SdkMinWindef, Printable = "minwindef.h", System = true, WrittenThrough = windowsEntry };
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> memo = new();
		HashSet<string>? ClosureOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, noPlans, memo);

		SortedSet<string> cleanedupIncludes = [];
		Dictionary<string, string> cleanedupIncludePaths = [];
		IWYUMode.KeepUnspelledExternalInclude(cpp, external, cleanedupIncludes, cleanedupIncludePaths, ClosureOf, new HashSet<string> { wrapper.File }, ClosureOf);
		Assert.AreEqual(0, cleanedupIncludes.Count);
	}

	[TestMethod]
	public void TestUnspelledExternalIsNotSuppliedByIncludeSpelledAfterItsUse()
	{
		// VideoDecoderLibVpxVP8.h spells LibVpx.h at line 11, uses vpx_codec_ctx_t from vpx_codec.h at line 20 and spells its .hpp at line 56,
		// the end of the file. The .hpp reaches vpx_codec.h through LibVpxUtil.h > LibVpx.h, but is read after the use, so the re-plan keeps LibVpx.h.
		IWYUInfo header = Info("LibVpxCodecs/Public/Video/Decoders/VideoDecoderLibVpxVP8.h");
		IWYUInfo libVpx = Info("LibVpxCodecs/Public/LibVpx.h");
		IWYUInfo hpp = Info("LibVpxCodecs/Public/Video/Decoders/VideoDecoderLibVpxVP8.hpp");
		IWYUInfo util = Info("LibVpxCodecs/Public/Video/Util/LibVpxUtil.h");
		IWYUInfo codec = Info("ThirdParty/libvpx/include/vpx_codec.h");
		Sees(header, libVpx, "LibVpx.h").Line = 11;
		Sees(header, hpp, "VideoDecoderLibVpxVP8.hpp").Line = 56;
		header.Includes.Add(new IWYUIncludeEntry { Full = hpp.File, Printable = "VideoDecoderLibVpxVP8.hpp", Resolved = hpp, RequiredBeforeLine = 38 });
		Sees(libVpx, codec, "vpx_codec.h");
		Sees(hpp, util, "Video/Util/LibVpxUtil.h");
		Sees(util, libVpx, "LibVpx.h");
		IWYUIncludeEntry external = new() { Full = codec.File, Printable = "vpx_codec.h", Resolved = codec, RequiredBeforeLine = 20, Before = [hpp.File] };
		header.UnspelledExternalIncludes = [external];
		header.RewrittenThisPass = true;
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new() { [header] = new IWYUMode.PlannedIncludeEdits { Removed = [libVpx.File] } };
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> postEditMemo = new();
		ConcurrentDictionary<IWYUInfo, HashSet<string>> asWrittenMemo = new();
		HashSet<string>? PostEditOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, plans, postEditMemo);
		HashSet<string>? AsWrittenOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, noPlans, asWrittenMemo);
		HashSet<string> kept = [hpp.File];

		string[] lines = new string[56];
		Array.Fill(lines, "");
		Dictionary<string, int> spelledLines = IWYUMode.GetSpelledIncludeLines(lines, header.IncludesSeenInFile);
		int requiredLine = IWYUMode.GetRequiredBeforeLine(external, null, spelledLines);
		Assert.AreEqual(20, requiredLine);
		HashSet<string>? spelledAfterUse = IWYUMode.GetIncludesSpelledOnOrAfter(spelledLines, requiredLine);
		CollectionAssert.AreEquivalent(new[] { hpp.File }, spelledAfterUse!.ToArray());
		Assert.IsTrue(PostEditOf(header.Includes[0])!.Contains(codec.File));

		SortedSet<string> cleanedupIncludes = [];
		Dictionary<string, string> cleanedupIncludePaths = [];
		IWYUMode.KeepUnspelledExternalInclude(header, external, cleanedupIncludes, cleanedupIncludePaths, PostEditOf, kept, AsWrittenOf, spelledAfterUse);
		CollectionAssert.AreEqual(new[] { "\"LibVpx.h\"" }, cleanedupIncludes.ToArray());
		Assert.AreEqual(libVpx.File, cleanedupIncludePaths["\"LibVpx.h\""]);

		// Spelled above the use, the .hpp would supply it
		cleanedupIncludes.Clear();
		cleanedupIncludePaths.Clear();
		IWYUMode.KeepUnspelledExternalInclude(header, external, cleanedupIncludes, cleanedupIncludePaths, PostEditOf, kept, AsWrittenOf, IWYUMode.GetIncludesSpelledOnOrAfter(spelledLines, 0));
		Assert.AreEqual(0, cleanedupIncludes.Count);
	}

	[TestMethod]
	public void TestUnspelledExternalIsNotSuppliedByAddWrittenBelowItsUse()
	{
		// ImGuiImplementation.cpp uses ImGuiContext from ThirdParty imgui.h at line 28, which it reached as written through ImGuiModule.h (line 24)
		// > ImGuiTextureHandle.h; ImGuiModule.h's rewrite drops that include. The add UnrealImGui.h reaches imgui.h but is required only at line 56,
		// so it is written below the use, supplies nothing and imgui.h is added for itself.
		IWYUInfo cpp = Info("UnrealImGui/Private/ImGuiImplementation.cpp");
		IWYUInfo module = Info("UnrealImGui/Public/ImGuiModule.h");
		IWYUInfo handle = Info("UnrealImGui/Public/ImGuiTextureHandle.h");
		IWYUInfo unrealImGui = Info("UnrealImGui/Public/UnrealImGui.h");
		IWYUInfo imgui = Info("ThirdParty/ImGuiLibrary/Include/imgui.h");
		Sees(cpp, module, "ImGuiModule.h").Line = 24;
		Sees(module, handle, "ImGuiTextureHandle.h");
		Sees(handle, imgui, "imgui.h");
		Sees(unrealImGui, imgui, "imgui.h");
		IWYUIncludeEntry add = new() { Full = unrealImGui.File, Printable = "UnrealImGui.h", Resolved = unrealImGui, RequiredBeforeLine = 56 };
		cpp.Includes.Add(add);
		IWYUIncludeEntry external = new() { Full = imgui.File, Printable = "imgui.h", Resolved = imgui, RequiredBeforeLine = 28 };
		cpp.UnspelledExternalIncludes = [external];
		module.RewrittenThisPass = true;
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new() { [module] = new IWYUMode.PlannedIncludeEdits { Removed = [handle.File] } };
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> postEditMemo = new();
		ConcurrentDictionary<IWYUInfo, HashSet<string>> asWrittenMemo = new();
		HashSet<string>? PostEditOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, plans, postEditMemo);
		HashSet<string>? AsWrittenOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, noPlans, asWrittenMemo);
		HashSet<string> kept = [add.Full];
		Assert.IsTrue(PostEditOf(add)!.Contains(imgui.File));
		Assert.IsFalse(PostEditOf(cpp.IncludesSeenInFile[0])!.Contains(imgui.File));

		string[] lines = new string[56];
		Array.Fill(lines, "");
		Dictionary<string, int> spelledLines = IWYUMode.GetSpelledIncludeLines(lines, cpp.IncludesSeenInFile);
		const int CodeLine = 26;
		bool IsWrittenAbove(IWYUIncludeEntry excuser) => IWYUMode.IsPlacedAboveRequiredLine(excuser, spelledLines.GetValueOrDefault(excuser.Full), external, CodeLine);
		HashSet<string>? readAfterUse = IWYUMode.GetIncludesReadAfterUse(cpp, spelledLines, external.RequiredBeforeLine, kept, IsWrittenAbove);
		CollectionAssert.AreEquivalent(new[] { add.Full }, readAfterUse!.ToArray());
		Assert.AreEqual(0, IWYUMode.GetIncludesSpelledOnOrAfter(spelledLines, external.RequiredBeforeLine)!.Count, "only the add is read after the use");

		SortedSet<string> cleanedupIncludes = [];
		Dictionary<string, string> cleanedupIncludePaths = [];
		IWYUMode.KeepUnspelledExternalInclude(cpp, external, cleanedupIncludes, cleanedupIncludePaths, PostEditOf, kept, AsWrittenOf, readAfterUse);
		CollectionAssert.AreEqual(new[] { "\"imgui.h\"" }, cleanedupIncludes.ToArray());
		Assert.AreEqual(imgui.File, cleanedupIncludePaths["\"imgui.h\""]);

		// Required above the use, the add is written above it and supplies it
		add.RequiredBeforeLine = 20;
		readAfterUse = IWYUMode.GetIncludesReadAfterUse(cpp, spelledLines, external.RequiredBeforeLine, kept, IsWrittenAbove);
		Assert.AreEqual(0, readAfterUse!.Count);
		cleanedupIncludes.Clear();
		cleanedupIncludePaths.Clear();
		IWYUMode.KeepUnspelledExternalInclude(cpp, external, cleanedupIncludes, cleanedupIncludePaths, PostEditOf, kept, AsWrittenOf, readAfterUse);
		Assert.AreEqual(0, cleanedupIncludes.Count);

		// A need the file does not keep is never read after the use; it is not written at all
		add.RequiredBeforeLine = 56;
		Assert.AreEqual(0, IWYUMode.GetIncludesReadAfterUse(cpp, spelledLines, external.RequiredBeforeLine, new HashSet<string>(), IsWrittenAbove)!.Count);
	}

	[TestMethod]
	public void TestAddDeliveredByAnotherAddIsNotWritten()
	{
		// ImGuiImplementation.cpp adds imgui.h for itself at line 28, and also imconfig.h and assert.h, which imgui.h includes itself (line 59 and 85).
		// assert.h is written before imgui.h (its Before row); imgui.h delivers it in its own order, so only imgui.h is written.
		IWYUIncludeEntry imgui = new() { Full = "ThirdParty/imgui.h", Printable = "imgui.h", RequiredBeforeLine = 28 };
		IWYUIncludeEntry imconfig = new() { Full = "ThirdParty/imconfig.h", Printable = "imconfig.h", RequiredBeforeLine = 28, Before = ["Private/imgui.cpp"] };
		IWYUIncludeEntry assert = new() { Full = "ucrt/assert.h", Printable = "assert.h", System = true, RequiredBeforeLine = 28, Before = [imgui.Full, "Private/imgui.cpp"] };
		IWYUIncludeEntry unrealImGui = new() { Full = "Public/UnrealImGui.h", Printable = "UnrealImGui.h", RequiredBeforeLine = 56 };
		Dictionary<string, HashSet<string>> closures = new()
		{
			[imgui.Full] = [imconfig.Full, assert.Full],
			[unrealImGui.Full] = [imgui.Full, imconfig.Full, assert.Full],
			["Private/imgui.cpp"] = [imgui.Full, imconfig.Full, assert.Full],
		};
		Dictionary<string, int> written = new() { [imgui.Full] = 28, [imconfig.Full] = 28, [assert.Full] = 28, [unrealImGui.Full] = 56, ["Private/imgui.cpp"] = 56 };
		HashSet<string>? ClosureOf(string full) => closures.GetValueOrDefault(full);
		int WrittenLineOf(string full) => written.GetValueOrDefault(full);
		List<(IWYUIncludeEntry Entry, int Line, int Block)> adds = [(imconfig, 28, 1), (assert, 28, 1), (imgui, 28, 1), (unrealImGui, 56, 0)];
		List<(string Delivered, string Supplier)> delivered = IWYUMode.GetAddsDeliveredByWrittenIncludes(adds, [], ClosureOf, WrittenLineOf);
		CollectionAssert.AreEqual(new[] { (imconfig.Full, imgui.Full), (assert.Full, imgui.Full) }, delivered.ToArray(), "UnrealImGui.h is written below, in another block");

		// Another block never delivers it, nor does an add written lower
		adds = [(imconfig, 28, 1), (imgui, 28, 2)];
		Assert.AreEqual(0, IWYUMode.GetAddsDeliveredByWrittenIncludes(adds, [], ClosureOf, WrittenLineOf).Count);
		adds = [(imconfig, 20, 1), (imgui, 28, 1)];
		Assert.AreEqual(0, IWYUMode.GetAddsDeliveredByWrittenIncludes(adds, [], ClosureOf, WrittenLineOf).Count);

		// A kept include the add precedes, written above the supplier without delivering the add, keeps it
		written["Private/imgui.cpp"] = 24;
		closures.Remove("Private/imgui.cpp");
		adds = [(imconfig, 28, 1), (imgui, 28, 1)];
		Assert.AreEqual(0, IWYUMode.GetAddsDeliveredByWrittenIncludes(adds, [], ClosureOf, WrittenLineOf).Count);

		// Two adds that reach each other: only one is dropped
		closures[imconfig.Full] = [imgui.Full];
		imconfig.Before = [];
		adds = [(imconfig, 28, 1), (imgui, 28, 1)];
		CollectionAssert.AreEqual(new[] { (imconfig.Full, imgui.Full) }, IWYUMode.GetAddsDeliveredByWrittenIncludes(adds, [], ClosureOf, WrittenLineOf).ToArray());
	}

	[TestMethod]
	public void TestAddDeliveredByIncludeKeptForDependentsIsNotWritten()
	{
		// RtAudio.h spells AudioCaptureCore.h at line 4, kept for its dependents, and needs HAL/Platform.h before line 6, which AudioCaptureCore.h
		// reaches through CoreMinimal.h > CoreTypes.h. The kept spelling already delivers it above the use, so Platform.h is not added.
		IWYUIncludeEntry platform = new() { Full = "Core/Public/HAL/Platform.h", Printable = "HAL/Platform.h", RequiredBeforeLine = 6 };
		IWYUIncludeEntry audioCaptureCore = new() { Full = "AudioCaptureCore/Public/AudioCaptureCore.h", Printable = "AudioCaptureCore.h" };
		Dictionary<string, HashSet<string>> closures = new() { [audioCaptureCore.Full] = ["Core/Public/CoreMinimal.h", "Core/Public/CoreTypes.h", platform.Full] };
		Dictionary<string, int> written = new() { [platform.Full] = 6, [audioCaptureCore.Full] = 4 };
		HashSet<string>? ClosureOf(string full) => closures.GetValueOrDefault(full);
		int WrittenLineOf(string full) => written.GetValueOrDefault(full);
		List<(IWYUIncludeEntry Entry, int Line, int Block)> adds = [(platform, 6, 0)];
		CollectionAssert.AreEqual(new[] { (platform.Full, audioCaptureCore.Full) }, IWYUMode.GetAddsDeliveredByWrittenIncludes(adds, [(audioCaptureCore, 4, 0)], ClosureOf, WrittenLineOf).ToArray());

		// Spelled at or below the add's line, or in another block, it does not deliver the add in time
		Assert.AreEqual(0, IWYUMode.GetAddsDeliveredByWrittenIncludes(adds, [(audioCaptureCore, 6, 0)], ClosureOf, WrittenLineOf).Count);
		Assert.AreEqual(0, IWYUMode.GetAddsDeliveredByWrittenIncludes(adds, [(audioCaptureCore, 4, 1)], ClosureOf, WrittenLineOf).Count);

		// A kept include the add precedes, written above the kept spelling without delivering the add, keeps it
		platform.Before = ["Core/Public/Windows/MinWindows.h"];
		written["Core/Public/Windows/MinWindows.h"] = 2;
		Assert.AreEqual(0, IWYUMode.GetAddsDeliveredByWrittenIncludes(adds, [(audioCaptureCore, 4, 0)], ClosureOf, WrittenLineOf).Count);

		// A kept spelling whose closure misses the add delivers nothing
		platform.Before = [];
		closures[audioCaptureCore.Full] = ["Core/Public/CoreMinimal.h"];
		Assert.AreEqual(0, IWYUMode.GetAddsDeliveredByWrittenIncludes(adds, [(audioCaptureCore, 4, 0)], ClosureOf, WrittenLineOf).Count);
	}

	[TestMethod]
	public void TestAddNeededAtTheMatchingHeaderIsNotDeliveredByAnAddWrittenBelowIt()
	{
		// D3D12WorkGraph.cpp needs D3D12CommandList.h before line 3, where its matching header is spelled, and adds D3D12Device.h, whose closure
		// holds it. Every add is written below the matching header, so Device.h cannot deliver it in time: CommandList.h is added in pass 1, as
		// the confirm round, with Device.h spelled at line 6, keeps it too
		IWYUIncludeEntry commandList = new() { Full = "D3D12RHI/Private/D3D12CommandList.h", Printable = "D3D12CommandList.h", RequiredBeforeLine = 3 };
		IWYUIncludeEntry device = new() { Full = "D3D12RHI/Private/D3D12Device.h", Printable = "D3D12Device.h", RequiredBeforeLine = 3 };
		Dictionary<string, HashSet<string>> closures = new() { [device.Full] = [commandList.Full] };
		Dictionary<string, int> written = new() { [commandList.Full] = 3, [device.Full] = 3 };
		HashSet<string>? ClosureOf(string full) => closures.GetValueOrDefault(full);
		int WrittenLineOf(string full) => written.GetValueOrDefault(full);
		List<(IWYUIncludeEntry Entry, int Line, int Block)> adds = [(device, 3, 0), (commandList, 3, 0)];
		Assert.AreEqual(0, IWYUMode.GetAddsDeliveredByWrittenIncludes(adds, [], ClosureOf, WrittenLineOf, matchingHeaderLine: 3).Count);
		Assert.AreEqual(0, IWYUMode.GetAddsDeliveredByWrittenIncludes([(commandList, 3, 0)], [(device, 6, 0)], ClosureOf, WrittenLineOf, matchingHeaderLine: 3).Count);

		// Needed below the matching header, an add written above that line delivers it in pass 1 as its spelling does in the confirm round
		List<(IWYUIncludeEntry Entry, int Line, int Block)> lowerAdds = [(device, 4, 0), (commandList, 5, 0)];
		CollectionAssert.AreEqual(new[] { (commandList.Full, device.Full) }, IWYUMode.GetAddsDeliveredByWrittenIncludes(lowerAdds, [], ClosureOf, WrittenLineOf, matchingHeaderLine: 3).ToArray());
		CollectionAssert.AreEqual(new[] { (commandList.Full, device.Full) }, IWYUMode.GetAddsDeliveredByWrittenIncludes([(commandList, 5, 0)], [(device, 4, 0)], ClosureOf, WrittenLineOf, matchingHeaderLine: 3).ToArray());
	}

	[TestMethod]
	public void TestSupplierBranchAddDeliveredByAnotherAddIsNotWritten()
	{
		// ImGuiImplementation.cpp needs assert.h before line 28 and got it as written through the include at line 24 in its WITH_EDITOR branch
		// (block 2), so assert.h goes into that branch right after line 24. imgui.h, an unspelled external added for itself before line 28 in the
		// same branch, includes assert.h, so the branch add is read through imgui.h as an unconditional add there is.
		const int EditorBlock = 2;
		IWYUMode.ConditionalIncludePlacement supplierBranch = new(23, EditorBlock, "WITH_EDITOR", [], []);
		Assert.AreEqual((int?)EditorBlock, IWYUMode.GetDeliverableAddBlock(28, supplierBranch, false, 0));
		Assert.AreEqual((int?)EditorBlock, IWYUMode.GetDeliverableAddBlock(28, null, false, EditorBlock), "an unconditional add is in its added block");

		IWYUIncludeEntry imgui = new() { Full = "ThirdParty/imgui.h", Printable = "imgui.h", RequiredBeforeLine = 28 };
		IWYUIncludeEntry assert = new() { Full = "ucrt/assert.h", Printable = "assert.h", System = true, RequiredBeforeLine = 28, Before = ["Private/imgui.cpp"] };
		Dictionary<string, HashSet<string>> closures = new() { [imgui.Full] = [assert.Full, "ThirdParty/imconfig.h"] };
		Dictionary<string, int> written = new() { [imgui.Full] = 28, [assert.Full] = 28, ["Private/imgui.cpp"] = 56 };
		HashSet<string>? ClosureOf(string full) => closures.GetValueOrDefault(full);
		int WrittenLineOf(string full) => written.GetValueOrDefault(full);
		List<(IWYUIncludeEntry Entry, int Line, int Block)> adds = [(assert, 28, EditorBlock), (imgui, 28, EditorBlock)];
		CollectionAssert.AreEqual(new[] { (assert.Full, imgui.Full) }, IWYUMode.GetAddsDeliveredByWrittenIncludes(adds, [], ClosureOf, WrittenLineOf).ToArray());

		// One written at or below its line, one opening its own group, or one with other placements is never a candidate
		Assert.IsNull(IWYUMode.GetDeliverableAddBlock(24, supplierBranch, false, EditorBlock));
		IWYUMode.ConditionElement editor = new(EditorBlock, ["#if WITH_EDITOR"]);
		Assert.IsNull(IWYUMode.GetDeliverableAddBlock(28, supplierBranch with { Opened = [editor] }, false, EditorBlock));
		Assert.IsNull(IWYUMode.GetDeliverableAddBlock(28, supplierBranch, true, EditorBlock));
		Assert.IsNull(IWYUMode.GetDeliverableAddBlock(28, supplierBranch with { Anchor = IWYUMode.AfterIncludeBlockAnchor }, false, EditorBlock));

		// An add in another block does not deliver the branch add
		adds = [(assert, 28, EditorBlock), (imgui, 28, 0)];
		Assert.AreEqual(0, IWYUMode.GetAddsDeliveredByWrittenIncludes(adds, [], ClosureOf, WrittenLineOf).Count);
	}

	[TestMethod]
	public void TestUnspelledExternalWithoutRecordSuppliesWhatTheGraphsShowItIncluding()
	{
		// ImGuiImplementation.cpp may add ThirdParty imgui.h, which has no record; the include graphs show it including assert.h (> corecrt.h)
		// and imconfig.h, so its closure as an add holds them, in planning (seen closure) and once the pass is written (closure after edits)
		IWYUInfo cpp = Info("UnrealImGui/Private/ImGuiImplementation.cpp");
		const string Imgui = "d:/p/ThirdParty/ImGuiLibrary/Include/imgui.h";
		const string Imconfig = "d:/p/ThirdParty/ImGuiLibrary/Include/imconfig.h";
		const string AssertH = "c:/sdk/ucrt/assert.h";
		const string Corecrt = "c:/sdk/ucrt/corecrt.h";
		IWYUIncludeEntry external = new() { Full = Imgui, Printable = "imgui.h", RequiredBeforeLine = 28 };
		cpp.UnspelledExternalIncludes = [external];
		Dictionary<string, IWYUInfo> infos = new() { [cpp.File] = cpp };
		Dictionary<string, ConcurrentDictionary<string, StrongBox<int>>> graph = new()
		{
			[Imgui] = new() { [AssertH] = new(1), [Imconfig] = new(1) },
			[AssertH] = new() { [Corecrt] = new(1) },
		};
		Assert.IsNull(IWYUMode.SeenClosureOf(external, false));

		external.UnrecordedIncludes = IWYUMode.ResolveUnrecordedIncludes(graph, EnteredByOneUnit(graph), infos).GetValueOrDefault(Imgui);
		Assert.IsNotNull(external.UnrecordedIncludes);
		IWYUMode.CalculateUnrecordedSeenClosures(cpp, false);
		string[] reached = [AssertH, Imconfig, Corecrt];
		CollectionAssert.IsSubsetOf(reached, IWYUMode.SeenClosureOf(external, false)!.ToArray());
		CollectionAssert.IsSubsetOf(reached, IWYUMode.GetKeptCarrierClosure(external, false, null, _ => null)!.ToArray());

		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> memo = new();
		CollectionAssert.IsSubsetOf(reached, IWYUMode.ClosureAfterEditsOf(external, noPlans, memo)!.ToArray());
	}

	// SCineAssemblyPropertyEditor.cpp names FModuleManager and spells AssetRegistry/AssetRegistryModule.h (line 5) above Modules/ModuleManager.h (line 6).
	// The carrier reaches ModuleManager.h through its record when one is loaded, else through the include graph.
	private static (IWYUIncludeEntry Need, IWYUIncludeEntry Recorded, IWYUIncludeEntry Unrecorded, IWYUInfo CarrierRecord) ModuleManagerBehindAssetRegistryModule()
	{
		IWYUInfo moduleManager = Info("Runtime/Core/Public/Modules/ModuleManager.h");
		IWYUInfo carrierRecord = Info("Runtime/AssetRegistry/Public/AssetRegistry/AssetRegistryModule.h");
		Sees(carrierRecord, moduleManager, "Modules/ModuleManager.h");
		carrierRecord.SeenTransitiveIncludes = [moduleManager.File];
		IWYUIncludeEntry need = new() { Full = moduleManager.File, Printable = "Modules/ModuleManager.h", Resolved = moduleManager };
		IWYUIncludeEntry recorded = new() { Full = carrierRecord.File, Printable = "AssetRegistry/AssetRegistryModule.h", Resolved = carrierRecord };
		IWYUIncludeEntry unrecorded = new() { Full = carrierRecord.File, Printable = "AssetRegistry/AssetRegistryModule.h", UnrecordedSeenClosure = ([moduleManager.File], []) };
		return (need, recorded, unrecorded, carrierRecord);
	}

	[TestMethod]
	public void TestSpelledNeedStaysWhateverItsCarrierReaches()
	{
		(IWYUIncludeEntry need, IWYUIncludeEntry recorded, IWYUIncludeEntry unrecorded, _) = ModuleManagerBehindAssetRegistryModule();
		Dictionary<string, int> spelled = new() { [recorded.Full] = 5, [need.Full] = 6 };
		Dictionary<string, int> unspelled = new() { [recorded.Full] = 5 };

		foreach (IWYUIncludeEntry carrier in new[] { recorded, unrecorded })
		{
			Assert.IsNull(IWYUMode.FindClosureExcuser(need, [carrier], spelled, false, null, _ => true));
			Assert.IsNull(IWYUMode.FindClosureExcuser(need, [carrier, need], spelled, false, null, _ => true));
			Assert.AreSame(carrier, IWYUMode.FindClosureExcuser(need, [carrier], spelled, true, null, _ => true));
			// Not spelled, the carrier spares adding it
			Assert.AreSame(carrier, IWYUMode.FindClosureExcuser(need, [carrier], unspelled, false, null, _ => true));
			Assert.IsNull(IWYUMode.FindClosureExcuser(need, [carrier], unspelled, false, null, _ => false));
		}
		Assert.IsFalse(IWYUMode.IsClosureExcusable(need, spelled, false));
		Assert.IsTrue(IWYUMode.IsClosureExcusable(need, spelled, true));
		Assert.IsTrue(IWYUMode.IsClosureExcusable(need, unspelled, false));
	}

	[TestMethod]
	public void TestExcuseIsTheSameForEveryUpdateScopeAndLoadedRecordSet()
	{
		// With the carrier's text unchanged, neither loading its record nor rewriting it this run changes the answer
		(IWYUIncludeEntry need, IWYUIncludeEntry recorded, IWYUIncludeEntry unrecorded, IWYUInfo carrierRecord) = ModuleManagerBehindAssetRegistryModule();
		Dictionary<string, int> spelled = new() { [recorded.Full] = 5, [need.Full] = 6 };
		Dictionary<string, int> unspelled = new() { [recorded.Full] = 5 };
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> unchanged = new() { [carrierRecord] = new IWYUMode.PlannedIncludeEdits() };

		List<bool> spelledExcused = [];
		List<bool> unspelledExcused = [];
		foreach (IWYUIncludeEntry carrier in new[] { recorded, unrecorded })
		{
			foreach (bool carrierRewritten in new[] { false, true })
			{
				carrierRecord.RewrittenThisPass = carrierRewritten;
				ConcurrentDictionary<IWYUInfo, HashSet<string>> memo = new();
				foreach (Func<IWYUIncludeEntry, HashSet<string>?>? postEditClosureOf in new Func<IWYUIncludeEntry, HashSet<string>?>?[] { null, include => IWYUMode.ClosureAfterEditsOf(include, unchanged, memo) })
				{
					spelledExcused.Add(IWYUMode.FindClosureExcuser(need, [carrier], spelled, false, postEditClosureOf, _ => true) != null);
					unspelledExcused.Add(IWYUMode.FindClosureExcuser(need, [carrier], unspelled, false, postEditClosureOf, _ => true) != null);
				}
			}
		}
		Assert.IsTrue(spelledExcused.All(excused => !excused));
		Assert.IsTrue(unspelledExcused.All(excused => excused));
	}

	[TestMethod]
	public void TestWriteExcuseFollowsTheCarriersEditsAndReplanningChangesNothing()
	{
		(IWYUIncludeEntry need, IWYUIncludeEntry carrier, _, IWYUInfo carrierRecord) = ModuleManagerBehindAssetRegistryModule();
		Dictionary<string, int> unspelled = new() { [carrier.Full] = 5 };
		carrierRecord.Projected = true;
		carrierRecord.RewrittenThisPass = true;
		// An unspelled need is added unless excused; a spelled one is removed if excused
		static bool Changes(bool isSpelled, IWYUIncludeEntry? excuser) => isSpelled ? excuser != null : excuser == null;

		// The same run strips ModuleManager.h from the carrier, so the write no longer lets it stand in and the cpp adds ModuleManager.h
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> strips = new() { [carrierRecord] = new IWYUMode.PlannedIncludeEdits { Removed = [need.Full] } };
		ConcurrentDictionary<IWYUInfo, HashSet<string>> memo = new();
		Assert.AreSame(carrier, IWYUMode.FindClosureExcuser(need, [carrier], unspelled, false, null, _ => true));
		IWYUIncludeEntry? written = IWYUMode.FindClosureExcuser(need, [carrier], unspelled, false, include => IWYUMode.ClosureAfterEditsOf(include, strips, memo), _ => true);
		Assert.IsTrue(Changes(false, written));

		// Replanned on the written text: the carrier no longer has it and the cpp spells it, so nothing changes
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		carrierRecord.IncludesSeenInFile.Clear();
		carrierRecord.SeenTransitiveIncludes = [];
		carrierRecord.RewrittenThisPass = false;
		Dictionary<string, int> spelled = new() { [carrier.Full] = 5, [need.Full] = 6 };
		Assert.IsFalse(Changes(true, IWYUMode.FindClosureExcuser(need, [carrier], spelled, false, null, _ => true)));
		Assert.IsFalse(Changes(true, IWYUMode.FindClosureExcuser(need, [carrier], spelled, false, include => IWYUMode.ClosureAfterEditsOf(include, noPlans, new()), _ => true)));

		// The same run adds ModuleManager.h to the carrier that lacks it: the closure it was seen with does not reach it, so the cpp adds it too and
		// on the written text it is a spelled need that stays
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> adds = new() { [carrierRecord] = new IWYUMode.PlannedIncludeEdits { Added = [need.Full] } };
		carrierRecord.RewrittenThisPass = true;
		written = IWYUMode.FindClosureExcuser(need, [carrier], unspelled, false, include => IWYUMode.ClosureAfterEditsOf(include, adds, new()), _ => true);
		Assert.IsTrue(Changes(false, written));
		Sees(carrierRecord, need.Resolved, "Modules/ModuleManager.h");
		carrierRecord.SeenTransitiveIncludes = [need.Full];
		carrierRecord.RewrittenThisPass = false;
		Assert.IsFalse(Changes(true, IWYUMode.FindClosureExcuser(need, [carrier], spelled, false, null, _ => true)));
		Assert.IsFalse(Changes(true, IWYUMode.FindClosureExcuser(need, [carrier], spelled, false, include => IWYUMode.ClosureAfterEditsOf(include, noPlans, new()), _ => true)));
	}

	[TestMethod]
	public void TestOnlyMovesLeaveTheIncludeSetUnchanged()
	{
		HashSet<string> moved = ["\"Pawn.h\""];
		Assert.IsTrue(IWYUMode.IsMoveOnly(["\"Pawn.h\""], ["\"Pawn.h\""], moved));
		Assert.IsFalse(IWYUMode.IsMoveOnly(["\"Pawn.h\"", "\"Actor.h\""], ["\"Pawn.h\""], moved));
		Assert.IsFalse(IWYUMode.IsMoveOnly(["\"Pawn.h\""], ["\"Pawn.h\"", "\"World.h\""], moved));
		Assert.IsFalse(IWYUMode.IsMoveOnly(["\"Actor.h\""], [], null));
	}

	[TestMethod]
	public void TestAddsSlotInBeforeTheFirstLaterLineWithoutSortingTheRest()
	{
		SortedSet<string> adds = ["#include \"A.h\"", "#include \"B.h\"", "#include \"Z.h\""];
		List<string> lines = [];
		IWYUMode.SlotInBefore(adds, "#include \"M.h\"", lines);
		lines.Add("#include \"M.h\"");
		IWYUMode.SlotInBefore(adds, "#include \"C.h\"", lines);
		lines.Add("#include \"C.h\"");
		IWYUMode.SlotInBefore(adds, "#include <atomic>", lines);
		lines.Add("#include <atomic>");
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "#include \"B.h\"", "#include \"M.h\"", "#include \"C.h\"", "#include \"Z.h\"", "#include <atomic>" }, lines);
		Assert.AreEqual(0, adds.Count);
	}

	private const string CharacterLine = "#include \"GameFramework/Character.h\"";
	private const string MovementLine = "#include \"GameFramework/CharacterMovementComponent.h\"";

	[TestMethod]
	public void TestHeldAddSlotsInOnlyAfterTheLineItFollows()
	{
		SortedSet<string> adds = [CharacterLine, MovementLine];
		List<string> lines = [];
		IWYUMode.SlotInBefore(adds, "#include \"GameFramework/Pawn.h\"", lines, line => line == CharacterLine && adds.Contains(MovementLine));
		CollectionAssert.AreEqual(new[] { MovementLine, CharacterLine }, lines);

		adds = ["#include \"A.h\""];
		lines = [];
		bool followedLineWritten = false;
		IWYUMode.SlotInBefore(adds, "#include \"M.h\"", lines, _ => !followedLineWritten);
		lines.Add("#include \"M.h\"");
		followedLineWritten = true;
		IWYUMode.SlotInBefore(adds, "#include \"N.h\"", lines, _ => !followedLineWritten);
		lines.Add("#include \"N.h\"");
		CollectionAssert.AreEqual(new[] { "#include \"M.h\"", "#include \"A.h\"", "#include \"N.h\"" }, lines);
	}

	private static int SlotAnchor(string[] lines, string add, int end, int lowest, out bool inGroup, Func<int, bool>? isRemoved = null)
	{
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		return IWYUMode.GetIncludeSlotAnchor(lines, blocks, parents, add, end, blocks[end], lowest, isRemoved ?? (_ => false), out inGroup);
	}

	// SocketsBSD.h, MovieSceneMaterialParameterCollectionSystem.cpp: a need entered before Add.h, written above its use at line 11, is excused by a
	// spelled include. The include order slots Add.h above that excuser, which the next run then sees as not excusing the need.
	[TestMethod]
	public void TestAddBoundingAnExcusedNeedIsHeldBelowTheSpelledExcuserInItsBlock()
	{
		string[] lines =
		[
			"#pragma once",
			"",
			"#include \"A.h\"",
			"#include \"Excuser.h\"",
			"#include \"Z.h\"",
			"",
			"#if WITH_X",
			"#include \"Nested.h\"",
			"#endif",
			"",
			"void Use();",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out _);
		int BlockAt(int line) => blocks[Math.Min(line, lines.Length) - 1];
		const string Add = "d:/p/Add.h";
		Assert.AreEqual(2, SlotAnchor(lines, "#include \"Add.h\"", 4, 0, out _));

		Dictionary<string, int> floors = [];
		Assert.IsTrue(IWYUMode.HoldAddsBelowExcuser(4, BlockAt(4), [(Add, 11)], BlockAt, floors));
		Assert.AreEqual(3, floors[Add]);
		Assert.AreEqual(3, SlotAnchor(lines, "#include \"Add.h\"", 4, floors[Add], out _));

		// An add written at or above the excuser's line is not one the excuse took below it
		floors.Clear();
		Assert.IsTrue(IWYUMode.HoldAddsBelowExcuser(4, BlockAt(4), [(Add, 3)], BlockAt, floors));
		Assert.AreEqual(0, floors.Count);

		// Excused by the include inside the #if, the add written outside it has no slot below the excuser, so the excuse does not hold
		Assert.IsFalse(IWYUMode.HoldAddsBelowExcuser(8, BlockAt(8), [(Add, 11)], BlockAt, floors));
		Assert.AreEqual(0, floors.Count);
	}

	// ActorPrimitiveColorHandler.h: the records keep UObject/ObjectMacros.h as written, the route to the needs it excuses. The include order slots
	// the add Internationalization/Text.h, which enters those needs too, above it, so the next run's records no longer keep it and remove it.
	[TestMethod]
	public void TestAddEnteringANeedAKeptAsWrittenIncludeExcusesIsHeldBelowIt()
	{
		string[] lines =
		[
			"#pragma once",
			"",
			"#include \"A.h\"",
			"#include \"Excuser.h\"",
			"#include \"Z.h\"",
			"",
			"#if WITH_X",
			"#include \"Nested.h\"",
			"#endif",
			"",
			"void Use();",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out _);
		const string Add = "d:/p/Add.h";
		Dictionary<string, int> spelled = new() { ["d:/p/Excuser.h"] = 4, ["d:/p/Nested.h"] = 8 };
		Dictionary<string, List<string>> keptAsWrittenExcuses = new() { ["d:/p/Excuser.h"] = ["d:/p/Need.h"] };
		Assert.AreEqual(2, SlotAnchor(lines, "#include \"Add.h\"", 4, 0, out _));

		Dictionary<string, int> floors = [];
		IWYUMode.HoldAddsBelowKeptAsWrittenExcusers(keptAsWrittenExcuses, spelled, blocks, Add, ["d:/p/Need.h"], 11, blocks[3], floors);
		Assert.AreEqual(3, floors[Add]);
		Assert.AreEqual(3, SlotAnchor(lines, "#include \"Add.h\"", 4, floors[Add], out _));

		// An add not entering the excused needs, required at or above the include, or written in another block is not held
		floors.Clear();
		IWYUMode.HoldAddsBelowKeptAsWrittenExcusers(keptAsWrittenExcuses, spelled, blocks, Add, ["d:/p/Other.h"], 11, blocks[3], floors);
		IWYUMode.HoldAddsBelowKeptAsWrittenExcusers(keptAsWrittenExcuses, spelled, blocks, Add, ["d:/p/Need.h"], 4, blocks[3], floors);
		IWYUMode.HoldAddsBelowKeptAsWrittenExcusers(keptAsWrittenExcuses, spelled, blocks, Add, ["d:/p/Need.h"], 11, blocks[7], floors);
		Assert.AreEqual(0, floors.Count);
	}

	// AudioModulationSlateIMWidget.cpp: every include after the matching one sits in the #if around all code
	private static readonly string[] s_wholeFileConditionalLines =
	[
		"// Copyright Epic Games, Inc. All Rights Reserved.",
		"",
		"#include \"AudioModulationSlateIMWidget.h\"",
		"",
		"#if WITH_AUDIOMODULATION",
		"",
		"#include \"AudioModulation.h\"",
		"#include \"Engine/Engine.h\"",
		"#include \"SoundModulationParameter.h\"",
		"",
		"void F() {}",
		"#endif",
	];

	[TestMethod]
	public void TestAddSlotsIntoTheSortedGroupInsideTheWholeFileConditional()
	{
		string[] lines = s_wholeFileConditionalLines;
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		Assert.AreEqual(blocks[4], codeBlock);
		int groupEnd = IWYUMode.GetNormalIncludeGroupEnd(lines, blocks, parents, codeBlock, 2, 4, 10, _ => false);
		Assert.AreEqual(8, groupEnd);

		Assert.AreEqual(6, SlotAnchor(lines, "#include \"Containers/Array.h\"", groupEnd, 2, out bool inGroup));
		Assert.IsTrue(inGroup);
		Assert.AreEqual(5, SlotAnchor(lines, "#include \"Abc.h\"", groupEnd, 2, out _));
		Assert.AreEqual(8, SlotAnchor(lines, "#include \"Widgets/SBox.h\"", groupEnd, 2, out _));
		Assert.AreEqual(7, SlotAnchor(lines, "#include \"Containers/Array.h\"", groupEnd, 2, out _, index => index == 7));
	}

	[TestMethod]
	public void TestAddInAnUnsortedGroupTakesTheLatestPlaceWithTheFewestIncludesOutOfOrder()
	{
		string[] lines = ["#include \"Z.h\"", "#include \"A.h\"", "#include \"M.h\""];
		Assert.AreEqual(1, SlotAnchor(lines, "#include \"B.h\"", 2, -1, out bool inGroup));
		Assert.IsTrue(inGroup);
		Assert.AreEqual(2, SlotAnchor(lines, "#include \"Zz.h\"", 2, -1, out _));
	}

	// LevelStreamingProfilingSubsystem.cpp: Engine/World.h is added unconditionally while its copies sit in branches the build did not take
	private static readonly string[] s_untakenBranchCopyLines =
	[
		"#include \"ProfilingDebugging/LevelStreamingProfilingSubsystem.h\"",
		"",
		"#include \"Engine/Level.h\"",
		"",
		"#if !WITH_EDITOR",
		"#include \"Engine/World.h\"",
		"#endif",
		"",
		"#include UE_INLINE_GENERATED_CPP_BY_NAME(LevelStreamingProfilingSubsystem)",
		"",
		"void F() { UWorld* World = nullptr; }",
		"",
		"#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_6",
		"#include \"Engine/World.h\"",
		"#endif",
	];

	[TestMethod]
	public void TestUnconditionalAddRemovesItsCopiesFromIncludeOnlyBranchesTheBuildDidNotTake()
	{
		string[] lines = s_untakenBranchCopyLines;
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int addBound = IWYUMode.GetRequiredIncludeAnchor(lines, 11) + 1;
		Assert.IsTrue(IWYUMode.IsIncludeOnlyBranch(lines, blocks, parents, blocks[5]));
		Assert.IsTrue(IWYUMode.IsBranchCopyOfUnconditionalAdd(lines, blocks, parents, 5, 0, addBound));
		Assert.IsTrue(IWYUMode.IsBranchCopyOfUnconditionalAdd(lines, blocks, parents, 13, 0, addBound));

		// The emptied branches go with their copies, so the next run finds nothing left to edit
		CollectionAssert.AreEqual(new[] { lines[0], lines[1], lines[2], lines[3], lines[8], lines[9], lines[10], lines[11] }, RemoveIncludeLines(lines, lines[5]));

		Assert.IsFalse(IWYUMode.IsBranchCopyOfUnconditionalAdd(lines, blocks, parents, 2, 0, addBound));
		Assert.IsFalse(IWYUMode.IsBranchCopyOfUnconditionalAdd(lines, blocks, parents, 5, blocks[13], addBound));
		// Written below code that the branch's copy came before, the add would come too late for that code where the branch is taken
		Assert.IsFalse(IWYUMode.IsBranchCopyOfUnconditionalAdd(lines, blocks, parents, 5, 0, 12));
	}

	// ImGuiImplementation.cpp: <HAL/Platform.h> on line 5 is the line the need "HAL/Platform.h" keeps, not a second spelling added before its use
	[TestMethod]
	public void TestNeedIsKeptAsTheFileSpellsTheSameHeader()
	{
		IWYUInfo file = Info("ImGuiImplementation.cpp");
		IWYUInfo platform = Info("HAL/Platform.h");
		IWYUIncludeEntry seen = Sees(file, platform, "HAL/Platform.h");
		seen.System = true;
		seen.Line = 5;
		IWYUIncludeEntry need = new() { Full = platform.File, Printable = "HAL/Platform.h", Resolved = platform, RequiredBeforeLine = 28 };
		Assert.AreEqual("<HAL/Platform.h>", IWYUMode.GetQuotedSpellingInFile(need, file));

		IWYUInfo other = Info("Other.cpp");
		Assert.AreEqual("\"HAL/Platform.h\"", IWYUMode.GetQuotedSpellingInFile(need, other));
	}

	// The same header seen under several spellings is kept as the first written one, whatever its name
	[TestMethod]
	public void TestNeedIsKeptAsTheFirstWrittenSpellingOfTheHeader()
	{
		IWYUInfo file = Info("Spellings.cpp");
		IWYUInfo header = Info("Public/Widget.h");
		Sees(file, header, "Widget.h").Line = 0;
		IWYUIncludeEntry late = Sees(file, header, "Public/Widget.h");
		late.System = true;
		late.Line = 9;
		Sees(file, header, "../Public/Widget.h").Line = 4;
		IWYUIncludeEntry need = new() { Full = header.File, Printable = "Public/Widget.h", Resolved = header, RequiredBeforeLine = 20 };
		Assert.AreEqual("\"../Public/Widget.h\"", IWYUMode.GetQuotedSpellingInFile(need, file));
	}

	[TestMethod]
	public void TestBranchCopyWithCodeOrDefinitionsBesideItStays()
	{
		string[] withCode = ["#include \"A.h\"", "#if !WITH_EDITOR", "#include \"B.h\"", "void G();", "#endif", "void F();"];
		int[] blocks = IWYUMode.GetConditionalBlocks(withCode, out List<int> parents);
		Assert.IsFalse(IWYUMode.IsBranchCopyOfUnconditionalAdd(withCode, blocks, parents, 2, 0, 1));

		string[] withDefinition = ["#include \"A.h\"", "#if !WITH_EDITOR", "#define B_EXTRA 1", "#include \"B.h\"", "#endif", "void F();"];
		blocks = IWYUMode.GetConditionalBlocks(withDefinition, out parents);
		Assert.IsFalse(IWYUMode.IsBranchCopyOfUnconditionalAdd(withDefinition, blocks, parents, 3, 0, 1));

		string[] nested = ["#include \"A.h\"", "#if !WITH_EDITOR", "// B for the game", "#if PLATFORM_WINDOWS", "#include \"B.h\"", "#endif", "#else", "void G();", "#endif", "void F();"];
		blocks = IWYUMode.GetConditionalBlocks(nested, out parents);
		Assert.IsTrue(IWYUMode.IsBranchCopyOfUnconditionalAdd(nested, blocks, parents, 4, 0, 1));
	}

	[TestMethod]
	public void TestAddStaysAboveTheCommentOfTheIncludeAfterItAndBelowLowest()
	{
		string[] lines = ["#include \"Match.h\"", "", "#include \"A.h\"", "// Needed for FC", "#include \"C.h\""];
		Assert.AreEqual(2, SlotAnchor(lines, "#include \"B.h\"", 4, 0, out _));
		Assert.AreEqual(1, SlotAnchor(lines, "#include \"0.h\"", 4, 0, out _));
		Assert.AreEqual(0, SlotAnchor(["#include \"Match.h\"", "// Needed for FC", "#include \"C.h\""], "#include \"B.h\"", 2, 0, out _));
	}

	[TestMethod]
	public void TestAddRequiredOnlyInTheCodeSlotsBySortNeverAboveTheFirstInclude()
	{
		// DumpPackagePayloadInfoCommand.cpp: the cpp's first include is the lowest slot, and adds whose uses are in the code slot by sort
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"ConsoleCommandUtils.h\"",
			"#include \"HAL/FileManager.h\"",
			"#include \"HAL/IConsoleManager.h\"",
			"#include \"Logging/LogMacros.h\"",
			"#include \"Misc/PackageName.h\"",
			"#include \"Misc/PackagePath.h\"",
			"#include \"Misc/ScopedSlowTask.h\"",
			"#include \"UObject/PackageTrailer.h\"",
			"#include \"VirtualizationExperimentalUtilities.h\"",
			"",
			"#define LOCTEXT_NAMESPACE \"Virtualization\"",
			"",
			"namespace UE::Virtualization",
			"{",
			"",
			"#if WITH_EDITORONLY_DATA",
			"",
			"FString BytesToString(int64 SizeInBytes)",
			"{",
			"}",
			"#endif",
			"}",
		];
		const int FirstInclude = 2;
		int anchor = IWYUMode.GetRequiredIncludeAnchor(lines, 20);
		Assert.AreEqual(10, anchor);
		Assert.AreEqual(5, SlotAnchor(lines, "#include \"Math/NumericLimits.h\"", anchor, FirstInclude, out bool inGroup));
		Assert.IsTrue(inGroup);
		Assert.AreEqual(8, SlotAnchor(lines, "#include \"String/FormatStringSan.h\"", anchor, FirstInclude, out _));
		// One sorting ahead of every include still goes no higher than the first
		Assert.AreEqual(FirstInclude, SlotAnchor(lines, "#include \"Algo/Sort.h\"", anchor, FirstInclude, out _));
		// Only a need read before the first include is written above it
		Assert.AreEqual(1, IWYUMode.GetRequiredIncludeAnchor(lines, 3));
	}

	[TestMethod]
	public void TestAddNeverSlotsBetweenAWrapperIncludePair()
	{
		// USDInfoCache.cpp: USDIncludesStart.h and USDIncludesEnd.h wrap the pxr includes
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"Objects/USDInfoCache.h\"",
			"",
			"#include \"USDErrorUtils.h\"",
			"",
			"#if USE_USD_SDK",
			"#include \"USDIncludesStart.h\"",
			"#include \"pxr/usd/pcp/layerStack.h\"",
			"#include \"pxr/usd/sdf/path.h\"",
			"#include \"USDIncludesEnd.h\"",
			"#endif	  // USE_USD_SDK",
			"",
			"#define LOCTEXT_NAMESPACE \"UsdInfoCache\"",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> _);
		CollectionAssert.AreEqual(new[] { (7, 10) }, IWYUMode.GetWrapperIncludeRegions(lines, blocks));

		// Its sorted place, after the last pxr include, is inside: the add goes after the closing include
		Assert.AreEqual(10, SlotAnchor(lines, "#include \"USDConversionUtils.h\"", 10, 2, out bool inGroup));
		Assert.IsTrue(inGroup);
		// One needed before a pxr include goes above the opening include
		Assert.AreEqual(6, SlotAnchor(lines, "#include \"Windows/WindowsHWrapper.h\"", 7, 2, out _));
		Assert.AreEqual(6, SlotAnchor(lines, "#include \"Windows/WindowsHWrapper.h\"", 8, 2, out _));
		Assert.AreEqual(6, SlotAnchor(lines, "#include <string>", 8, 2, out _));

		// Any include pair differing by an opening and closing word wraps the same way
		string[] windows = ["#include \"Match.h\"", "", "#include \"A.h\"", "#include \"Windows/AllowWindowsPlatformTypes.h\"", "#include \"ThirdParty/Lib.h\"", "#include \"Windows/HideWindowsPlatformTypes.h\""];
		Assert.AreEqual(5, SlotAnchor(windows, "#include \"Windows/Base.h\"", 5, 0, out _));

		// RealTimeStylusUtils.cpp: an angle bracket pair wraps the same way, so HAL/PlatformMath.h does not land next to comdef.h
		string[] angle = ["#include \"RealTimeStylusUtils.h\"", "", "#include <Windows/AllowWindowsPlatformAtomics.h>", "\t#include <comdef.h>", "#include <Windows/HideWindowsPlatformAtomics.h>", "", "#include <StylusInputUtils.h>", "#include \"Misc/StringFormatArg.h\""];
		CollectionAssert.AreEqual(new[] { (2, 4) }, IWYUMode.GetWrapperIncludeRegions(angle, IWYUMode.GetConditionalBlocks(angle, out List<int> _)));
		Assert.AreNotEqual(3, SlotAnchor(angle, "#include \"HAL/PlatformMath.h\"", 4, 0, out _));
		Assert.IsTrue(IWYUMode.IsWrapperIncludePair("Windows/PreWindowsApi.h", "Windows/PostWindowsApi.h"));
		Assert.IsFalse(IWYUMode.IsWrapperIncludePair("USDIncludesStart.h", "USDErrorUtils.h"));
		Assert.IsFalse(IWYUMode.IsWrapperIncludePair("A.h", "B.h"));
	}

	// RealTimeStylusUtils.cpp: HAL/PlatformMath.h is required before comdef.h, so its required anchor is the angle bracket Allow line; the slot moves
	// above the pair instead of landing between it and comdef.h, and HAL/ThreadSafeCounter.h, required before the Allow line, stays after the matching header
	[TestMethod]
	public void TestRequiredAddBeforeAnIncludeInsideAnAngleWrapperPairGoesAboveThePair()
	{
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"RealTimeStylusUtils.h\"",
			"",
			"#include <Windows/AllowWindowsPlatformAtomics.h>",
			"\t#include <comdef.h>",
			"#include <Windows/HideWindowsPlatformAtomics.h>",
			"",
			"#include <StylusInputUtils.h>",
			"#include \"Misc/StringFormatArg.h\"",
			"",
			"using namespace UE::StylusInput::Private;",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> _);
		CollectionAssert.AreEqual(new[] { (4, 6) }, IWYUMode.GetWrapperIncludeRegions(lines, blocks));

		int anchor = Math.Max(IWYUMode.GetRequiredIncludeAnchor(lines, 6), 2);
		Assert.AreEqual(4, anchor);
		Assert.AreEqual(3, SlotAnchor(lines, "#include \"HAL/PlatformMath.h\"", anchor, 2, out bool inGroup));
		Assert.IsFalse(inGroup);
		Assert.AreEqual(2, Math.Max(IWYUMode.GetRequiredIncludeAnchor(lines, 5), 2));
	}

	[TestMethod]
	public void TestPlatformTypesPairStaysWholeAndAnAddedOpenerGetsItsCloser()
	{
		// WindowsPlatformElectraDecoders.cpp: the Microsoft pair wraps mfapi.h, which needs the Windows opener
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"ElectraDecodersPlatformResources.h\"",
			"#include \"HAL/Platform.h\"",
			"",
			"#if PLATFORM_WINDOWS",
			"#include \"Windows/WindowsHWrapper.h\"",
			"#endif",
			"",
			"#include \"Microsoft/AllowMicrosoftPlatformTypes.h\"",
			"THIRD_PARTY_INCLUDES_START",
			"#include \"mfapi.h\"",
			"THIRD_PARTY_INCLUDES_END",
			"#include \"Microsoft/HideMicrosoftPlatformTypes.h\"",
			"",
			"namespace ElectraDecodersUtil",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> _);
		List<(int Opener, int Closer)> pairs = IWYUMode.GetPlatformTypesPairLines(lines, blocks);
		CollectionAssert.AreEqual(new[] { (9, 13) }, pairs);
		Assert.AreEqual("Windows/HideWindowsPlatformTypes.h", IWYUMode.GetPlatformTypesCloser("Windows/AllowWindowsPlatformTypes.h"));
		Assert.IsNull(IWYUMode.GetPlatformTypesCloser("Windows/PreWindowsApi.h"));
		Assert.IsNull(IWYUMode.GetPlatformTypesCloser("AllowWindowsPlatformTypes.h"));

		// Neither half goes alone; both may go
		CollectionAssert.AreEqual(new[] { 13 }, IWYUMode.GetHalfRemovedPlatformTypesLines(pairs, index => index == 13));
		CollectionAssert.AreEqual(new[] { 9 }, IWYUMode.GetHalfRemovedPlatformTypesLines(pairs, index => index == 9));
		Assert.AreEqual(0, IWYUMode.GetHalfRemovedPlatformTypesLines(pairs, index => index == 9 || index == 13).Count);

		// The Windows opener required before mfapi.h takes the removed pair's place, its closer the closer's
		(Dictionary<int, string> replaced, Dictionary<int, string> closersAfter, List<string> unclosed) = IWYUMode.GetPlatformTypesCloserLines(pairs, index => index == 9 || index == 13,
			[("Windows/AllowWindowsPlatformTypes.h", 11, 11)]);
		Assert.AreEqual("Windows/AllowWindowsPlatformTypes.h", replaced[9]);
		Assert.AreEqual("Windows/HideWindowsPlatformTypes.h", replaced[13]);
		Assert.AreEqual(0, closersAfter.Count);
		Assert.AreEqual(0, unclosed.Count);

		// With the pair kept, its closer goes after the last line it is required before
		(replaced, closersAfter, unclosed) = IWYUMode.GetPlatformTypesCloserLines(pairs, _ => false, [("Windows/AllowWindowsPlatformTypes.h", 11, 11)]);
		Assert.AreEqual(0, replaced.Count);
		Assert.AreEqual("Windows/HideWindowsPlatformTypes.h", closersAfter[11]);

		// Without such a line it has no place
		(replaced, closersAfter, unclosed) = IWYUMode.GetPlatformTypesCloserLines(pairs, _ => false, [("Windows/AllowWindowsPlatformTypes.h", -1, -1)]);
		CollectionAssert.AreEqual(new[] { "Windows/AllowWindowsPlatformTypes.h" }, unclosed);
	}

	[TestMethod]
	public void TestAddedOpenersCloserIsNotSlottedInsideAnIfThatDoesNotEncloseTheOpener()
	{
		// ZenServerHttp.cpp: the last include the opener is required before sits in #if PLATFORM_WINDOWS; its closer goes after the #endif
		string[] lines =
		[
			"#include \"A.h\"",
			"#include \"Open.h\"",
			"#if PLATFORM_WINDOWS",
			"#include \"ws2def.h\"",
			"#if WITH_SSL",
			"#include \"ssl.h\"",
			"#endif",
			"#endif",
			"#include \"B.h\"",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		Assert.AreEqual(7, IWYUMode.GetLineInEnclosingBlock(3, blocks, parents, blocks[1]));
		Assert.AreEqual(7, IWYUMode.GetLineInEnclosingBlock(5, blocks, parents, blocks[1]));
		Assert.AreEqual(6, IWYUMode.GetLineInEnclosingBlock(5, blocks, parents, blocks[3]));
		Assert.AreEqual(5, IWYUMode.GetLineInEnclosingBlock(5, blocks, parents, blocks[5]));
		Assert.AreEqual(1, IWYUMode.GetLineInEnclosingBlock(1, blocks, parents, blocks[1]));
		Assert.AreEqual(-1, IWYUMode.GetLineInEnclosingBlock(-1, blocks, parents, blocks[1]));
	}

	[TestMethod]
	public void TestAddedPlatformTypesCloserFollowsItsWrappedAddNotASelfWrappingKeptInclude()
	{
		// ToStringHelpers.cpp: the added Windows opener is required before the kept WindowsMMStringUtils.h, which wraps itself, and the added
		// xaudio2Redist.h; the pair wraps only the add, its closer right after it and above the kept include
		const string Opener = "d:/p/Core/Public/Windows/AllowWindowsPlatformTypes.h";
		const string SelfWrapping = "d:/p/Audio/Public/WindowsMMStringUtils.h";
		const string Xaudio = "d:/sdk/xaudio2Redist.h";
		IWYUIncludeEntry openerNeed = new() { Full = Opener, Printable = "Windows/AllowWindowsPlatformTypes.h", RequiredBeforeLine = 4, Before = [SelfWrapping, Xaudio] };
		Dictionary<string, int> spelledLines = new() { ["d:/p/Audio/Private/ToStringHelpers.h"] = 3, [SelfWrapping] = 4 };
		Dictionary<string, string> addLines = new() { [Opener] = "#include \"Windows/AllowWindowsPlatformTypes.h\"", [Xaudio] = "#include <xaudio2Redist.h>", ["d:/p/Core/Public/HAL/PlatformAtomics.h"] = "#include \"HAL/PlatformAtomics.h\"" };
		(int lastKept, List<string>? wrappedAdds) = IWYUMode.GetPlatformTypesWrappedIncludes(openerNeed, spelledLines, _ => false, addLines,
			(full, entered) => full == SelfWrapping && entered == Opener);
		Assert.AreEqual(-1, lastKept);
		CollectionAssert.AreEqual(new[] { "#include <xaudio2Redist.h>" }, wrappedAdds);

		// Its closer is written by the writer, not after the kept line, and the opener stays
		List<(string Opener, int RequiredLineIndex, int LastBeforeLineIndex)> addedOpeners = [("Windows/AllowWindowsPlatformTypes.h", 3, lastKept)];
		(Dictionary<int, string> replaced, Dictionary<int, string> closersAfter, List<string> unclosed) = IWYUMode.GetPlatformTypesCloserLines([], _ => false, addedOpeners,
			added => added == "Windows/AllowWindowsPlatformTypes.h");
		Assert.AreEqual(0, replaced.Count);
		Assert.AreEqual(0, closersAfter.Count);
		Assert.AreEqual(0, unclosed.Count);

		// Written right after the add in the group anchored after the matching header, so the kept include below is outside the pair
		IWYUMode.PendingPlatformTypesClosers? pending = IWYUMode.PendingPlatformTypesClosers.Create(addedOpeners,
			new() { ["Windows/AllowWindowsPlatformTypes.h"] = wrappedAdds! }, replaced);
		Assert.IsNotNull(pending);
		CollectionAssert.AreEqual(new[] { "#include \"Windows/HideWindowsPlatformTypes.h\"" }, pending.Lines.ToArray());
		List<string> newLines = ["#include \"ToStringHelpers.h\""];
		pending.KeptLineWritten(2, newLines);
		List<string> anchored = ["#include \"HAL/PlatformAtomics.h\"", "#include \"Windows/AllowWindowsPlatformTypes.h\"", "#include <xaudio2Redist.h>"];
		pending.Insert(anchored, 0);
		newLines.AddRange(anchored);
		newLines.Add("#include \"WindowsMMStringUtils.h\"");
		pending.KeptLineWritten(3, newLines);
		List<string> trailing = [];
		pending.Flush(trailing);
		CollectionAssert.AreEqual(new[]
		{
			"#include \"ToStringHelpers.h\"",
			"#include \"HAL/PlatformAtomics.h\"",
			"#include \"Windows/AllowWindowsPlatformTypes.h\"",
			"#include <xaudio2Redist.h>",
			"#include \"Windows/HideWindowsPlatformTypes.h\"",
			"#include \"WindowsMMStringUtils.h\"",
		}, newLines);
		Assert.AreEqual(0, trailing.Count);
	}

	[TestMethod]
	public void TestPlatformTypesCloserThatEntersTheOpenersCloserPairsWithIt()
	{
		// RazerChromaSDKIncludes.h: the spelled Windows opener is closed by the Microsoft closer, which enters the Windows closer as written,
		// so with the opener kept the closer stays
		string[] lines =
		[
			"#pragma once",
			"",
			"#if RAZER_CHROMA_SUPPORT",
			"#include \"Windows/AllowWindowsPlatformTypes.h\"",
			"THIRD_PARTY_INCLUDES_START",
			"#include \"RazerChromaSDK/RzChromaSDKDefines.h\"",
			"THIRD_PARTY_INCLUDES_END",
			"#include \"Microsoft/HideMicrosoftPlatformTypes.h\"",
			"#endif",
		];
		static IWYUIncludeEntry Spelled(string printable, params string[] closure) => new() { Full = "d:/p/Core/Public/" + printable, Printable = printable, UnrecordedSeenClosure = ([.. closure], []) };
		IWYUIncludeEntry windowsOpener = Spelled("Windows/AllowWindowsPlatformTypes.h");
		IWYUIncludeEntry microsoftCloser = Spelled("Microsoft/HideMicrosoftPlatformTypes.h", "d:/p/Core/Public/Windows/HideWindowsPlatformTypes.h");
		Func<IWYUIncludeEntry, HashSet<string>?> closureOf = seen => IWYUMode.SeenClosureOf(seen, false);
		Assert.IsTrue(IWYUMode.IsPlatformTypesCloserAsWritten(windowsOpener, microsoftCloser, closureOf));
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> _);
		List<(int Opener, int Closer)> pairs = IWYUMode.GetPlatformTypesPairLines(lines, blocks, (open, close) => open == 3 && close == 7 && IWYUMode.IsPlatformTypesCloserAsWritten(windowsOpener, microsoftCloser, closureOf));
		CollectionAssert.AreEqual(new[] { (3, 7) }, pairs);
		CollectionAssert.AreEqual(new[] { 7 }, IWYUMode.GetHalfRemovedPlatformTypesLines(pairs, index => index == 7));

		// The Microsoft opener enters the Windows opener whose closer is spelled; a closer entering neither closes nothing
		IWYUIncludeEntry microsoftOpener = Spelled("Microsoft/AllowMicrosoftPlatformTypes.h", "d:/p/Core/Public/Windows/AllowWindowsPlatformTypes.h");
		Assert.IsTrue(IWYUMode.IsPlatformTypesCloserAsWritten(microsoftOpener, Spelled("Windows/HideWindowsPlatformTypes.h"), closureOf));
		Assert.IsFalse(IWYUMode.IsPlatformTypesCloserAsWritten(windowsOpener, Spelled("Microsoft/HideMicrosoftPlatformTypes.h"), closureOf));
		Assert.AreEqual(0, IWYUMode.GetPlatformTypesPairLines(lines, blocks, (_, _) => false).Count);
	}

	[TestMethod]
	public void TestAddKeepsTheRemovedWrapperPairWhoseOpenerEntersIt()
	{
		// WinVirtualKeyboardModule.cpp: the Windows atomics opener has to precede wrl/event.h, which the spelled wrl.h enters, and the Microsoft atomics pair around it enters the opener
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"WinVirtualKeyboardModule.h\"",
			"",
			"THIRD_PARTY_INCLUDES_START",
			"#include \"Microsoft/AllowMicrosoftPlatformTypes.h\"",
			"#include \"Microsoft/AllowMicrosoftPlatformAtomics.h\"",
			"#include <sdkddkver.h>",
			"#include <roapi.h>",
			"#include <wrl.h>",
			"#include <windows.ui.viewmanagement.core.h>",
			"#include \"Microsoft/HideMicrosoftPlatformAtomics.h\"",
			"#include \"Microsoft/HideMicrosoftPlatformTypes.h\"",
			"THIRD_PARTY_INCLUDES_END",
			"",
			"void F();",
		];
		const string Event = "c:/sdk/winrt/wrl/event.h";
		const string Implements = "c:/sdk/winrt/wrl/implements.h";
		const string WindowsTypes = "d:/p/Windows/AllowWindowsPlatformTypes.h";
		const string WindowsAtomics = "d:/p/Windows/AllowWindowsPlatformAtomics.h";
		IWYUInfo cpp = Info("WinVirtualKeyboardModule.cpp");
		IWYUIncludeEntry Spelled(string printable, params string[] closure) => new() { Full = "d:/p/" + printable, Printable = printable, UnrecordedSeenClosure = ([.. closure], []) };
		IWYUIncludeEntry header = Spelled("WinVirtualKeyboardModule.h");
		IWYUIncludeEntry microsoftTypes = Spelled("Microsoft/AllowMicrosoftPlatformTypes.h", WindowsTypes);
		IWYUIncludeEntry microsoftAtomics = Spelled("Microsoft/AllowMicrosoftPlatformAtomics.h", WindowsAtomics);
		IWYUIncludeEntry wrl = Spelled("wrl.h", Event, Implements);
		cpp.IncludesSeenInFile = [header, microsoftTypes, microsoftAtomics, Spelled("sdkddkver.h"), Spelled("roapi.h"), wrl, Spelled("windows.ui.viewmanagement.core.h"),
			Spelled("Microsoft/HideMicrosoftPlatformAtomics.h", "d:/p/Windows/HideWindowsPlatformAtomics.h"), Spelled("Microsoft/HideMicrosoftPlatformTypes.h", "d:/p/Windows/HideWindowsPlatformTypes.h")];
		Dictionary<string, int> spelled = cpp.IncludesSeenInFile.Select((seen, index) => (seen.Full, Line: index == 0 ? 3 : index + 5)).ToDictionary(pair => pair.Full, pair => pair.Line);
		IWYUIncludeEntry atomics = new() { Full = WindowsAtomics, Printable = "Windows/AllowWindowsPlatformAtomics.h", RequiredBeforeLine = 16, Before = [Event, Implements] };

		// The needs it precedes are unspelled, so only the line of wrl.h, which enters them, holds it above them
		Assert.AreEqual(16, IWYUMode.GetRequiredBeforeLine(atomics, null, spelled));
		Assert.AreEqual(wrl.Full, IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, Event));
		int EntererLineOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need) is string enterer ? spelled[enterer] : 0;
		Assert.AreEqual(10, IWYUMode.GetRequiredBeforeLine(atomics, null, spelled, null, null, EntererLineOf));

		// Required inside the removed Microsoft atomics pair, whose opener enters it, it keeps that pair instead of an opener with no closer;
		// the types opener, required at the line of the Microsoft types opener that first enters it, keeps that pair too instead of swapping it
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> _);
		List<(int Open, int Close)> regions = IWYUMode.GetWrapperIncludeRegions(lines, blocks);
		CollectionAssert.AreEqual(new[] { (5, 12), (6, 11) }, regions);
		HashSet<string>? OpenerClosureOf(int open) => IWYUMode.SeenClosureOf(cpp.IncludesSeenInFile.First(seen => spelled[seen.Full] == open + 1), false);
		Func<int, bool> isRemoved = index => index is 5 or 6 or 11 or 12;
		Dictionary<string, (int Open, int Close)>? kept = IWYUMode.GetWrapperRegionsKeptForAdds(regions, isRemoved,
			[("Windows/AllowWindowsPlatformAtomics.h", WindowsAtomics, 9), ("Windows/AllowWindowsPlatformTypes.h", WindowsTypes, 5)], OpenerClosureOf, EntererLineOf);
		Assert.IsNotNull(kept);
		Assert.AreEqual(2, kept.Count);
		Assert.AreEqual((6, 11), kept["Windows/AllowWindowsPlatformAtomics.h"]);
		Assert.AreEqual((5, 12), kept["Windows/AllowWindowsPlatformTypes.h"]);

		// Required at an opener's line it doesn't first enter through, or above the opener, the pair is no supplier of it
		Assert.IsNull(IWYUMode.GetWrapperRegionsKeptForAdds(regions, isRemoved, [("Windows/AllowWindowsPlatformTypes.h", WindowsTypes, 5)], OpenerClosureOf, _ => 3));
		Assert.IsNull(IWYUMode.GetWrapperRegionsKeptForAdds(regions, isRemoved, [("Windows/AllowWindowsPlatformTypes.h", WindowsTypes, 4)], OpenerClosureOf, EntererLineOf));

		// The kept types opener reaches a provider of IUnknown, used with no line, so the planned forward declaration is not written
		IWYUForwardEntry unknown = new() { Printable = "struct IUnknown;", Present = false, Providers = ["c:/sdk/um/Unknwnbase.h", "d:/p/Windows/MinWindows.h"] };
		microsoftTypes.UnrecordedSeenClosure = ([WindowsTypes, "d:/p/Windows/MinWindows.h", "c:/sdk/um/Unknwnbase.h"], []);
		Assert.IsTrue(IWYUMode.IsProvidedByKeptSpelledInclude(cpp, unknown, [microsoftTypes], full => spelled[full], seen => IWYUMode.SeenClosureOf(seen, false)));
		Assert.IsFalse(IWYUMode.IsProvidedByKeptSpelledInclude(cpp, unknown, [microsoftAtomics], full => spelled[full], seen => IWYUMode.SeenClosureOf(seen, false)));
		// Used in the text the opener's own line enters, the opener's route reaches the use; used above the opener, it does not
		unknown.UseLine = 6;
		Assert.IsTrue(IWYUMode.IsProvidedByKeptSpelledInclude(cpp, unknown, [microsoftTypes], full => spelled[full], seen => IWYUMode.SeenClosureOf(seen, false)));
		unknown.UseLine = 5;
		Assert.IsFalse(IWYUMode.IsProvidedByKeptSpelledInclude(cpp, unknown, [microsoftTypes], full => spelled[full], seen => IWYUMode.SeenClosureOf(seen, false)));

		// Required below the pair, or around a kept one, it is no reason to keep it
		Assert.IsNull(IWYUMode.GetWrapperRegionsKeptForAdds(regions, isRemoved, [("Windows/AllowWindowsPlatformAtomics.h", WindowsAtomics, 15)], OpenerClosureOf));
		Assert.IsNull(IWYUMode.GetWrapperRegionsKeptForAdds(regions, _ => false, [("Windows/AllowWindowsPlatformAtomics.h", WindowsAtomics, 9)], OpenerClosureOf));
	}

	[TestMethod]
	public void TestFirstAsWrittenEntererOfARecordDoesNotDependOnWhichFilesThePassProjects()
	{
		// WinVirtualKeyboardModule.cpp -Write with only its plugin in scope: no projected file recommends the recorded Microsoft types opener, so its
		// seen closure is never built and stays empty. The Windows types opener, required at 18, then had no first enterer, the removed Microsoft
		// pair (17,24) was not kept for it, and the Windows pair plus a struct IUnknown forward declaration were written instead.
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"CoreMinimal.h\"",
			"#include \"HAL/PlatformApplicationMisc.h\"",
			"#include \"HAL/IConsoleManager.h\"",
			"#include \"Modules/ModuleInterface.h\"",
			"#include \"Modules/ModuleManager.h\"",
			"#include \"Features/IModularFeatures.h\"",
			"#include \"Framework/Application/IPlatformTextField.h\"",
			"#include \"Framework/Application/SlateApplication.h\"",
			"",
			"#if WITH_DEBUG_DRAW",
			"#include \"Debug/DebugDrawService.h\"",
			"#include \"Engine/Canvas.h\"",
			"#endif",
			"",
			"THIRD_PARTY_INCLUDES_START",
			"#include \"Microsoft/AllowMicrosoftPlatformTypes.h\"",
			"#include \"Microsoft/AllowMicrosoftPlatformAtomics.h\"",
			"#include <sdkddkver.h>",
			"#include <roapi.h>",
			"#include <wrl.h>",
			"#include <windows.ui.viewmanagement.core.h>",
			"#include \"Microsoft/HideMicrosoftPlatformAtomics.h\"",
			"#include \"Microsoft/HideMicrosoftPlatformTypes.h\"",
			"THIRD_PARTY_INCLUDES_END",
		];
		const string Unknwnbase = "c:/sdk/um/Unknwnbase.h";
		IWYUInfo windowsTypes = Info("Windows/AllowWindowsPlatformTypes.h");
		windowsTypes.IncludesSeenInFile = [new IWYUIncludeEntry { Full = Unknwnbase, Printable = "Unknwnbase.h" }];
		IWYUInfo microsoftTypesRecord = Info("Microsoft/AllowMicrosoftPlatformTypes.h");
		microsoftTypesRecord.IncludesSeenInFile = [new IWYUIncludeEntry { Full = windowsTypes.File, Printable = "Windows/AllowWindowsPlatformTypes.h", Resolved = windowsTypes }];
		IWYUInfo coreMinimalRecord = Info("CoreMinimal.h");
		IWYUIncludeEntry Recorded(IWYUInfo record, string printable) => new() { Full = record.File, Printable = printable, Resolved = record };
		IWYUIncludeEntry coreMinimal = Recorded(coreMinimalRecord, "CoreMinimal.h");
		IWYUIncludeEntry microsoftTypes = Recorded(microsoftTypesRecord, "Microsoft/AllowMicrosoftPlatformTypes.h");
		IWYUIncludeEntry roapi = new() { Full = "c:/sdk/roapi.h", Printable = "roapi.h", System = true, UnrecordedIncludes = [] };
		IWYUInfo cpp = Info("WinVirtualKeyboardModule.cpp");
		cpp.IncludesSeenInFile = [coreMinimal, microsoftTypes, roapi];
		Dictionary<string, int> spelled = new() { [coreMinimal.Full] = 3, [microsoftTypes.Full] = 18, [roapi.Full] = 21 };
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> asWrittenMemo = new();
		HashSet<string>? AsWrittenOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, noPlans, asWrittenMemo);
		int EntererLineOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need, AsWrittenOf) is string enterer ? spelled[enterer] : 0;

		Assert.IsFalse(microsoftTypesRecord.NeedsSeenClosure);
		Assert.AreEqual(0, microsoftTypesRecord.SeenTransitiveIncludes.Count);
		Assert.AreEqual(microsoftTypes.Full, IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, windowsTypes.File, AsWrittenOf));
		Assert.AreEqual(18, EntererLineOf(windowsTypes.File));

		// Required at 18 (0-based 17), the line of the Microsoft types opener that first enters it, it keeps the removed Microsoft pair
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> _);
		List<(int Open, int Close)> regions = IWYUMode.GetWrapperIncludeRegions(lines, blocks);
		CollectionAssert.AreEqual(new[] { (17, 24), (18, 23) }, regions);
		HashSet<string>? OpenerClosureOf(int open) => open == 17 ? AsWrittenOf(microsoftTypes) : null;
		Func<int, bool> isRemoved = index => index is 17 or 18 or 23 or 24;
		Dictionary<string, (int Open, int Close)>? kept = IWYUMode.GetWrapperRegionsKeptForAdds(regions, isRemoved,
			[("Windows/AllowWindowsPlatformTypes.h", windowsTypes.File, 18 - 1)], OpenerClosureOf, EntererLineOf);
		Assert.IsNotNull(kept);
		Assert.AreEqual((17, 24), kept["Windows/AllowWindowsPlatformTypes.h"]);

		// The kept Microsoft types opener reaches the provider of IUnknown, so no forward declaration is written
		IWYUForwardEntry unknown = new() { Printable = "struct IUnknown;", Present = false, Providers = [Unknwnbase] };
		Assert.IsTrue(IWYUMode.IsProvidedByKeptSpelledInclude(cpp, unknown, [microsoftTypes], full => spelled[full], AsWrittenOf));

		// With the whole plugin tree in scope another file recommends the opener and its seen closure is built: the enterer is the same
		microsoftTypesRecord.NeedsSeenClosure = true;
		microsoftTypesRecord.SeenTransitiveIncludes = [windowsTypes.File, Unknwnbase];
		Assert.AreEqual(microsoftTypes.Full, IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, windowsTypes.File, AsWrittenOf));
	}

	[TestMethod]
	public void TestSeenCarrierClosureIsBuiltWithoutAnotherFileInScope()
	{
		// LibVpxUtil.h: LibVpx.h is kept only for the unspelled vpx_codec.h and reaches <stdint.h> through vpx_integer.h. Its seen closure was built only
		// when another file in scope recommended it, so a narrow scope kept <stdint.h> and the whole tree removed it
		IWYUInfo libVpx = Info("LibVpx.h");
		IWYUInfo util = Info("Video/Util/LibVpxUtil.h");
		util.IncludesSeenInFile = [new IWYUIncludeEntry { Full = libVpx.File, Printable = "LibVpx.h", Resolved = libVpx }];
		IWYUMode.MarkSeenClosuresRead(util, false);
		Assert.IsFalse(libVpx.NeedsSeenClosure);

		util.UnspelledExternalIncludes = [new IWYUIncludeEntry { Full = "c:/libvpx/include/vpx_codec.h", Printable = "vpx_codec.h", UnrecordedIncludes = [] }];
		IWYUMode.MarkSeenClosuresRead(util, false);
		Assert.IsTrue(libVpx.NeedsSeenClosure);
	}

	[TestMethod]
	public void TestNeedRequiredAtItsFirstEnterersLineIsSuppliedByIt()
	{
		// ProxyLODkDOPUtils.cpp: UObjectBase.h and UObjectArray.h are first used in the text ProxyLODkDOPInterface.h enters, so both are required at
		// its line, and it first enters both. UObjectArray.h was excused only while UObjectBase.h was undecided and assumed added above it; UObjectBase.h
		// itself was added, and the next pass, with kDOP.h and StatsSystemTypes.h written above, planned the add again
		IWYUInfo objectBase = Info("UObject/UObjectBase.h");
		IWYUInfo objectArray = Info("UObject/UObjectArray.h");
		IWYUInfo meshTypesRecord = Info("ProxyLODMeshTypes.h");
		IWYUIncludeEntry Recorded(IWYUInfo record, string printable) => new() { Full = record.File, Printable = printable, Resolved = record };
		meshTypesRecord.IncludesSeenInFile = [Recorded(objectArray, "UObject/UObjectArray.h"), Recorded(objectBase, "UObject/UObjectBase.h")];
		IWYUInfo interfaceRecord = Info("ProxyLODkDOPInterface.h");
		IWYUIncludeEntry meshTypes = Recorded(meshTypesRecord, "ProxyLODMeshTypes.h");
		interfaceRecord.IncludesSeenInFile = [meshTypes];
		IWYUIncludeEntry kdopInterface = Recorded(interfaceRecord, "ProxyLODkDOPInterface.h");
		IWYUIncludeEntry kdop = Recorded(Info("kDOP.h"), "kDOP.h");
		IWYUIncludeEntry stats = Recorded(Info("Stats/StatsSystemTypes.h"), "Stats/StatsSystemTypes.h");
		IWYUInfo cpp = Info("ProxyLODkDOPUtils.cpp");
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> asWrittenMemo = new();
		HashSet<string>? AsWrittenOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, noPlans, asWrittenMemo);

		// As in the depot, and after kDOP.h and StatsSystemTypes.h were written above it
		foreach ((int interfaceLine, int codeLine) in new[] { (3, 12), (5, 14) })
		{
			bool inserted = interfaceLine == 5;
			cpp.IncludesSeenInFile = inserted ? [kdop, stats, kdopInterface, meshTypes] : [kdopInterface, meshTypes];
			Dictionary<string, int> spelled = new() { [kdopInterface.Full] = interfaceLine, [meshTypes.Full] = interfaceLine + 2 };
			if (inserted)
			{
				spelled[kdop.Full] = 3;
				spelled[stats.Full] = 4;
			}
			string? EntererOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need, AsWrittenOf);
			int RequiredLineAsSuppliedBy(IWYUIncludeEntry need, string supplier) =>
				IWYUMode.GetRequiredBeforeLine(need, null, spelled, null, null, null, IWYUMode.GetSuppliedRequiredBeforeLine(need, supplier, spelled, EntererOf));

			foreach (IWYUInfo needed in new[] { objectBase, objectArray })
			{
				IWYUIncludeEntry need = new() { Full = needed.File, Printable = needed.File, RequiredBeforeLine = interfaceLine };
				Assert.AreEqual(kdopInterface.Full, EntererOf(need.Full));

				// Supplied by its first enterer, whatever that one's own required line, and whether the other need is decided yet
				Assert.AreEqual(0, RequiredLineAsSuppliedBy(need, kdopInterface.Full));
				Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(codeLine, interfaceLine, RequiredLineAsSuppliedBy(need, kdopInterface.Full), codeLine));
				Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(interfaceLine, interfaceLine, RequiredLineAsSuppliedBy(need, kdopInterface.Full), codeLine));

				// ProxyLODMeshTypes.h, below the first enterer, is read after the use, so the line bounds the need it supplies
				Assert.AreEqual(interfaceLine, RequiredLineAsSuppliedBy(need, meshTypes.Full));
				Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(codeLine, spelled[meshTypes.Full], RequiredLineAsSuppliedBy(need, meshTypes.Full), codeLine));

				// A need written before its supplier stays above it
				IWYUIncludeEntry precedes = new() { Full = needed.File, Printable = needed.File, RequiredBeforeLine = interfaceLine, Before = [kdopInterface.Full] };
				Assert.AreEqual(interfaceLine, RequiredLineAsSuppliedBy(precedes, kdopInterface.Full));
				Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(codeLine, interfaceLine, RequiredLineAsSuppliedBy(precedes, kdopInterface.Full), codeLine));
			}

			// A need the file spells is read where it is written, so the line still bounds it
			IWYUIncludeEntry spelledNeed = new() { Full = objectBase.File, Printable = objectBase.File, RequiredBeforeLine = interfaceLine };
			spelled[spelledNeed.Full] = codeLine - 2;
			Assert.AreEqual(kdopInterface.Full, EntererOf(spelledNeed.Full));
			Assert.AreEqual(interfaceLine, RequiredLineAsSuppliedBy(spelledNeed, kdopInterface.Full));
		}

		// A supplier that is not the first enterer: another include written above enters the need first
		IWYUIncludeEntry earlier = Recorded(meshTypesRecord, "ProxyLODMeshTypes.h");
		cpp.IncludesSeenInFile = [earlier, kdopInterface];
		Dictionary<string, int> reordered = new() { [earlier.Full] = 3, [kdopInterface.Full] = 5 };
		string? ReorderedEntererOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(cpp, reordered, need, AsWrittenOf);
		IWYUIncludeEntry enteredAbove = new() { Full = objectBase.File, Printable = objectBase.File, RequiredBeforeLine = 5 };
		Assert.AreEqual(earlier.Full, ReorderedEntererOf(enteredAbove.Full));
		Assert.AreEqual(5, IWYUMode.GetSuppliedRequiredBeforeLine(enteredAbove, kdopInterface.Full, reordered, ReorderedEntererOf));
	}

	[TestMethod]
	public void TestKeptIncludeOnTheRequiredLineThatEntersTheNeedSuppliesIt()
	{
		// WindowsPlatformFeatures.cpp: the Windows types opener is first used in the text WmfPrivate.h:4 enters, ahead of mfidl.h, so it is required
		// at 4. The matching header at 3 enters it first as written, so WmfPrivate.h was not its first enterer and 4 < 4 failed: nothing excused it,
		// and edw10 -Write added the opener after the matching header, nesting it in the one WmfPrivate.h enters
		const string Allow = "d:/p/Windows/AllowWindowsPlatformTypes.h";
		const string Hide = "d:/p/Windows/HideWindowsPlatformTypes.h";
		const string Mfidl = "c:/sdk/um/mfidl.h";
		const int FirstCodeLine = 7;
		IWYUInfo cpp = Info("WindowsPlatformFeatures.cpp");
		IWYUIncludeEntry Spelled(string printable, params string[] closure) => new() { Full = "d:/p/" + printable, Printable = printable, UnrecordedSeenClosure = ([.. closure], []) };
		IWYUIncludeEntry matching = Spelled("WindowsPlatformFeatures.h", "d:/p/CoreMinimal.h", Allow, Hide);
		IWYUIncludeEntry wmf = Spelled("WmfPrivate.h", "d:/p/CoreMinimal.h", Allow, Mfidl, Hide);
		IWYUIncludeEntry recording = Spelled("WindowsVideoRecordingSystem.h", "d:/p/CoreMinimal.h");
		cpp.IncludesSeenInFile = [matching, wmf, recording];
		Dictionary<string, int> spelled = new() { [matching.Full] = 3, [wmf.Full] = 4, [recording.Full] = 5 };
		string? EntererOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need);
		IWYUIncludeEntry allow = new() { Full = Allow, Printable = "Windows/AllowWindowsPlatformTypes.h", RequiredBeforeLine = 4, Before = [Mfidl] };

		// The as-written facts: the matching header enters the opener first, so the supplied line stays 4 and the strict check fails
		Assert.AreEqual(matching.Full, EntererOf(Allow));
		int suppliedLine = IWYUMode.GetSuppliedRequiredBeforeLine(allow, wmf.Full, spelled, EntererOf);
		Assert.AreEqual(4, suppliedLine);
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(0, spelled[wmf.Full], suppliedLine, FirstCodeLine));

		// The kept WmfPrivate.h on the required line enters the opener, so it excuses it and nothing is added, though the matching header's
		// own edits drop its route
		Assert.IsTrue(IWYUMode.IsSuppliedAtRequiredLine(wmf, spelled[wmf.Full], allow, suppliedLine));
		HashSet<string> PostEditClosureOf(IWYUIncludeEntry include) => include == matching ? ["d:/p/CoreMinimal.h"] : IWYUMode.SeenClosureOf(include, false)!;
		bool MayExcuse(IWYUIncludeEntry include, IWYUIncludeEntry need, int line)
		{
			int spelledLine = spelled.GetValueOrDefault(include.Full);
			return IWYUMode.IsPlacedAboveRequiredLine(0, spelledLine, line, FirstCodeLine) || IWYUMode.IsSuppliedAtRequiredLine(include, spelledLine, need, line);
		}
		IWYUIncludeEntry? Excuser(IWYUIncludeEntry need) => IWYUMode.FindClosureExcuser(need, cpp.IncludesSeenInFile, spelled, false, PostEditClosureOf,
			include => MayExcuse(include, need, IWYUMode.GetSuppliedRequiredBeforeLine(need, include.Full, spelled, EntererOf)));
		Assert.AreSame(wmf, Excuser(allow));

		// A kept include spelled below the required line is read after the use, and one that doesn't enter the opener supplies nothing
		spelled[wmf.Full] = 5;
		spelled[recording.Full] = 4;
		Assert.IsFalse(IWYUMode.IsSuppliedAtRequiredLine(wmf, spelled[wmf.Full], allow, 4));
		Assert.IsTrue(IWYUMode.IsSuppliedAtRequiredLine(recording, spelled[recording.Full], allow, 4));
		Assert.IsNull(Excuser(allow));
		spelled[wmf.Full] = 4;
		spelled[recording.Full] = 5;

		// An opener that must precede the include on its line stays above it
		IWYUIncludeEntry precedes = new() { Full = Allow, Printable = allow.Printable, RequiredBeforeLine = 4, Before = [Mfidl, wmf.Full] };
		Assert.IsFalse(IWYUMode.IsSuppliedAtRequiredLine(wmf, spelled[wmf.Full], precedes, 4));
		Assert.IsNull(Excuser(precedes));

		// A forward declaration used in the text WmfPrivate.h enters is supplied by it as well, and not when used above it
		IWYUForwardEntry activate = new() { Printable = "struct IMFActivate;", Present = false, Providers = [Mfidl], UseLine = 4 };
		Assert.IsTrue(IWYUMode.IsProvidedByKeptSpelledInclude(cpp, activate, [wmf], full => spelled[full], include => IWYUMode.SeenClosureOf(include, false)));
		activate.UseLine = 3;
		Assert.IsFalse(IWYUMode.IsProvidedByKeptSpelledInclude(cpp, activate, [wmf], full => spelled[full], include => IWYUMode.SeenClosureOf(include, false)));
	}

	[TestMethod]
	public void TestComputedIncludeOnTheRequiredLineDoesNotSupplyTheNeedItsOperandUses()
	{
		// PlatformBackgroundHttp.h: the COMPILED_PLATFORM_HEADER operand at 7 needs PreprocessorHelpers.h above it. The platform header it computes
		// reaches PreprocessorHelpers.h but is entered only after the operand is expanded; it excused the need, CoreMinimal.h at 5 lost its only
		// reason, and the written header failed with "expected FILENAME"
		const string Helpers = "d:/p/HAL/PreprocessorHelpers.h";
		const int FirstCodeLine = 9;
		List<string> lines = ["#pragma once", "", "// Copyright", "", "#include \"CoreMinimal.h\"", "", "#include COMPILED_PLATFORM_HEADER(PlatformBackgroundHttp.h)", "", "typedef int FBackgroundHttp;"];
		HashSet<int> computed = IWYUMode.GetComputedIncludeLines(lines);
		CollectionAssert.AreEquivalent(new[] { 7 }, computed.ToArray());
		CollectionAssert.AreEquivalent(new[] { 2, 4 }, IWYUMode.GetComputedIncludeLines(["#include <a.h>", "# include PLATFORM_HEADER", "#include_next \"b.h\"", "#include_next NEXT_HEADER", "#includes X", "// #include X"]).ToArray());

		IWYUInfo header = Info("PlatformBackgroundHttp.h");
		IWYUIncludeEntry Spelled(string printable, params string[] closure) => new() { Full = "d:/p/" + printable, Printable = printable, UnrecordedSeenClosure = ([.. closure], []) };
		IWYUIncludeEntry coreMinimal = Spelled("CoreMinimal.h", "d:/p/CoreTypes.h", Helpers);
		IWYUIncludeEntry platform = Spelled("Windows/WindowsPlatformBackgroundHttp.h", "d:/p/GenericPlatform/GenericPlatformBackgroundHttp.h", Helpers);
		IWYUIncludeEntry helpers = new() { Full = Helpers, Printable = "HAL/PreprocessorHelpers.h", RequiredBeforeLine = 7 };

		// With the platform header the only enterer, the as-written supplied line drops to 0 unless the directive is computed
		Dictionary<string, int> platformOnly = new() { [platform.Full] = 7 };
		Assert.AreEqual(0, IWYUMode.GetSuppliedRequiredBeforeLine(helpers, platform.Full, platformOnly, _ => platform.Full));
		Assert.AreEqual(7, IWYUMode.GetSuppliedRequiredBeforeLine(helpers, platform.Full, platformOnly, _ => platform.Full, computed));
		Assert.IsTrue(IWYUMode.IsSuppliedAtRequiredLine(platform, 7, helpers, 7));
		Assert.IsFalse(IWYUMode.IsSuppliedAtRequiredLine(platform, 7, helpers, 7, computed));

		// The platform header no longer excuses the need, so CoreMinimal.h above the line does and stays kept
		header.IncludesSeenInFile = [platform, coreMinimal];
		Dictionary<string, int> spelled = new() { [coreMinimal.Full] = 5, [platform.Full] = 7 };
		string? EntererOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(header, spelled, need);
		IWYUIncludeEntry? Excuser(IReadOnlySet<int>? computedLines) => IWYUMode.FindClosureExcuser(helpers, header.IncludesSeenInFile, spelled, false, null, include =>
		{
			int spelledLine = spelled.GetValueOrDefault(include.Full);
			int line = IWYUMode.GetSuppliedRequiredBeforeLine(helpers, include.Full, spelled, EntererOf, computedLines);
			return IWYUMode.IsPlacedAboveRequiredLine(include.RequiredBeforeLine, spelledLine, line, FirstCodeLine) || IWYUMode.IsSuppliedAtRequiredLine(include, spelledLine, helpers, line, computedLines);
		});
		Assert.AreSame(platform, Excuser(null));
		Assert.AreSame(coreMinimal, Excuser(computed));

		// Without CoreMinimal.h nothing excuses it, so PreprocessorHelpers.h is added above the computed include
		header.IncludesSeenInFile = [platform];
		Assert.IsNull(Excuser(computed));
	}

	[TestMethod]
	public void TestAddGoesAboveTheSpelledIncludeWithoutARecordThatEntersAnUnspelledNeedItPrecedes()
	{
		// WinVirtualKeyboardModule.cpp: wrl.h, no need and without a record, carries no seen closure, so only the graph shows it entering wrl/event.h,
		// and the Windows atomics opener goes above wrl.h:22 instead of at the line of its first use
		const string Event = "c:/sdk/winrt/wrl/event.h";
		const string Implements = "c:/sdk/winrt/wrl/implements.h";
		IWYUInfo cpp = Info("WinVirtualKeyboardModule.cpp");
		IWYUIncludeEntry header = new() { Full = "d:/p/WinVirtualKeyboardModule.h", Printable = "WinVirtualKeyboardModule.h", UnrecordedIncludes = [] };
		IWYUIncludeEntry roapi = new() { Full = "c:/sdk/roapi.h", Printable = "roapi.h", UnrecordedIncludes = [] };
		IWYUIncludeEntry wrl = new() { Full = "c:/sdk/wrl.h", Printable = "wrl.h",
			UnrecordedIncludes = [new IWYUIncludeEntry { Full = "c:/sdk/winrt/wrl/client.h", UnrecordedIncludes = [new IWYUIncludeEntry { Full = Event }] }, new IWYUIncludeEntry { Full = Implements }] };
		cpp.IncludesSeenInFile = [header, roapi, wrl];
		Dictionary<string, int> spelled = new() { [header.Full] = 3, [roapi.Full] = 21, [wrl.Full] = 22 };
		IWYUIncludeEntry atomics = new() { Full = "d:/p/Windows/AllowWindowsPlatformAtomics.h", Printable = "Windows/AllowWindowsPlatformAtomics.h", RequiredBeforeLine = 199, Before = [Event, Implements] };

		Assert.IsNull(IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, Event));
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> asWrittenMemo = new();
		HashSet<string>? AsWrittenOf(IWYUIncludeEntry include) => IWYUMode.ClosureAfterEditsOf(include, noPlans, asWrittenMemo);
		Assert.AreEqual(wrl.Full, IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, Event, AsWrittenOf));
		int EntererLineOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need, AsWrittenOf) is string enterer ? spelled[enterer] : 0;
		Assert.AreEqual(22, IWYUMode.GetRequiredBeforeLine(atomics, null, spelled, null, null, EntererLineOf));

		// Required there, inside the removed Microsoft atomics pair at 19/24, it keeps that pair instead of an opener with no closer. No need asks
		// for the seen closure of the recorded Microsoft opener, so its as-written closure shows it entering the Windows opener.
		IWYUInfo microsoftAtomics = Info("Microsoft/AllowMicrosoftPlatformAtomics.h");
		microsoftAtomics.IncludesSeenInFile = [new IWYUIncludeEntry { Full = atomics.Full, Printable = atomics.Printable }];
		IWYUIncludeEntry opener = new() { Full = microsoftAtomics.File, Printable = "Microsoft/AllowMicrosoftPlatformAtomics.h", Resolved = microsoftAtomics };
		Assert.IsFalse(IWYUMode.SeenClosureOf(opener, false)?.Contains(atomics.Full) == true);
		List<(int Open, int Close)> regions = [(18, 23)];
		Assert.AreEqual((18, 23), IWYUMode.GetWrapperRegionsKeptForAdds(regions, _ => true, [(atomics.Printable, atomics.Full, 22 - 1)], _ => AsWrittenOf(opener))?[atomics.Printable]);
		Assert.IsNull(IWYUMode.GetWrapperRegionsKeptForAdds(regions, _ => true, [(atomics.Printable, atomics.Full, 199 - 1)], _ => AsWrittenOf(opener)));

		// A seen closure, where the include has one, still decides
		wrl.UnrecordedSeenClosure = ([Implements], []);
		Assert.IsNull(IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, Event, AsWrittenOf));
		Assert.AreEqual(wrl.Full, IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, Implements, AsWrittenOf));

		// wrl.h does not enter the opener, so as a supplier it is no exception and the opener stays above it
		string? EntererOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need, AsWrittenOf);
		Assert.AreEqual(22, IWYUMode.GetRequiredBeforeLine(atomics, null, spelled, null, null, before => IWYUMode.GetUnspelledBeforeLine(atomics.Full, before, wrl.Full, EntererOf, EntererLineOf)));
	}

	[TestMethod]
	public void TestSpelledIncludeThatFirstEntersANeedStillSuppliesItAheadOfTheUnspelledNeedsItEntersAfter()
	{
		// ContentBrowserExtensions.cpp: Misc/PackageName.h:5 first enters String/FormatStringSan.h and, after it, Containers/UnrealString.h.inl, which
		// FormatStringSan.h is written before. The line of PackageName.h bounds an add of FormatStringSan.h, not PackageName.h supplying it
		const string FormatStringSan = "d:/p/String/FormatStringSan.h";
		const string UnrealStringInl = "d:/p/Containers/UnrealString.h.inl";
		IWYUInfo cpp = Info("ContentBrowserExtensions.cpp");
		IWYUIncludeEntry Spelled(string printable, params string[] closure) => new() { Full = "d:/p/" + printable, Printable = printable, UnrecordedSeenClosure = ([.. closure], []) };
		IWYUIncludeEntry packageName = Spelled("Misc/PackageName.h", FormatStringSan, UnrealStringInl);
		IWYUIncludeEntry paperSprite = Spelled("PaperSprite.h", FormatStringSan, UnrealStringInl);
		cpp.IncludesSeenInFile = [Spelled("ContentBrowserExtensions/ContentBrowserExtensions.h"), Spelled("Misc/EnumClassFlags.h"), packageName, paperSprite];
		Dictionary<string, int> spelled = new() { [cpp.IncludesSeenInFile[0].Full] = 3, [cpp.IncludesSeenInFile[1].Full] = 4, [packageName.Full] = 5, [paperSprite.Full] = 9 };
		IWYUIncludeEntry formatStringSan = new() { Full = FormatStringSan, Printable = "String/FormatStringSan.h", RequiredBeforeLine = 107, Before = [UnrealStringInl] };
		string? EntererOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need);
		int EntererLineOf(string need) => EntererOf(need) is string enterer ? spelled[enterer] : 0;
		int RequiredLineAsSuppliedBy(string supplier) =>
			IWYUMode.GetRequiredBeforeLine(formatStringSan, null, spelled, null, null, before => IWYUMode.GetUnspelledBeforeLine(formatStringSan.Full, before, supplier, EntererOf, EntererLineOf));
		const int CodeLine = 18;

		Assert.AreEqual(packageName.Full, EntererOf(FormatStringSan));
		Assert.AreEqual(packageName.Full, EntererOf(UnrealStringInl));
		Assert.AreEqual(5, IWYUMode.GetRequiredBeforeLine(formatStringSan, null, spelled, null, null, EntererLineOf));
		Assert.AreEqual(107, RequiredLineAsSuppliedBy(packageName.Full));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(0, spelled[packageName.Full], RequiredLineAsSuppliedBy(packageName.Full), CodeLine));

		// PaperSprite.h, below the first enterer, is read after UnrealString.h.inl entered, so it is bounded and does not supply it
		Assert.AreEqual(5, RequiredLineAsSuppliedBy(paperSprite.Full));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(0, spelled[paperSprite.Full], RequiredLineAsSuppliedBy(paperSprite.Full), CodeLine));
	}

	[TestMethod]
	public void TestSupplierWrittenAfterTheNeedItFirstEntersDoesNotBoundIt()
	{
		// PlacementModeModule.cpp: its matching header PlacementModeModule.h:2 first enters Containers/UnrealString.h.inl, which is written before
		// PlacementModeModule.h and AssetData/AssetData.h:45. PlacementModeModule.h enters it ahead of its own text, so as supplier it bounds nothing
		const string UnrealStringInl = "d:/p/Containers/UnrealString.h.inl";
		IWYUInfo cpp = Info("PlacementModeModule.cpp");
		IWYUIncludeEntry Spelled(string printable, params string[] closure) => new() { Full = "d:/p/" + printable, Printable = printable, UnrecordedSeenClosure = ([.. closure], []) };
		IWYUIncludeEntry matching = Spelled("PlacementModeModule.h", UnrealStringInl);
		IWYUIncludeEntry assetData = Spelled("AssetData/AssetData.h", UnrealStringInl);
		cpp.IncludesSeenInFile = [matching, assetData];
		Dictionary<string, int> spelled = new() { [matching.Full] = 2, [assetData.Full] = 45 };
		IWYUIncludeEntry inl = new() { Full = UnrealStringInl, Printable = "Containers/UnrealString.h.inl", RequiredBeforeLine = 318, Before = [matching.Full, assetData.Full] };
		string? EntererOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need);
		int RequiredLineAsSuppliedBy(string? supplier) => IWYUMode.GetRequiredBeforeLine(inl, null, spelled, null, null, null, null, supplier, EntererOf);
		const int CodeLine = 60;

		Assert.AreEqual(matching.Full, EntererOf(UnrealStringInl));
		Assert.AreEqual(2, RequiredLineAsSuppliedBy(null));
		Assert.AreEqual(45, RequiredLineAsSuppliedBy(matching.Full));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(0, spelled[matching.Full], RequiredLineAsSuppliedBy(matching.Full), CodeLine));

		// AssetData.h is not its first enterer, so the matching header still bounds it
		Assert.AreEqual(2, RequiredLineAsSuppliedBy(assetData.Full));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(0, spelled[assetData.Full], RequiredLineAsSuppliedBy(assetData.Full), CodeLine));

		// Spelled, the need parses where it is written and keeps every before
		spelled[UnrealStringInl] = 30;
		Assert.AreEqual(2, RequiredLineAsSuppliedBy(matching.Full));
	}

	[TestMethod]
	public void TestNeedReachedThroughAKeptIncludeOnceWrittenIsNotAddedAboveIt()
	{
		// DumpPackagePayloadInfoCommand.cpp: ConsoleCommandUtils.h:3 first enters String/FormatStringSan.h and Containers/UnrealString.h.inl as written,
		// and its rewrite drops both; HAL/FileManager.h:4 still enters both, FormatStringSan.h ahead of UnrealString.h.inl. As written the line of
		// ConsoleCommandUtils.h bounds FileManager.h supplying it, so FormatStringSan.h was added above the first include. Once written the file
		// first reads UnrealString.h.inl inside FileManager.h, so FileManager.h supplies it and nothing is added
		const string FormatStringSan = "d:/p/String/FormatStringSan.h";
		const string NumericLimits = "d:/p/Math/NumericLimits.h";
		const string UnrealStringInl = "d:/p/Containers/UnrealString.h.inl";
		const string Internationalization = "d:/p/Internationalization/Internationalization.h";
		IWYUIncludeEntry Spelled(string printable, params string[] closure) => new() { Full = "d:/p/" + printable, Printable = printable, UnrecordedSeenClosure = ([.. closure], []) };
		IWYUInfo cpp = Info("DumpPackagePayloadInfoCommand.cpp");
		IWYUIncludeEntry consoleCommandUtils = Spelled("ConsoleCommandUtils.h", FormatStringSan, NumericLimits, UnrealStringInl);
		IWYUIncludeEntry fileManager = Spelled("HAL/FileManager.h", FormatStringSan, NumericLimits, UnrealStringInl);
		IWYUIncludeEntry consoleManager = Spelled("HAL/IConsoleManager.h", FormatStringSan, NumericLimits, UnrealStringInl);
		cpp.IncludesSeenInFile = [consoleCommandUtils, fileManager, consoleManager];
		Dictionary<string, int> spelled = new() { [consoleCommandUtils.Full] = 3, [fileManager.Full] = 4, [consoleManager.Full] = 5 };
		Dictionary<string, HashSet<string>?> written = new()
		{
			[consoleCommandUtils.Full] = [],
			[fileManager.Full] = [FormatStringSan, NumericLimits, UnrealStringInl],
			[consoleManager.Full] = [FormatStringSan, NumericLimits, UnrealStringInl],
		};
		HashSet<string>? WrittenClosureOf(IWYUIncludeEntry include) => written.GetValueOrDefault(include.Full);
		string? EntererOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need);
		int EntererLineOf(string need) => EntererOf(need) is string enterer ? spelled[enterer] : 0;
		int RequiredLineAsSuppliedBy(IWYUIncludeEntry need, string supplier, bool atWrite) =>
			IWYUMode.GetRequiredBeforeLine(need, null, spelled, null, null, before => IWYUMode.GetUnspelledBeforeLine(need.Full, before, supplier, EntererOf, EntererLineOf,
				atWrite ? (supplier2, need2, before2) => IWYUMode.SuppliesFirstOnceWritten(cpp, spelled, supplier2, need2, before2, WrittenClosureOf) : null));
		IWYUIncludeEntry formatStringSan = new() { Full = FormatStringSan, Printable = "String/FormatStringSan.h", RequiredBeforeLine = 26, Before = [UnrealStringInl] };
		IWYUIncludeEntry numericLimits = new() { Full = NumericLimits, Printable = "Math/NumericLimits.h", RequiredBeforeLine = 74, Before = [UnrealStringInl] };
		const int CodeLine = 19;

		foreach (IWYUIncludeEntry need in new[] { formatStringSan, numericLimits })
		{
			Assert.AreEqual(3, RequiredLineAsSuppliedBy(need, fileManager.Full, false));
			Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(0, spelled[fileManager.Full], RequiredLineAsSuppliedBy(need, fileManager.Full, false), CodeLine));
			Assert.AreEqual(need.RequiredBeforeLine, RequiredLineAsSuppliedBy(need, fileManager.Full, true));
			Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(0, spelled[fileManager.Full], RequiredLineAsSuppliedBy(need, fileManager.Full, true), CodeLine));
			// IConsoleManager.h is read after FileManager.h entered UnrealString.h.inl, so it stays bounded
			Assert.AreEqual(3, RequiredLineAsSuppliedBy(need, consoleManager.Full, true));
			Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(0, spelled[consoleManager.Full], RequiredLineAsSuppliedBy(need, consoleManager.Full, true), CodeLine));
		}

		// ConsoleCommandUtils.h still entering UnrealString.h.inl once written, or with its post-edit closure unknown, keeps the bound
		written[consoleCommandUtils.Full] = [UnrealStringInl];
		Assert.AreEqual(3, RequiredLineAsSuppliedBy(formatStringSan, fileManager.Full, true));
		written[consoleCommandUtils.Full] = null;
		Assert.AreEqual(3, RequiredLineAsSuppliedBy(formatStringSan, fileManager.Full, true));
		// A supplier that does not enter the before once written is no exception
		written[consoleCommandUtils.Full] = [];
		written[fileManager.Full] = [FormatStringSan];
		Assert.AreEqual(3, RequiredLineAsSuppliedBy(formatStringSan, fileManager.Full, true));
		// Internationalization.h, which no kept include enters, stays an add
		Assert.IsNull(IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, Internationalization));
		Assert.IsFalse(cpp.IncludesSeenInFile.Any(seen => WrittenClosureOf(seen)?.Contains(Internationalization) == true));

		// GroomBindingBuilder.cpp: GroomAsset.h:7 first enters <cmath> as written, through a chain its rewrite cuts; <Eigen/Core>:37 enters <cmath> ahead of
		// Eigen's Dot.h, which <cmath> is written before. Once written <Eigen/Core> supplies <cmath> and nothing is added
		const string Cmath = "c:/sdk/cmath";
		const string Dot = "d:/p/Eigen/src/Core/Dot.h";
		IWYUInfo groom = Info("GroomBindingBuilder.cpp");
		IWYUIncludeEntry groomAsset = Spelled("GroomAsset.h", Cmath);
		IWYUIncludeEntry eigenCore = Spelled("Eigen/Core", Cmath, Dot);
		groom.IncludesSeenInFile = [Spelled("GroomBindingBuilder.h"), groomAsset, eigenCore];
		Dictionary<string, int> groomSpelled = new() { [groom.IncludesSeenInFile[0].Full] = 3, [groomAsset.Full] = 7, [eigenCore.Full] = 37 };
		Dictionary<string, HashSet<string>?> groomWritten = new() { [groom.IncludesSeenInFile[0].Full] = [], [groomAsset.Full] = [], [eigenCore.Full] = [Cmath, Dot] };
		string? GroomEntererOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(groom, groomSpelled, need);
		int GroomEntererLineOf(string need) => GroomEntererOf(need) is string enterer ? groomSpelled[enterer] : 0;
		IWYUIncludeEntry cmath = new() { Full = Cmath, Printable = "cmath", System = true, RequiredBeforeLine = 960, Before = [Dot] };
		int CmathLineAsSuppliedBy(string supplier, bool atWrite) =>
			IWYUMode.GetRequiredBeforeLine(cmath, null, groomSpelled, null, null, before => IWYUMode.GetUnspelledBeforeLine(Cmath, before, supplier, GroomEntererOf, GroomEntererLineOf,
				atWrite ? (supplier2, need2, before2) => IWYUMode.SuppliesFirstOnceWritten(groom, groomSpelled, supplier2, need2, before2, include => groomWritten.GetValueOrDefault(include.Full)) : null));
		Assert.AreEqual(37, CmathLineAsSuppliedBy(eigenCore.Full, false));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(0, groomSpelled[eigenCore.Full], CmathLineAsSuppliedBy(eigenCore.Full, false), 46));
		Assert.AreEqual(960, CmathLineAsSuppliedBy(eigenCore.Full, true));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(0, groomSpelled[eigenCore.Full], CmathLineAsSuppliedBy(eigenCore.Full, true), 46));
	}

	[TestMethod]
	public void TestExternalNeedEnteredInTimeByAKeptIncludeIsNotAdded()
	{
		// VSymBlock.cpp: Chart.h:5, which the rewrite removes, and Mesh.h:6, which it keeps, both enter Eigen's Core and Ordering.h, which Core is written
		// before; Core is required before line 6. Chart.h first entering Core bounded Ordering.h at line 5 and Core at Mesh.h's own line, so Mesh.h was
		// read after both uses and Core and Ordering.h were added above the includes. Removed, Chart.h enters nothing once written: Mesh.h supplies both
		const string Core = "d:/tp/Eigen/Core";
		const string Ordering = "d:/tp/Eigen/src/OrderingMethods/Ordering.h";
		IWYUIncludeEntry Spelled(string printable, params string[] closure) => new() { Full = "d:/p/" + printable, Printable = printable, UnrecordedSeenClosure = ([.. closure], []) };
		IWYUInfo cpp = Info("VSymBlock.cpp");
		IWYUIncludeEntry vsymBlock = Spelled("VSymBlock.h");
		IWYUIncludeEntry chart = Spelled("Chart.h", Core, Ordering);
		IWYUIncludeEntry mesh = Spelled("Mesh.h", Core, Ordering);
		cpp.IncludesSeenInFile = [vsymBlock, chart, mesh];
		cpp.Includes.Add(mesh);
		Dictionary<string, int> spelled = new() { [vsymBlock.Full] = 3, [chart.Full] = 5, [mesh.Full] = 6 };
		HashSet<string> written = [vsymBlock.Full, mesh.Full];
		HashSet<string> keptIncludePaths = [mesh.Full];
		bool IsWritten(IWYUIncludeEntry seen) => written.Contains(seen.Full);
		HashSet<string>? ClosureOf(IWYUIncludeEntry include) => IWYUMode.SeenClosureOf(include, false);
		string? EntererOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need);
		int EntererLineOf(string need) => EntererOf(need) is string enterer && spelled[enterer] > spelled[vsymBlock.Full] ? spelled[enterer] : 0;
		int BoundAsSuppliedBy(IWYUIncludeEntry need, string supplier, bool onceWritten) =>
			IWYUMode.GetRequiredBeforeLine(need, null, spelled, null, null, before => IWYUMode.GetUnspelledBeforeLine(need.Full, before, supplier, EntererOf, EntererLineOf,
				(supplier2, need2, before2) => IWYUMode.SuppliesFirstOnceWritten(cpp, spelled, supplier2, need2, before2, ClosureOf, onceWritten ? IsWritten : null)),
				IWYUMode.GetSuppliedRequiredBeforeLine(need, supplier, spelled, onceWritten ? need2 => IWYUMode.GetFirstWrittenEnterer(cpp, spelled, need2, ClosureOf, IsWritten) : EntererOf));
		HashSet<string>? ReadAfterUse(IWYUIncludeEntry need) => IWYUMode.GetIncludesSpelledOnOrAfter(spelled, IWYUMode.GetRequiredBeforeLine(need, null, spelled, null, null, EntererLineOf));
		HashSet<string>? ReadAfterUseOnceWritten(IWYUIncludeEntry need, bool onceWritten)
		{
			HashSet<string>? readAfterUse = ReadAfterUse(need);
			IWYUMode.RemoveSuppliersReadInTime(cpp, spelled, need.Full, readAfterUse, ClosureOf, supplier => BoundAsSuppliedBy(need, supplier, onceWritten));
			return readAfterUse;
		}
		bool IsAdded(IWYUIncludeEntry need, HashSet<string>? readAfterUse)
		{
			SortedSet<string> cleanedupIncludes = [];
			Dictionary<string, string> cleanedupIncludePaths = [];
			IWYUMode.KeepUnspelledExternalInclude(cpp, need, cleanedupIncludes, cleanedupIncludePaths, null, keptIncludePaths, ClosureOf, readAfterUse);
			return cleanedupIncludePaths.ContainsValue(need.Full);
		}
		IWYUIncludeEntry core = new() { Full = Core, Printable = "Core", System = true, RequiredBeforeLine = 6 };
		IWYUIncludeEntry ordering = new() { Full = Ordering, Printable = "src/OrderingMethods/Ordering.h", System = true, RequiredBeforeLine = 34, Before = [Core] };

		Assert.AreEqual(5, IWYUMode.GetRequiredBeforeLine(ordering, null, spelled, null, null, EntererLineOf));
		foreach (IWYUIncludeEntry need in new[] { core, ordering })
		{
			Assert.IsTrue(IsAdded(need, ReadAfterUse(need)));
			Assert.IsTrue(ReadAfterUseOnceWritten(need, false)!.Contains(mesh.Full));
			Assert.IsFalse(ReadAfterUseOnceWritten(need, true)!.Contains(mesh.Full));
			Assert.IsFalse(IsAdded(need, ReadAfterUseOnceWritten(need, true)));
		}
		Assert.AreEqual(0, BoundAsSuppliedBy(core, mesh.Full, true));
		Assert.AreEqual(ordering.RequiredBeforeLine, BoundAsSuppliedBy(ordering, mesh.Full, true));

		// Kept, Chart.h still enters Core ahead of Mesh.h once written, so Mesh.h stays read after both uses
		written.Add(chart.Full);
		Assert.AreEqual(6, BoundAsSuppliedBy(core, mesh.Full, true));
		Assert.AreEqual(5, BoundAsSuppliedBy(ordering, mesh.Full, true));
		foreach (IWYUIncludeEntry need in new[] { core, ordering })
		{
			Assert.IsTrue(ReadAfterUseOnceWritten(need, true)!.Contains(mesh.Full));
		}
		written.Remove(chart.Full);
	}

	[TestMethod]
	public void TestNeedReachedInTimeThroughAnExternalCarrierIsNotAdded()
	{
		// SlateQtBridgePython.cpp: SlateQtBridgePythonCall.h:5 is no need, but is kept as the carrier of Python.h, which enters assert.h; assert.h is required
		// before line 62. Only needs excused, so assert.h was added: the carrier kept for Python.h excuses it, as the need it reaches above its required line
		const string PythonH = "d:/tp/Python3/include/Python.h";
		const string AssertH = "d:/sdk/ucrt/assert.h";
		IWYUIncludeEntry Spelled(string printable, params string[] closure) => new() { Full = "d:/p/" + printable, Printable = printable, UnrecordedSeenClosure = ([.. closure], []) };
		IWYUInfo cpp = Info("SlateQtBridgePython.cpp");
		IWYUIncludeEntry own = Spelled("SlateQtBridgePython.h");
		IWYUIncludeEntry carrier = Spelled("SlateQtBridgePythonCall.h", PythonH, AssertH);
		IWYUIncludeEntry assertNeed = new() { Full = AssertH, Printable = "assert.h", System = true, RequiredBeforeLine = 62 };
		IWYUIncludeEntry python = new() { Full = PythonH, Printable = "Python.h", RequiredBeforeLine = 20 };
		cpp.IncludesSeenInFile = [own, carrier];
		cpp.Includes.Add(own);
		cpp.Includes.Add(assertNeed);
		HashSet<string> keptIncludePaths = [own.Full, assertNeed.Full];
		List<IWYUIncludeEntry> keptNeeds = [own, assertNeed];
		Dictionary<string, int> spelled = new() { [own.Full] = 3, [carrier.Full] = 5 };
		IWYUIncludeEntry? ExcuserOf(IWYUIncludeEntry need, IReadOnlySet<string>? carriers) =>
			IWYUMode.FindClosureExcuser(need, IWYUMode.GetExcusingIncludes(cpp, false, carriers), spelled, false, null,
				excuser => IWYUMode.IsPlacedAboveRequiredLine(0, spelled.GetValueOrDefault(excuser.Full), need.RequiredBeforeLine, 14));

		SortedSet<string> cleanedupIncludes = [];
		Dictionary<string, string> cleanedupIncludePaths = [];
		IWYUMode.KeepUnspelledExternalInclude(cpp, python, cleanedupIncludes, cleanedupIncludePaths, include => IWYUMode.SeenClosureOf(include, false), keptIncludePaths);
		Assert.IsTrue(cleanedupIncludePaths.ContainsValue(carrier.Full));
		Assert.IsNull(ExcuserOf(assertNeed, null));
		CollectionAssert.AreEqual(new[] { carrier }, IWYUMode.GetCarriersReachingKeptNeeds([carrier], keptNeeds, spelled, false, null, need => need.RequiredBeforeLine, 14));
		Assert.AreSame(carrier, ExcuserOf(assertNeed, new HashSet<string> { carrier.Full }));
		// A post-edit closure that no longer reaches the need credits nothing
		Assert.AreEqual(0, IWYUMode.GetCarriersReachingKeptNeeds([carrier], keptNeeds, spelled, false, include => [PythonH], need => need.RequiredBeforeLine, 14).Count);
	}

	[TestMethod]
	public void TestNeedReachedThroughAnExternalCarrierAfterItsRequiredLineIsAdded()
	{
		// As above, with the carrier spelled at line 70, below the use at 62 that needs assert.h: it is read after the use, so assert.h stays added
		const string PythonH = "d:/tp/Python3/include/Python.h";
		const string AssertH = "d:/sdk/ucrt/assert.h";
		static IWYUIncludeEntry Spelled(string printable, params string[] closure) => new() { Full = "d:/p/" + printable, Printable = printable, UnrecordedSeenClosure = ([.. closure], []) };
		IWYUInfo cpp = Info("SlateQtBridgePython.cpp");
		IWYUIncludeEntry own = Spelled("SlateQtBridgePython.h");
		IWYUIncludeEntry carrier = Spelled("SlateQtBridgePythonCall.h", PythonH, AssertH);
		IWYUIncludeEntry assertNeed = new() { Full = AssertH, Printable = "assert.h", System = true, RequiredBeforeLine = 62 };
		IWYUIncludeEntry python = new() { Full = PythonH, Printable = "Python.h", RequiredBeforeLine = 80 };
		cpp.IncludesSeenInFile = [own, carrier];
		cpp.Includes.Add(own);
		cpp.Includes.Add(assertNeed);
		HashSet<string> keptIncludePaths = [own.Full, assertNeed.Full];
		Dictionary<string, int> spelled = new() { [own.Full] = 3, [carrier.Full] = 70 };
		SortedSet<string> cleanedupIncludes = [];
		Dictionary<string, string> cleanedupIncludePaths = [];
		IWYUMode.KeepUnspelledExternalInclude(cpp, python, cleanedupIncludes, cleanedupIncludePaths, include => IWYUMode.SeenClosureOf(include, false), keptIncludePaths);
		Assert.IsTrue(cleanedupIncludePaths.ContainsValue(carrier.Full));

		Assert.AreEqual(0, IWYUMode.GetCarriersReachingKeptNeeds([carrier], [own, assertNeed], spelled, false, null, need => need.RequiredBeforeLine, 14).Count);
		Assert.IsNull(IWYUMode.FindClosureExcuser(assertNeed, IWYUMode.GetExcusingIncludes(cpp, false, new HashSet<string> { carrier.Full }), spelled, false, null,
			excuser => IWYUMode.IsPlacedAboveRequiredLine(0, spelled.GetValueOrDefault(excuser.Full), assertNeed.RequiredBeforeLine, 14)));
	}

	// Union.h's have shape: PlatformCrt.h is a need for NULL at 327, owning __stddef_null.h through its exports, and the file includes it only in the inactive
	// deprecated block. The record keeps <type_traits>:9 instead, covering __stddef_null.h and naming PlatformCrt.h in RequiredBeforeBy; its seen closure reaches
	// __stddef_null.h but never PlatformCrt.h. typeTraitsLine places the kept route; returns the need and the excuser FindClosureExcuser gives it
	static (IWYUIncludeEntry Need, IWYUIncludeEntry? Excuser) RecordSuppliedNeedExcuser(int typeTraitsLine, Func<IWYUIncludeEntry, HashSet<string>?>? postEditClosureOf = null)
	{
		const string PlatformCrtH = "d:/e/Core/Public/HAL/PlatformCrt.h";
		const string TypeTraits = "d:/msvc/include/type_traits";
		const string StddefNullH = "d:/clang/include/__stddef_null.h";
		const string StdintH = "d:/clang/include/stdint.h";
		IWYUInfo header = Info("Union.h");
		IWYUIncludeEntry common = new() { Full = "d:/u/Common.h", Printable = "uLang/Common/Common.h", Line = 5, RequiredBeforeLine = 19 };
		IWYUIncludeEntry typeTraitsRow = new() { Full = TypeTraits, Printable = "type_traits", System = true, Line = typeTraitsLine, RequiredBeforeLine = 327,
			CoverageProviders = [StdintH, StddefNullH], RequiredBeforeBy = [(PlatformCrtH, 327)] };
		header.Includes = [common, typeTraitsRow];
		header.IncludesSeenInFile = [new() { Full = common.Full, Printable = common.Printable, Line = 5 }, new() { Full = TypeTraits, Printable = "type_traits", System = true, Line = typeTraitsLine }];
		IWYUIncludeEntry platformCrt = new() { Full = PlatformCrtH, Printable = "HAL/PlatformCrt.h", RequiredBeforeLine = 327 };
		IWYUIncludeEntry typeTraitsNeed = new() { Full = TypeTraits, Printable = "type_traits", System = true, RequiredBeforeLine = 286 };
		IWYUFile.UseNeeds(header, [new() { Full = common.Full, Printable = common.Printable, RequiredBeforeLine = 19 }, typeTraitsNeed, platformCrt]);
		CollectionAssert.AreEqual(new[] { TypeTraits }, platformCrt.SuppliedThrough.Select(supplied => supplied.Carrier).ToArray());
		Assert.AreEqual(0, typeTraitsNeed.SuppliedThrough.Length);
		typeTraitsNeed.UnrecordedSeenClosure = (["d:/msvc/include/cstddef", "d:/clang/include/stddef.h", StddefNullH, StdintH], []);
		Dictionary<string, int> spelled = new() { [common.Full] = 5, [TypeTraits] = typeTraitsLine };
		return (platformCrt, IWYUMode.FindClosureExcuser(platformCrt, IWYUMode.GetExcusingIncludes(header, false), spelled, false, postEditClosureOf,
			excuser => IWYUMode.IsPlacedAboveRequiredLine(0, spelled.GetValueOrDefault(excuser.Full), platformCrt.RequiredBeforeLine, 17)));
	}

	[TestMethod]
	public void TestNeedTheRecordSuppliesThroughAKeptIncludeInTimeIsNotAdded()
	{
		Assert.AreEqual("d:/msvc/include/type_traits", RecordSuppliedNeedExcuser(9).Excuser?.Full);
		// Once written, the kept route must still reach the providers it covers
		Assert.AreEqual("d:/msvc/include/type_traits", RecordSuppliedNeedExcuser(9, include => ["d:/clang/include/__stddef_null.h", "d:/clang/include/stdint.h"]).Excuser?.Full);
		Assert.IsNull(RecordSuppliedNeedExcuser(9, include => ["d:/clang/include/stdint.h"]).Excuser);
	}

	[TestMethod]
	public void TestNeedTheRecordSuppliesThroughAKeptIncludeAfterItsRequiredLineIsAdded()
	{
		// As above, with <type_traits> spelled at 330, below NULL at 327: it is read after the use, so PlatformCrt.h stays added
		Assert.IsNull(RecordSuppliedNeedExcuser(330).Excuser);
	}

	[TestMethod]
	public void TestSupplierBoundingTheBeforeOfAnExternalNeedItEntersFirstSuppliesIt()
	{
		// ComponentPartition.cpp: Chart.h:6, kept, first enters Eigen's Core and MathFunctions.h, which Core is written before. MathFunctions.h's before
		// bounded it at Chart.h's own line, so Chart.h was read after the use and MathFunctions.h was added ahead of the Core it needs. With Chart.h as
		// the supplier it enters both itself, so nothing bounds it
		const string Core = "d:/tp/Eigen/Core";
		const string MathFunctions = "d:/tp/Eigen/src/Core/MathFunctions.h";
		IWYUIncludeEntry Spelled(string printable, params string[] closure) => new() { Full = "d:/p/" + printable, Printable = printable, UnrecordedSeenClosure = ([.. closure], []) };
		IWYUInfo cpp = Info("ComponentPartition.cpp");
		IWYUIncludeEntry componentPartition = Spelled("ComponentPartition.h");
		IWYUIncludeEntry joule = Spelled("JOULE.h");
		IWYUIncludeEntry chart = Spelled("Chart.h", Core, MathFunctions);
		IWYUIncludeEntry later = Spelled("Later.h", MathFunctions);
		cpp.IncludesSeenInFile = [componentPartition, joule, chart, later];
		cpp.Includes.Add(chart);
		Dictionary<string, int> spelled = new() { [componentPartition.Full] = 3, [joule.Full] = 5, [chart.Full] = 6, [later.Full] = 8 };
		HashSet<string> keptIncludePaths = [chart.Full];
		HashSet<string>? ClosureOf(IWYUIncludeEntry include) => IWYUMode.SeenClosureOf(include, false);
		string? EntererOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need);
		int EntererLineOf(string need) => EntererOf(need) is string enterer && spelled[enterer] > spelled[componentPartition.Full] ? spelled[enterer] : 0;
		IWYUIncludeEntry mathFunctions = new() { Full = MathFunctions, Printable = "src/Core/MathFunctions.h", System = true, RequiredBeforeLine = 40, Before = [Core] };
		int BoundAsSuppliedBy(string? supplier) => IWYUMode.GetRequiredBeforeLine(mathFunctions, null, spelled, null, null,
			before => IWYUMode.GetUnspelledBeforeLine(MathFunctions, before, supplier, EntererOf, EntererLineOf, (supplier2, need2, before2) => IWYUMode.SuppliesFirstOnceWritten(cpp, spelled, supplier2, need2, before2, ClosureOf)),
			supplier != null ? IWYUMode.GetSuppliedRequiredBeforeLine(mathFunctions, supplier, spelled, EntererOf) : null);
		HashSet<string> readAfterUse = IWYUMode.GetIncludesSpelledOnOrAfter(spelled, BoundAsSuppliedBy(null))!;
		CollectionAssert.AreEquivalent(new[] { chart.Full, later.Full }, readAfterUse.ToArray());
		SortedSet<string> cleanedupIncludes = [];
		Dictionary<string, string> cleanedupIncludePaths = [];
		IWYUMode.KeepUnspelledExternalInclude(cpp, mathFunctions, cleanedupIncludes, cleanedupIncludePaths, null, keptIncludePaths, ClosureOf, readAfterUse);
		Assert.IsTrue(cleanedupIncludePaths.ContainsValue(MathFunctions));

		Assert.AreEqual(mathFunctions.RequiredBeforeLine, BoundAsSuppliedBy(chart.Full));
		List<(string Supplier, int Bound)> readInTime = [];
		IWYUMode.RemoveSuppliersReadInTime(cpp, spelled, MathFunctions, readAfterUse, ClosureOf, supplier => BoundAsSuppliedBy(supplier), readInTime);
		CollectionAssert.AreEqual(new[] { (chart.Full, mathFunctions.RequiredBeforeLine) }, readInTime);
		// Later.h enters MathFunctions.h only after Chart.h read Core, so it stays read after the use
		CollectionAssert.AreEquivalent(new[] { later.Full }, readAfterUse.ToArray());
		cleanedupIncludes.Clear();
		cleanedupIncludePaths.Clear();
		IWYUMode.KeepUnspelledExternalInclude(cpp, mathFunctions, cleanedupIncludes, cleanedupIncludePaths, null, keptIncludePaths, ClosureOf, readAfterUse);
		Assert.AreEqual(0, cleanedupIncludePaths.Count);
	}

	[TestMethod]
	public void TestUnspelledBeforeEnteredAboveTheNeedsFirstEntererDoesNotBoundIt()
	{
		// ProxyLODPlugin.cpp: MeshMergeData.h:6, without a record, enters <ios> as written, and ProxyLODMaterialTransferUtilities.h:16 first enters
		// <deque>, which <ios> is written before. The file read <ios> without <deque>, so <ios> bounds neither an add of <deque> nor its supplier
		const string Ios = "c:/sdk/ios";
		const string Deque = "c:/sdk/deque";
		IWYUInfo cpp = Info("ProxyLODPlugin.cpp");
		IWYUIncludeEntry meshMergeData = new() { Full = "d:/p/MeshMergeData.h", Printable = "MeshMergeData.h", UnrecordedIncludes = [new IWYUIncludeEntry { Full = Ios }] };
		IWYUIncludeEntry transfer = new() { Full = "d:/p/ProxyLODMaterialTransferUtilities.h", Printable = "ProxyLODMaterialTransferUtilities.h", UnrecordedSeenClosure = ([Deque], []) };
		IWYUIncludeEntry openVdb = new() { Full = "d:/p/ProxyLODOpenVDB.h", Printable = "ProxyLODOpenVDB.h", UnrecordedSeenClosure = ([], []) };
		cpp.IncludesSeenInFile = [meshMergeData, transfer, openVdb];
		Dictionary<string, int> spelled = new() { [meshMergeData.Full] = 6, [transfer.Full] = 16, [openVdb.Full] = 28 };
		IWYUIncludeEntry deque = new() { Full = Deque, Printable = "deque", System = true, RequiredBeforeLine = 177, Before = [Ios] };
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> asWrittenMemo = new();
		string? EntererOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need, include => IWYUMode.ClosureAfterEditsOf(include, noPlans, asWrittenMemo));
		int EntererLineOf(string need) => EntererOf(need) is string enterer ? spelled[enterer] : 0;

		Assert.AreEqual(6, EntererLineOf(Ios));
		Assert.AreEqual(16, EntererLineOf(Deque));
		Assert.AreEqual(177, IWYUMode.GetRequiredBeforeLine(deque, null, spelled, null, null, before => IWYUMode.GetUnspelledBeforeLine(Deque, before, null, EntererOf, EntererLineOf)));
		Assert.AreEqual(177, IWYUMode.GetRequiredBeforeLine(deque, null, spelled, null, null, before => IWYUMode.GetUnspelledBeforeLine(Deque, before, transfer.Full, EntererOf, EntererLineOf)));

		// Entered at or above the need's first enterer, a before still bounds it
		spelled[meshMergeData.Full] = 17;
		Assert.AreEqual(16, EntererLineOf(Deque));
		Assert.AreEqual(17, IWYUMode.GetRequiredBeforeLine(deque, null, spelled, null, null, before => IWYUMode.GetUnspelledBeforeLine(Deque, before, null, EntererOf, EntererLineOf)));
	}

	[TestMethod]
	public void TestUnspelledBeforeTheMatchingHeaderNoLongerEntersOnceWrittenBoundsTheNeed()
	{
		// WindowsOpenGLPlatform.cpp: the matching header WindowsOpenGLPlatform.h:3 first enters wingdi.h through OpenGLThirdParty.h as written, so
		// wingdi.h, which <limits.h> is written before, doesn't bound it. The pass strips OpenGLThirdParty.h from the matching header, and once written
		// OpenGLDrvPrivate.h:7 first enters both, so the next run bounds <limits.h> at line 7; the write check has to as well
		IWYUInfo cpp = Info("WindowsOpenGLPlatform.cpp");
		IWYUInfo matching = Info("WindowsOpenGLPlatform.h");
		IWYUInfo thirdParty = Info("OpenGLThirdParty.h");
		IWYUInfo drvPrivate = Info("OpenGLDrvPrivate.h");
		IWYUIncludeEntry wingdi = Sees(thirdParty, null, "wingdi.h");
		Sees(matching, thirdParty, "OpenGLThirdParty.h");
		Sees(drvPrivate, thirdParty, "OpenGLThirdParty.h");
		IWYUIncludeEntry limitsSeen = Sees(drvPrivate, null, "limits.h");
		IWYUIncludeEntry seenMatching = Sees(cpp, matching, "WindowsOpenGLPlatform.h");
		IWYUIncludeEntry seenPrivate = Sees(cpp, drvPrivate, "OpenGLDrvPrivate.h");
		matching.RewrittenThisPass = true;
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new() { [matching] = new IWYUMode.PlannedIncludeEdits { Removed = [thirdParty.File] } };
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> asWrittenMemo = new();
		ConcurrentDictionary<IWYUInfo, HashSet<string>> postEditMemo = new();
		Dictionary<string, int> spelled = new() { [seenMatching.Full] = 3, [seenPrivate.Full] = 7 };
		IWYUIncludeEntry limits = new() { Full = limitsSeen.Full, Printable = "limits.h", System = true, RequiredBeforeLine = 18, Before = [wingdi.Full] };
		int RequiredLine(bool atWrite)
		{
			Func<IWYUIncludeEntry, HashSet<string>?>? postEditClosureOf = atWrite ? include => IWYUMode.ClosureAfterEditsOf(include, plans, postEditMemo) : null;
			(Func<string, string?> entererOf, _, Func<string, int> boundingLineOf) = IWYUMode.GetFirstEnterers(cpp, spelled, spelled[seenMatching.Full], postEditClosureOf,
				include => IWYUMode.ClosureAfterEditsOf(include, noPlans, asWrittenMemo));
			return IWYUMode.GetRequiredBeforeLine(limits, null, spelled, null, null, before => IWYUMode.GetUnspelledBeforeLine(limits.Full, before, null, entererOf, boundingLineOf));
		}

		Assert.AreEqual(seenMatching.Full, IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, wingdi.Full, include => IWYUMode.ClosureAfterEditsOf(include, noPlans, asWrittenMemo)));
		Assert.AreEqual(18, RequiredLine(false));
		Assert.AreEqual(seenPrivate.Full, IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, wingdi.Full, include => IWYUMode.ClosureAfterEditsOf(include, plans, postEditMemo)));
		Assert.AreEqual(7, RequiredLine(true));

		// A matching header the pass doesn't rewrite still enters wingdi.h once written
		matching.RewrittenThisPass = false;
		postEditMemo.Clear();
		Assert.AreEqual(18, RequiredLine(true));
	}

	[TestMethod]
	public void TestEntererBelowTheUseOnlyOnceWrittenIsReadAfterTheUse()
	{
		// ImGuiImplementation.cpp: ImGuiModule.h:24 first enters imgui.h through ImGuiDelegates.h as written, and imgui.h is used at line 28. The
		// pass strips ImGuiDelegates.h from ImGuiModule.h, so once written ImGuiInteroperability.h:54 first enters it. No compile has that include
		// supplying a use above its line, so at write time it is read after the use like any include below it, and imgui.h is added above the use
		IWYUInfo cpp = Info("ImGuiImplementation.cpp");
		IWYUInfo matching = Info("ImGuiImplementation.h");
		IWYUInfo module = Info("ImGuiModule.h");
		IWYUInfo delegates = Info("ImGuiDelegates.h");
		IWYUInfo interop = Info("ImGuiInteroperability.h");
		IWYUIncludeEntry imgui = Sees(delegates, null, "imgui.h");
		Sees(module, delegates, "ImGuiDelegates.h");
		Sees(interop, null, "imgui.h");
		IWYUIncludeEntry seenMatching = Sees(cpp, matching, "ImGuiImplementation.h");
		IWYUIncludeEntry seenModule = Sees(cpp, module, "ImGuiModule.h");
		IWYUIncludeEntry seenInterop = Sees(cpp, interop, "ImGuiInteroperability.h");
		module.RewrittenThisPass = true;
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new() { [module] = new IWYUMode.PlannedIncludeEdits { Removed = [delegates.File] } };
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> asWrittenMemo = new();
		ConcurrentDictionary<IWYUInfo, HashSet<string>> postEditMemo = new();
		Dictionary<string, int> spelled = new() { [seenMatching.Full] = 3, [seenModule.Full] = 24, [seenInterop.Full] = 54 };
		(Func<string, string?> entererOf, Func<string, int> entererLineOf, Func<string, int> boundingLineOf) = IWYUMode.GetFirstEnterers(cpp, spelled, 3,
			include => IWYUMode.ClosureAfterEditsOf(include, plans, postEditMemo), include => IWYUMode.ClosureAfterEditsOf(include, noPlans, asWrittenMemo));

		Assert.AreEqual(seenModule.Full, entererOf(imgui.Full));
		Assert.AreEqual(24, entererLineOf(imgui.Full));
		Assert.AreEqual(54, boundingLineOf(imgui.Full));
		HashSet<string>? readAfterUse = IWYUMode.GetIncludesReadAfterUse(cpp, spelled, 28, new HashSet<string>(), _ => true, entererOf(imgui.Full));
		Assert.IsTrue(readAfterUse!.Contains(seenInterop.Full));
	}

	[TestMethod]
	public void TestFirstEntererOfANeedItsOwnTextUsesStillSuppliesIt()
	{
		// RealTimeStylusUtils.cpp: <comdef.h>:6 first enters <rpc.h>, which comdef.h's own text uses, so the need is required above line 6. The include
		// at that line read it ahead of its use and supplies it; StylusInputUtils.h:9, read after the use, does not
		const string Rpc = "c:/sdk/rpc.h";
		IWYUInfo cpp = Info("RealTimeStylusUtils.cpp");
		IWYUIncludeEntry header = new() { Full = "d:/p/RealTimeStylusUtils.h", Printable = "RealTimeStylusUtils.h", UnrecordedSeenClosure = ([], []) };
		IWYUIncludeEntry comdef = new() { Full = "c:/sdk/comdef.h", Printable = "comdef.h", System = true, UnrecordedSeenClosure = ([Rpc], []) };
		IWYUIncludeEntry stylusInputUtils = new() { Full = "d:/p/StylusInputUtils.h", Printable = "StylusInputUtils.h", UnrecordedSeenClosure = ([], []) };
		cpp.IncludesSeenInFile = [header, comdef, stylusInputUtils];
		Dictionary<string, int> spelled = new() { [header.Full] = 3, [comdef.Full] = 6, [stylusInputUtils.Full] = 9 };
		IWYUIncludeEntry rpc = new() { Full = Rpc, Printable = "rpc.h", System = true, RequiredBeforeLine = 6, Before = [comdef.Full] };

		Assert.AreEqual(comdef.Full, IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, Rpc));
		int requiredLine = IWYUMode.GetRequiredBeforeLine(rpc, null, spelled);
		Assert.AreEqual(6, requiredLine);
		CollectionAssert.AreEquivalent(new[] { stylusInputUtils.Full }, IWYUMode.GetIncludesSpelledOnOrAfter(spelled, requiredLine, comdef.Full, requiredLine)!.ToArray());

		// Required above a line above it, the first enterer is read after the use too
		CollectionAssert.AreEquivalent(new[] { comdef.Full, stylusInputUtils.Full }, IWYUMode.GetIncludesSpelledOnOrAfter(spelled, 5, comdef.Full, 5)!.ToArray());
	}

	[TestMethod]
	public void TestFirstEntererOfANeedRequiredAboveAnEarlierSpelledIncludeStillSuppliesIt()
	{
		// PCGLoadAlembicElement.cpp: <xtree> is required above <string>:14, which it is written before, and first entered by <Alembic/AbcCoreOgawa/All.h>:29,
		// which also enters <ios>, another before. The file as written compiles with it entered there, so the enterer supplies it; AbcGeom/All.h:30 does not
		const string Xtree = "c:/sdk/xtree";
		const string Ios = "c:/sdk/ios";
		IWYUInfo cpp = Info("PCGLoadAlembicElement.cpp");
		IWYUIncludeEntry str = new() { Full = "c:/sdk/string", Printable = "string", System = true, UnrecordedSeenClosure = ([], []) };
		IWYUIncludeEntry ogawa = new() { Full = "d:/a/AbcCoreOgawa/All.h", Printable = "Alembic/AbcCoreOgawa/All.h", System = true, UnrecordedSeenClosure = ([Xtree, Ios], []) };
		IWYUIncludeEntry geom = new() { Full = "d:/a/AbcGeom/All.h", Printable = "Alembic/AbcGeom/All.h", UnrecordedSeenClosure = ([Xtree, Ios], []) };
		cpp.IncludesSeenInFile = [str, ogawa, geom];
		Dictionary<string, int> spelled = new() { [str.Full] = 14, [ogawa.Full] = 29, [geom.Full] = 30 };
		IWYUIncludeEntry xtree = new() { Full = Xtree, Printable = "xtree", System = true, RequiredBeforeLine = 14, Before = [str.Full, Ios] };
		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> noPlans = [];
		ConcurrentDictionary<IWYUInfo, HashSet<string>> asWrittenMemo = new();
		string? EntererOf(string need) => IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need, include => IWYUMode.ClosureAfterEditsOf(include, noPlans, asWrittenMemo));
		int EntererLineOf(string need) => EntererOf(need) is string enterer ? spelled[enterer] : 0;
		int RequiredLineOf(IWYUIncludeEntry need, Dictionary<string, int>? moved) => IWYUMode.GetRequiredBeforeLine(need, null, spelled, moved, null, before => IWYUMode.GetUnspelledBeforeLine(Xtree, before, ogawa.Full, EntererOf, EntererLineOf));

		Assert.AreEqual(ogawa.Full, EntererOf(Xtree));
		int requiredLine = RequiredLineOf(xtree, null);
		Assert.AreEqual(14, requiredLine);
		int entererRequiredLine = RequiredLineOf(IWYUMode.GetNeedAsFirstEntered(xtree, spelled, null), null);
		Assert.AreEqual(0, entererRequiredLine);
		CollectionAssert.AreEquivalent(new[] { str.Full, geom.Full }, IWYUMode.GetIncludesSpelledOnOrAfter(spelled, requiredLine, ogawa.Full, entererRequiredLine)!.ToArray());

		// Moved above the enterer by the plan, <string> holds it to that line
		Dictionary<string, int> moved = new() { [str.Full] = 12 };
		entererRequiredLine = RequiredLineOf(IWYUMode.GetNeedAsFirstEntered(xtree, spelled, moved), moved);
		Assert.AreEqual(12, entererRequiredLine);
		CollectionAssert.AreEquivalent(new[] { str.Full, ogawa.Full, geom.Full }, IWYUMode.GetIncludesSpelledOnOrAfter(spelled, RequiredLineOf(xtree, moved), ogawa.Full, entererRequiredLine)!.ToArray());
	}

	[TestMethod]
	public void TestGroupRunsOverNestedBlocksAndSystemIncludesAndEndsAtADefine()
	{
		// EOSVoiceChatUser.cpp: a __has_include block defining a macro sits between two sorted runs
		string[] lines =
		[
			"#include \"EOSVoiceChatUser.h\"",
			"",
			"#include \"Async/Async.h\"",
			"#include \"EOSVoiceChat.h\"",
			"#if WITH_EOSVOICECHAT_TRACE",
			"#include \"Trace.h\"",
			"#endif",
			"#include <atomic>",
			"#if __has_include(\"eos_rtc.h\")",
			"#include \"eos_rtc.h\"",
			"#define EOS_WITH_RTCUSER 1",
			"#endif",
			"#include \"HAL/IConsoleManager.h\"",
			"#include \"VoiceChatErrors.h\"",
			"",
			"int32 Value = 0;",
		];
		Assert.AreEqual(12, SlotAnchor(lines, "#include \"Math/Range.h\"", 13, 0, out _));
		Assert.AreEqual(11, SlotAnchor(lines, "#include \"Async/Future.h\"", 13, 0, out _));
		Assert.AreEqual(2, SlotAnchor(lines, "#include \"Containers/Map.h\"", 7, 0, out _));
		Assert.AreEqual(3, SlotAnchor(lines, "#include \"HAL/Event.h\"", 7, 0, out _));
	}

	[TestMethod]
	public void TestConditionalAddSlotsInsideItsBranch()
	{
		string[] lines = ["#include \"A.h\"", "#if WITH_EDITOR", "#include \"Editor/B.h\"", "#include \"Editor/D.h\"", "#endif"];
		Assert.AreEqual(2, SlotAnchor(lines, "#include \"Editor/C.h\"", 3, -1, out _));
		Assert.AreEqual(1, SlotAnchor(lines, "#include \"0.h\"", 3, -1, out _));
	}

	[TestMethod]
	public void TestWithoutANormalGroupAddsStartOneBeforeTheInlineGeneratedInclude()
	{
		// Configurable.cpp: only the matching include and the inline generated one come before the #if around all code
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"Configurable.h\"",
			"",
			"#include UE_INLINE_GENERATED_CPP_BY_NAME(Configurable)",
			"",
			"#if WITH_EDITORONLY_DATA",
			"#include \"ConfigurableSettings.h\"",
			"",
			"namespace ConfigurablePrivate {}",
			"#endif",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		Assert.AreEqual(-1, IWYUMode.GetNormalIncludeGroupEnd(lines, blocks, parents, codeBlock, 2, 4, 9, _ => false));
		Assert.AreEqual(4, IWYUMode.GetInlineGeneratedIncludeLine(lines, 2, 9));
		Assert.AreEqual(-1, IWYUMode.GetInlineGeneratedIncludeLine(lines, 4, 9));

		Assert.AreEqual(3, SlotAnchor(lines, "#include \"Engine/Engine.h\"", 3, 2, out bool inGroup));
		Assert.IsFalse(inGroup);
		Assert.AreEqual(4, SlotAnchor(lines, "#include \"Engine/Engine.h\"", 4, 2, out inGroup));
		Assert.IsFalse(inGroup);
	}

	[TestMethod]
	public void TestNormalGroupIsTheFirstIncludeBlocksLastKeptInclude()
	{
		string[] lines = ["#include \"Match.h\"", "", "#include \"A.h\"", "#include \"B.h\"", "#include \"Foo.generated.h\"", "", "int32 Value = 0;"];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		Assert.AreEqual(3, IWYUMode.GetNormalIncludeGroupEnd(lines, blocks, parents, 0, 0, lines.Length, 6, _ => false));
		Assert.AreEqual(2, IWYUMode.GetNormalIncludeGroupEnd(lines, blocks, parents, 0, 0, lines.Length, 6, index => index == 3));
		Assert.AreEqual(-1, IWYUMode.GetNormalIncludeGroupEnd(lines, blocks, parents, 0, 3, lines.Length, 6, _ => false));
	}

	[TestMethod]
	public void TestIncludeLinesCompareIgnoringCaseFirst()
	{
		string[] lines = ["#include \"hTTP.h\"", "#include \"Http.h\"", "#include \"HAL/IConsoleManager.h\""];
		CollectionAssert.AreEqual(new[] { lines[2], lines[1], lines[0] }, lines.Order(IWYUMode.IncludeLineComparer).ToArray());
		Assert.AreEqual("Engine/Engine.h", IWYUMode.GetQuotedIncludePath("  #  include \"Engine/Engine.h\" // why"));
		Assert.IsNull(IWYUMode.GetQuotedIncludePath("#include <atomic>"));
		Assert.IsNull(IWYUMode.GetQuotedIncludePath("#include UE_INLINE_GENERATED_CPP_BY_NAME(X)"));
	}

	[TestMethod]
	public void TestOnlyTheFilesThisPassWritesProjectTheirRemovals()
	{
		IWYUInfo dependent = Info("Game/Dependent.cpp");
		IWYUInfo middle = Info("Plugin/Middle.h");
		IWYUInfo provider = Info("Plugin/Provider.h");
		dependent.Source = new IWYUFile();
		middle.Source = new IWYUFile();
		Sees(dependent, middle, "Middle.h");
		dependent.RecommendedIncludePaths.Add(middle.File);
		Sees(middle, provider, "Provider.h");
		Dictionary<string, IWYUInfo> infos = new[] { dependent, middle, provider }.ToDictionary(info => info.File);

		HashSet<string> ClosureOfDependent(params string[] updated)
		{
			HashSet<string> validPaths = [.. updated.Select(path => "d:/p/" + path)];
			foreach (IWYUInfo info in new[] { dependent, middle })
			{
				info.Projected = IWYUMode.IsValidForUpdate(info, validPaths, false);
				info.RewrittenThisPass = info.Projected;
				info.KeptForDependents = null;
			}
			HashSet<string> seen = [];
			IWYUMode.CalculateTransitive(dependent, dependent, seen, [], true, true);
			return seen;
		}
		HashSet<string>? KeptByMiddle()
		{
			ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
			plans[middle] = new IWYUMode.PlannedIncludeEdits { Removed = [provider.File] };
			IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
			return middle.KeptForDependents;
		}

		CollectionAssert.Contains(ClosureOfDependent("Game/").ToArray(), provider.File);

		CollectionAssert.DoesNotContain(ClosureOfDependent("Game/", "Plugin/").ToArray(), provider.File);
		Assert.IsNull(KeptByMiddle());

		dependent.Includes.Add(new IWYUIncludeEntry { Full = provider.File, Printable = "Provider.h", Resolved = provider });
		ClosureOfDependent("Plugin/");
		CollectionAssert.AreEqual(new[] { provider.File }, KeptByMiddle()!.ToArray());
	}

	[TestMethod]
	public void TestHeaderOfAModuleWithoutIWYUSupportKeepsTheRemovalsOnTheRouteToWhatItsMacroExpansionsNeed()
	{
		// HarmonixMetasound (IWYUSupport.None): Common.h expands DECLARE_METASOUND_PARAM_EXTERN from the managed MetasoundParamHelper.h,
		// whose record needs only CoreTypes.h, so its plan removes MetasoundVertex.h; the expander's own header record needs it.
		IWYUInfo common = Info("HarmonixMetasound/Public/HarmonixMetasound/Common.h");
		IWYUInfo paramHelper = Info("MetasoundGraphCore/Public/MetasoundParamHelper.h");
		IWYUInfo dataReference = Info("MetasoundGraphCore/Public/MetasoundDataReference.h");
		IWYUInfo vertex = Info("MetasoundGraphCore/Public/MetasoundVertex.h");
		IWYUInfo coreTypes = Info("Core/Public/CoreTypes.h");
		foreach (IWYUInfo info in new[] { common, paramHelper, dataReference })
		{
			info.Source = new IWYUFile();
		}
		Sees(common, paramHelper, "MetasoundParamHelper.h");
		Sees(paramHelper, coreTypes, "CoreTypes.h");
		Sees(paramHelper, dataReference, "MetasoundDataReference.h");
		Sees(paramHelper, vertex, "MetasoundVertex.h");
		Sees(dataReference, vertex, "MetasoundVertex.h");
		paramHelper.Includes.Add(new IWYUIncludeEntry { Full = coreTypes.File, Printable = "CoreTypes.h", Resolved = coreTypes });
		common.Includes.Add(new IWYUIncludeEntry { Full = vertex.File, Printable = "MetasoundVertex.h", Resolved = vertex });
		Dictionary<string, IWYUInfo> infos = new[] { common, paramHelper, dataReference, vertex, coreTypes }.ToDictionary(info => info.File);

		// The module's header is never planned nor written; the managed headers are
		common.Projected = IWYUMode.IsValidForUpdate(common, null, true);
		Assert.IsFalse(common.Projected);
		paramHelper.Projected = true;
		dataReference.Projected = true;

		HashSet<string>? Kept(IWYUInfo info) => info.KeptForDependents;
		void Plan(bool removeAll)
		{
			foreach (IWYUInfo info in infos.Values)
			{
				info.KeptForDependents = null;
			}
			ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
			plans[paramHelper] = new IWYUMode.PlannedIncludeEdits { Removed = removeAll ? [dataReference.File, vertex.File] : [vertex.File] };
			if (removeAll)
			{
				plans[dataReference] = new IWYUMode.PlannedIncludeEdits { Removed = [vertex.File] };
			}
			IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
		}

		// The route through MetasoundDataReference.h still supplies it, so nothing is kept
		Plan(false);
		Assert.IsNull(Kept(paramHelper));

		// Every route is cut: the one removal on the shortest route is kept, the other planned removals stay planned
		Plan(true);
		CollectionAssert.AreEqual(new[] { vertex.File }, Kept(paramHelper)!.ToArray());
		Assert.IsNull(Kept(dataReference));
		Assert.IsNull(Kept(common));

		// A header IWYU rewrites adds what it needs itself, so the same need keeps nothing
		common.Projected = true;
		Plan(true);
		Assert.IsNull(Kept(paramHelper));
		Assert.IsNull(Kept(dataReference));
	}

	[TestMethod]
	public void TestSourceOfAModuleWithoutIWYUSupportKeepsEveryRemovalAlongWhatItsTextIncludes()
	{
		// TextureFormatOodle (IWYUSupport.None) is never compiled by IWYU; its text reaches TextureBuildFunction.h through a header no record enters
		IWYUInfo oodle = Info("TextureFormatOodle/Private/TextureFormatOodle.cpp");
		IWYUInfo oodleShared = Info("TextureFormatOodle/Private/OodleShared.h");
		IWYUInfo buildFunction = Info("DerivedDataCache/Public/TextureBuildFunction.h");
		IWYUInfo buildVersion = Info("DerivedDataCache/Public/DerivedDataBuildVersion.h");
		IWYUInfo guid = Info("Core/Public/Misc/Guid.h");
		IWYUInfo unrelated = Info("Engine/Public/Unrelated.h");
		IWYUInfo unrelatedProvider = Info("Engine/Public/UnrelatedProvider.h");
		Sees(oodle, oodleShared, "OodleShared.h");
		Sees(oodleShared, buildFunction, "TextureBuildFunction.h");
		Sees(buildFunction, buildVersion, "DerivedDataBuildVersion.h");
		Sees(buildVersion, guid, "Misc/Guid.h");
		Sees(unrelated, unrelatedProvider, "UnrelatedProvider.h");
		Dictionary<string, IWYUInfo> infos = new[] { buildFunction, buildVersion, guid, unrelated, unrelatedProvider }.ToDictionary(info => info.File);
		Dictionary<string, IWYUInfo> textInfos = new(infos) { [oodle.File] = oodle, [oodleShared.File] = oodleShared };

		List<IWYUMode.OpaqueDependent> opaque = IWYUMode.GetOpaqueDependents(infos, textInfos, [oodle.File]);
		Assert.AreEqual(1, opaque.Count);
		CollectionAssert.AreEqual(new[] { buildFunction.File }, opaque[0].Entries);

		ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
		plans[buildFunction] = new IWYUMode.PlannedIncludeEdits { Removed = [buildVersion.File] };
		plans[buildVersion] = new IWYUMode.PlannedIncludeEdits { Removed = [guid.File] };
		plans[unrelated] = new IWYUMode.PlannedIncludeEdits { Removed = [unrelatedProvider.File] };
		IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance, null, opaque);
		CollectionAssert.AreEqual(new[] { buildVersion.File }, buildFunction.KeptForDependents!.ToArray());
		CollectionAssert.AreEqual(new[] { guid.File }, buildVersion.KeptForDependents!.ToArray());
		Assert.IsNull(unrelated.KeptForDependents);

		// The confirm rounds and the release of unneeded keeps decide the same keeps again
		IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance, null, opaque);
		Assert.AreEqual(0, IWYUMode.ReleaseUnneededKeeps(infos, plans, NullLogger.Instance, null, opaque).Count);
		CollectionAssert.AreEqual(new[] { buildVersion.File }, buildFunction.KeptForDependents!.ToArray());
		CollectionAssert.AreEqual(new[] { guid.File }, buildVersion.KeptForDependents!.ToArray());
		Assert.IsNull(unrelated.KeptForDependents);
	}

	[TestMethod]
	public void TestKeepForAModuleWithoutIWYUSupportSurvivesTheReleaseOnceThePlanKeepsIt()
	{
		// The header needs Provider.h but another include delivers it, so its first plan removes it; kept for the opaque source, the plan
		// that follows keeps it and edits nothing, and the release must not hand it back to be removed and kept again every round
		IWYUInfo source = Info("NoIWYU/Private/NoIWYU.cpp");
		IWYUInfo header = Info("Engine/Public/Header.h");
		IWYUInfo provider = Info("Engine/Public/Provider.h");
		IWYUInfo deliverer = Info("Engine/Public/Deliverer.h");
		Sees(source, header, "Header.h");
		Sees(header, provider, "Provider.h");
		Sees(header, deliverer, "Deliverer.h");
		Sees(deliverer, provider, "Provider.h");
		header.RecommendedIncludePaths.Add(provider.File);
		header.RecommendedIncludePaths.Add(deliverer.File);
		Dictionary<string, IWYUInfo> infos = new[] { header, provider, deliverer }.ToDictionary(info => info.File);
		Dictionary<string, IWYUInfo> textInfos = new(infos) { [source.File] = source };
		List<IWYUMode.OpaqueDependent> opaque = IWYUMode.GetOpaqueDependents(infos, textInfos, [source.File]);

		ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
		plans[header] = new IWYUMode.PlannedIncludeEdits { Removed = [provider.File] };
		IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance, null, opaque);
		Assert.IsTrue(header.KeptForDependents!.Contains(provider.File));
		HashSet<string> kept = [.. header.KeptForDependents];

		plans.TryRemove(header, out _);
		Assert.AreEqual(0, IWYUMode.ReleaseUnneededKeeps(infos, plans, NullLogger.Instance, null, opaque).Count);
		Assert.IsTrue(header.KeptForDependents!.SetEquals(kept));
		IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance, null, opaque);
		Assert.IsTrue(header.KeptForDependents!.SetEquals(kept));
	}

	[TestMethod]
	public void TestRouteKeptForAModuleWithoutIWYUSupportEntersANeedAheadBeforeAnyOtherDependentKeepsOne()
	{
		// MovieSceneConstraintChannelHelper.cpp needs Quat.h ahead of a later include. As written its .inl enters it first through
		// MovieSceneBoolChannel.h > MovieSceneCommonHelpers.h > CoreMinimal.h, whose removal is planned, and next through RealCurve.h, which an
		// IWYUSupport.None source includes, so its whole closure is kept. The release took that closure as removed while it judged the order, kept
		// the removed chain for it, and the re-plan after the write released it again.
		IWYUInfo opaqueSource = Info("NoIWYU/Private/NoIWYU.cpp");
		IWYUInfo cpp = Info("MovieSceneTools/Private/Constraints/MovieSceneConstraintChannelHelper.cpp");
		IWYUInfo inl = Info("MovieSceneTools/Public/Constraints/MovieSceneConstraintChannelHelper.inl");
		IWYUInfo chain = Info("MovieScene/Public/MovieSceneCommonHelpers.h");
		IWYUInfo realCurve = Info("Engine/Public/Curves/RealCurve.h");
		IWYUInfo coreMinimal = Info("Core/Public/CoreMinimal.h");
		IWYUInfo quat = Info("Core/Public/Math/Quat.h");
		IWYUInfo later = Info("MovieSceneTools/Public/Later.h");
		IWYUInfo afterLater = Info("MovieSceneTools/Public/AfterLater.h");
		foreach (IWYUInfo info in new[] { cpp, inl, chain, realCurve, coreMinimal, later, afterLater })
		{
			info.Source = new IWYUFile();
		}
		Sees(opaqueSource, realCurve, "Curves/RealCurve.h");
		Sees(cpp, inl, "Constraints/MovieSceneConstraintChannelHelper.inl").Line = 3;
		Sees(cpp, later, "Later.h").Line = 5;
		Sees(inl, chain, "MovieSceneCommonHelpers.h").Line = 3;
		Sees(inl, realCurve, "Curves/RealCurve.h").Line = 4;
		Sees(chain, coreMinimal, "CoreMinimal.h").Line = 3;
		Sees(realCurve, coreMinimal, "CoreMinimal.h").Line = 3;
		Sees(coreMinimal, quat, "Math/Quat.h").Line = 3;
		Sees(cpp, afterLater, "AfterLater.h").Line = 7;
		Sees(afterLater, quat, "Math/Quat.h").Line = 3;
		cpp.Includes.Add(new IWYUIncludeEntry { Full = quat.File, Printable = "Math/Quat.h", Resolved = quat, RequiredBeforeLine = 20, Before = [later.File] });
		cpp.IsCpp = true;
		Dictionary<string, IWYUInfo> infos = new[] { cpp, inl, chain, realCurve, coreMinimal, quat, later, afterLater }.ToDictionary(info => info.File);
		Dictionary<string, IWYUInfo> textInfos = new(infos) { [opaqueSource.File] = opaqueSource };
		List<IWYUMode.OpaqueDependent> opaque = IWYUMode.GetOpaqueDependents(infos, textInfos, [opaqueSource.File]);
		CollectionAssert.AreEqual(new[] { realCurve.File }, opaque[0].Entries);

		ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
		plans[chain] = new IWYUMode.PlannedIncludeEdits { Removed = [coreMinimal.File] };
		IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance, null, opaque);
		Assert.IsNull(chain.KeptForDependents);
		Assert.IsTrue(realCurve.KeptForDependents!.Contains(coreMinimal.File));

		// The release decides the same keeps
		Assert.AreEqual(0, IWYUMode.ReleaseUnneededKeeps(infos, plans, NullLogger.Instance, null, opaque).Count);
		Assert.IsNull(chain.KeptForDependents);

		// A removal the plans make along the closure is kept for the opaque source before the order is judged too
		ResetKeeps();
		plans[realCurve] = new IWYUMode.PlannedIncludeEdits { Removed = [coreMinimal.File] };
		IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance, null, opaque);
		Assert.IsNull(chain.KeptForDependents);
		Assert.IsTrue(realCurve.KeptForDependents!.Contains(coreMinimal.File));
		Assert.AreEqual(0, IWYUMode.ReleaseUnneededKeeps(infos, plans, NullLogger.Instance, null, opaque).Count);
		Assert.IsNull(chain.KeptForDependents);

		// Without the opaque source's route the chain is what enters it ahead
		ResetKeeps();
		plans.TryRemove(realCurve, out _);
		IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
		Assert.IsNull(chain.KeptForDependents);
		ResetKeeps();
		plans[realCurve] = new IWYUMode.PlannedIncludeEdits { Removed = [coreMinimal.File] };
		IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
		CollectionAssert.AreEqual(new[] { coreMinimal.File }, chain.KeptForDependents!.ToArray());

		void ResetKeeps()
		{
			foreach (IWYUInfo info in infos.Values)
			{
				info.KeptForDependents = null;
			}
		}
	}

	[TestMethod]
	public void TestSourceOfAModuleWithoutIWYUSupportThatReachesNoRemovalKeepsNothing()
	{
		IWYUInfo source = Info("NoIWYU/Private/NoIWYU.cpp");
		IWYUInfo header = Info("Core/Public/CoreMinimal.h");
		IWYUInfo removing = Info("Engine/Public/Removing.h");
		IWYUInfo removed = Info("Engine/Public/Removed.h");
		Sees(source, header, "CoreMinimal.h");
		Sees(removing, removed, "Removed.h");
		Dictionary<string, IWYUInfo> infos = new[] { header, removing, removed }.ToDictionary(info => info.File);
		Dictionary<string, IWYUInfo> textInfos = new(infos) { [source.File] = source };

		List<IWYUMode.OpaqueDependent> opaque = IWYUMode.GetOpaqueDependents(infos, textInfos, [source.File]);
		CollectionAssert.AreEqual(new[] { header.File }, opaque.Single().Entries);
		ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
		plans[removing] = new IWYUMode.PlannedIncludeEdits { Removed = [removed.File] };
		IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance, null, opaque);
		Assert.IsNull(removing.KeptForDependents);
		Assert.IsNull(header.KeptForDependents);
	}

	[TestMethod]
	public void TestUnitWhoseRecordSeesNoIncludeKeepsEveryRemovalAlongWhatItsTextIncludes()
	{
		// NessTestUECore.cpp is wholly inside #if WITH_TESTS && !defined(PLATFORM_COMPILER_IWYU), so its record sees no include and its
		// text includes are conditional
		IWYUInfo unit = Info("Ness/Private/Tests/NessTestUECore.cpp");
		IWYUInfo testHeader = Info("Ness/Public/NessTest.h");
		IWYUInfo coreHeader = Info("Core/Public/CoreMinimal.h");
		IWYUInfo other = Info("Ness/Private/Other.cpp");
		IWYUInfo leaf = Info("Ness/Public/Leaf.h");
		unit.Source = new IWYUFile { Files = [unit] };
		other.Source = new IWYUFile { Files = [leaf, other] };
		leaf.Source = other.Source;
		testHeader.Source = new IWYUFile();
		Sees(other, leaf, "Leaf.h");
		Sees(testHeader, coreHeader, "CoreMinimal.h");
		Dictionary<string, IWYUInfo> infos = new[] { unit, testHeader, coreHeader, other, leaf }.ToDictionary(info => info.File);

		List<IWYUInfo> units = IWYUMode.GetUnitsWithoutSeenIncludes(infos);
		CollectionAssert.AreEqual(new[] { unit }, units);

		IWYUInfo unitText = new() { File = unit.File, ConditionalTextIncludes = [testHeader.File] };
		Dictionary<string, IWYUInfo> textInfos = new(infos) { [unit.File] = unitText };
		List<IWYUMode.OpaqueDependent> opaque = IWYUMode.GetOpaqueDependents(infos, textInfos, [unit.File]);
		CollectionAssert.AreEqual(new[] { testHeader.File }, opaque.Single().Entries);

		ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
		plans[testHeader] = new IWYUMode.PlannedIncludeEdits { Removed = [coreHeader.File] };
		IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance, null, opaque);
		CollectionAssert.AreEqual(new[] { coreHeader.File }, testHeader.KeptForDependents!.ToArray());
	}

	[TestMethod]
	public void TestUnitWhoseRecordAndTextHaveNoIncludeKeepsNothing()
	{
		IWYUInfo unit = Info("Game/Private/Empty.cpp");
		IWYUInfo header = Info("Game/Public/Header.h");
		IWYUInfo removed = Info("Core/Public/CoreMinimal.h");
		unit.Source = new IWYUFile { Files = [unit] };
		Sees(header, removed, "CoreMinimal.h");
		Dictionary<string, IWYUInfo> infos = new[] { unit, header, removed }.ToDictionary(info => info.File);
		CollectionAssert.AreEqual(new[] { unit }, IWYUMode.GetUnitsWithoutSeenIncludes(infos));

		Dictionary<string, IWYUInfo> textInfos = new(infos) { [unit.File] = new IWYUInfo { File = unit.File } };
		List<IWYUMode.OpaqueDependent> opaque = IWYUMode.GetOpaqueDependents(infos, textInfos, [unit.File]);
		Assert.AreEqual(0, opaque.Count);
		ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
		plans[header] = new IWYUMode.PlannedIncludeEdits { Removed = [removed.File] };
		IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance, null, opaque);
		Assert.IsNull(header.KeptForDependents);
	}

	[TestMethod]
	public void TestHeaderOfAModuleWithoutIWYUSupportKeepsTheRouteToTheProviderOfAForwardDeclarationItNeeds()
	{
		// HarmonixMetasound (IWYUSupport.None): Common.h:98 needs the forward declaration of Metasound::FVertexNumericMetadata, which only
		// MetasoundVertexNumericMetadata.h provides, entered through Common.h:5 MetasoundParamHelper.h > MetasoundVertex.h
		IWYUInfo common = Info("HarmonixMetasound/Public/HarmonixMetasound/Common.h");
		IWYUInfo paramHelper = Info("MetasoundGraphCore/Public/MetasoundParamHelper.h");
		IWYUInfo vertex = Info("MetasoundGraphCore/Public/MetasoundVertex.h");
		IWYUInfo numericMetadata = Info("MetasoundGraphCore/Public/MetasoundVertexNumericMetadata.h");
		foreach (IWYUInfo info in new[] { common, paramHelper, vertex })
		{
			info.Source = new IWYUFile();
		}
		Sees(common, paramHelper, "MetasoundParamHelper.h").Line = 5;
		Sees(paramHelper, vertex, "MetasoundVertex.h").Line = 5;
		Sees(vertex, numericMetadata, "MetasoundVertexNumericMetadata.h");
		common.ForwardDeclarations.Add(new IWYUForwardEntry { Printable = "namespace Metasound { struct FVertexNumericMetadata; }", Present = false, Providers = [numericMetadata.File] });
		paramHelper.Projected = true;
		vertex.Projected = true;
		Dictionary<string, IWYUInfo> infos = new[] { common, paramHelper, vertex, numericMetadata }.ToDictionary(info => info.File);

		void Plan()
		{
			foreach (IWYUInfo info in infos.Values)
			{
				info.KeptForDependents = null;
			}
			ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
			plans[paramHelper] = new IWYUMode.PlannedIncludeEdits { Removed = [vertex.File] };
			IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
		}

		Assert.AreEqual(0, common.Includes.Count);
		Plan();
		CollectionAssert.AreEqual(new[] { vertex.File }, paramHelper.KeptForDependents!.ToArray());

		// The managed header's own include already supplies the provider, so nothing is held
		Sees(paramHelper, numericMetadata, "MetasoundVertexNumericMetadata.h").Line = 6;
		Plan();
		Assert.IsNull(paramHelper.KeptForDependents);
	}

	[TestMethod]
	public void TestHeaderWhosePlanAddsAForwardDeclarationProvidesItToDependents()
	{
		// CharacterAutorigTemplateWarpTests.cpp needs only the forward declaration of FDynamicMesh3, entered through CharacterAutorigTestScenes.h,
		// which includes DynamicMesh3.h and CharacterAutorigTestFixtures.h; both plans remove DynamicMesh3.h and the fixtures' plan adds the declaration
		const string Declaration = "namespace UE { namespace Geometry { class FDynamicMesh3; } }";
		IWYUInfo tests = Info("CharacterAutorigTemplateWarp/Private/Tests/CharacterAutorigTemplateWarpTests.cpp");
		IWYUInfo scenes = Info("CharacterAutorigCore/Internal/Tests/CharacterAutorigTestScenes.h");
		IWYUInfo fixtures = Info("CharacterAutorigCore/Internal/Tests/CharacterAutorigTestFixtures.h");
		IWYUInfo dynamicMesh = Info("GeometryCore/Public/DynamicMesh/DynamicMesh3.h");
		foreach (IWYUInfo info in new[] { tests, scenes, fixtures })
		{
			info.Source = new IWYUFile();
		}
		Sees(tests, scenes, "Tests/CharacterAutorigTestScenes.h").Line = 3;
		Sees(scenes, dynamicMesh, "DynamicMesh/DynamicMesh3.h").Line = 5;
		Sees(scenes, fixtures, "Tests/CharacterAutorigTestFixtures.h").Line = 6;
		Sees(fixtures, dynamicMesh, "DynamicMesh/DynamicMesh3.h").Line = 7;
		tests.ForwardDeclarations.Add(new IWYUForwardEntry { Printable = Declaration, Present = false, Providers = [dynamicMesh.File] });
		scenes.Projected = true;
		fixtures.Projected = true;
		Dictionary<string, IWYUInfo> infos = new[] { tests, scenes, fixtures, dynamicMesh }.ToDictionary(info => info.File);

		void Plan(bool fixturesAddDeclaration)
		{
			foreach (IWYUInfo info in infos.Values)
			{
				info.KeptForDependents = null;
			}
			ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
			plans[scenes] = new IWYUMode.PlannedIncludeEdits { Removed = [dynamicMesh.File] };
			plans[fixtures] = new IWYUMode.PlannedIncludeEdits { Removed = [dynamicMesh.File], ForwardsAdded = fixturesAddDeclaration ? [Declaration] : [] };
			IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
		}

		// Every route to the definer is cut and nothing else declares it, so one removal is kept
		Plan(false);
		Assert.AreEqual(1, new[] { scenes, fixtures }.Count(info => info.KeptForDependents?.Contains(dynamicMesh.File) == true));

		// The fixtures spell the declaration once written, so the route entering them supplies it
		Plan(true);
		Assert.IsNull(scenes.KeptForDependents);
		Assert.IsNull(fixtures.KeptForDependents);
	}

	[TestMethod]
	public void TestDependentKeepsTheHeaderRouteThatEntersANeedAheadOfTheDefinerOfANameItSpells()
	{
		// ProxyLODSimplifier.h spells ProxyLODMeshTypes.h, then Containers/HashTable.h, whose text spells InterlockedExchange.
		// ProxyLODMeshTypes.h:13 MeshMergeData.h enters HashTable.h before :14 ProxyLODOpenVDB.h brings in the Windows #define of it.
		IWYUInfo simplifier = Info("ProxyLOD/Private/ProxyLODSimplifier.h");
		IWYUInfo meshTypes = Info("ProxyLOD/Private/ProxyLODMeshTypes.h");
		IWYUInfo meshMergeData = Info("MeshMergeUtilities/Public/MeshMergeData.h");
		IWYUInfo openVdb = Info("ProxyLOD/Private/ProxyLODOpenVDB.h");
		IWYUInfo hashTable = Info("Core/Public/Containers/HashTable.h");
		foreach (IWYUInfo info in new[] { simplifier, meshTypes, meshMergeData })
		{
			info.Source = new IWYUFile();
		}
		IWYUIncludeEntry seenMeshTypes = Sees(simplifier, meshTypes, "ProxyLODMeshTypes.h");
		seenMeshTypes.Line = 11;
		IWYUIncludeEntry seenHashTable = Sees(simplifier, hashTable, "Containers/HashTable.h");
		seenHashTable.Line = 12;
		Sees(meshTypes, meshMergeData, "MeshMergeData.h").Line = 13;
		Sees(meshTypes, openVdb, "ProxyLODOpenVDB.h").Line = 14;
		Sees(meshMergeData, hashTable, "Containers/HashTable.h");
		simplifier.Includes.Add(new IWYUIncludeEntry { Full = hashTable.File, Printable = "Containers/HashTable.h", Resolved = hashTable, EntryUndefinedSpellings = [("InterlockedExchange", meshTypes.File, false)] });
		meshTypes.Projected = true;
		Dictionary<string, IWYUInfo> infos = new[] { simplifier, meshTypes, meshMergeData, openVdb, hashTable }.ToDictionary(info => info.File);

		HashSet<string>? Plan(bool simplifierAddsHashTable = false)
		{
			meshTypes.KeptForDependents = null;
			ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
			plans[meshTypes] = new IWYUMode.PlannedIncludeEdits { Removed = [meshMergeData.File] };
			if (simplifierAddsHashTable)
			{
				plans[simplifier] = new IWYUMode.PlannedIncludeEdits { Added = [hashTable.File] };
			}
			IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
			return meshTypes.KeptForDependents;
		}

		// Its own include at :12 reads HashTable.h after the definer, so the removal on the definer's route into it is refused
		CollectionAssert.AreEqual(new[] { meshMergeData.File }, Plan()!.ToArray());

		// Spelled above the definer, the need is entered ahead of it as written
		seenHashTable.Line = 10;
		Assert.IsNull(Plan());

		// The real ProxyLODSimplifier.h is rewritten this pass (Projected=True), and a rewrite leaves the need it spells at :12, below the definer
		seenHashTable.Line = 12;
		simplifier.Projected = true;
		CollectionAssert.AreEqual(new[] { meshMergeData.File }, Plan()!.ToArray());

		// A need the rewritten dependent doesn't spell and its plan adds is placed by its rewrite above a definer other than its matching header
		simplifier.IncludesSeenInFile.Remove(seenHashTable);
		Assert.IsNull(Plan(simplifierAddsHashTable: true));
		simplifier.SeenMatchingHeader = seenMeshTypes;
		CollectionAssert.AreEqual(new[] { meshMergeData.File }, Plan(simplifierAddsHashTable: true)!.ToArray());

		// One its plan doesn't add, the rewrite relies on the route it has today
		simplifier.SeenMatchingHeader = null;
		CollectionAssert.AreEqual(new[] { meshMergeData.File }, Plan()!.ToArray());
	}

	[TestMethod]
	public void TestRewrittenDependentNeedsNoKeepForANeedAnAddItWritesExcuses()
	{
		// Dependent.cpp spells Definer.h:11, then Need.h:12, whose text spells NeedName; Definer.h:13 Route.h enters Need.h before :14 Macros.h
		// #defines it. Dependent.cpp's plan writes Adder.h, which enters Need.h but has no row on Definer.h, and leaves Need.h unwritten because
		// Adder.h excuses it, as D3D12DescriptorCache.cpp's plan did for D3D12BindlessDescriptors.h through its D3D12Device.h add.
		IWYUInfo dependent = Info("Module/Private/Dependent.cpp");
		IWYUInfo definer = Info("Module/Private/Definer.h");
		IWYUInfo route = Info("Module/Public/Route.h");
		IWYUInfo macros = Info("Module/Private/Macros.h");
		IWYUInfo need = Info("Module/Public/Need.h");
		IWYUInfo adder = Info("Module/Private/Adder.h");
		foreach (IWYUInfo info in new[] { dependent, definer, route })
		{
			info.Source = new IWYUFile();
		}
		Sees(dependent, definer, "Definer.h").Line = 11;
		Sees(dependent, need, "Need.h").Line = 12;
		Sees(definer, route, "Route.h").Line = 13;
		Sees(definer, macros, "Macros.h").Line = 14;
		Sees(route, need, "Need.h");
		dependent.Includes.Add(new IWYUIncludeEntry { Full = need.File, Printable = "Need.h", Resolved = need, EntryUndefinedSpellings = [("NeedName", definer.File, false)] });
		dependent.Projected = true;
		Dictionary<string, IWYUInfo> infos = new[] { dependent, definer, route, macros, need, adder }.ToDictionary(info => info.File);

		HashSet<string>? Plan(Dictionary<string, string>? excusingAdds)
		{
			definer.KeptForDependents = null;
			ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
			plans[definer] = new IWYUMode.PlannedIncludeEdits { Removed = [route.File] };
			List<string> added = [adder.File];
			plans[dependent] = new IWYUMode.PlannedIncludeEdits { Added = added, ExcusedByAdds = IWYUMode.GetNeedsExcusedByAdds(excusingAdds, added) };
			IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
			return definer.KeptForDependents;
		}

		// The rewrite leaves Need.h at :12, below the definer, and nothing it writes enters Need.h ahead of it
		CollectionAssert.AreEqual(new[] { route.File }, Plan(null)!.ToArray());

		// The add excusing Need.h is written above the need's required line, so the plan enters Need.h ahead of the definer
		Assert.IsNull(Plan(new() { [need.File] = adder.File }));

		// An excuse by an add the plan doesn't write excuses nothing
		CollectionAssert.AreEqual(new[] { route.File }, Plan(new() { [need.File] = "Module/Private/Other.h" })!.ToArray());

		// A need the plan adds after all is placed as an add, not left to its excuser
		CollectionAssert.AreEqual(Array.Empty<string>(), IWYUMode.GetNeedsExcusedByAdds(new Dictionary<string, string> { [adder.File] = adder.File }, [adder.File]).ToArray());
	}

	[TestMethod]
	public void TestExplainSaysWhyANeedKeptAndDroppedLaterEndsAbsent()
	{
		// D3D12WorkGraph.cpp's D3D12StateCachePrivate.h ended "absent" with every excuser refused; its add was dropped as delivered by the D3D12Device.h add
		const string Dropped = "delivered-by-add Module/Private/Adder.h written=3 required=3";
		Assert.AreEqual("  need Need.h -> absent (dropped: " + Dropped + ")", IWYUMode.ExplainNeedLine("Need.h", "needed", "absent", Dropped));

		// A need written, or never kept, reads as before
		Assert.AreEqual("  need Need.h -> spelled", IWYUMode.ExplainNeedLine("Need.h", "needed", "spelled", Dropped));
		Assert.AreEqual("  need Need.h -> absent", IWYUMode.ExplainNeedLine("Need.h", "needed", "absent", null));
		Assert.AreEqual("  need Need.h -> excused-by Other.h [final absent]", IWYUMode.ExplainNeedLine("Need.h", "excused-by Other.h", "absent", null));
	}

	[TestMethod]
	public void TestRewrittenDependentNeedsNoKeepWhenAnotherKeptIncludeAboveTheDefinerEntersTheNeed()
	{
		// Dependent.h spells First.h:9, Early.h:10 and Definer.h:11; First.h and Early.h both enter Need.h, Definer.h defines a name Need.h spells.
		// Its plan removes First.h, the route the file reads Need.h through today; Early.h still enters it ahead of Definer.h once written.
		IWYUInfo dependent = Info("Dependent.h");
		IWYUInfo first = Info("First.h");
		IWYUInfo early = Info("Early.h");
		IWYUInfo definer = Info("Definer.h");
		IWYUInfo need = Info("Need.h");
		foreach (IWYUInfo info in new[] { dependent, first, early, definer })
		{
			info.Source = new IWYUFile();
		}
		Sees(dependent, first, "First.h").Line = 9;
		IWYUIncludeEntry seenEarly = Sees(dependent, early, "Early.h");
		seenEarly.Line = 10;
		Sees(dependent, definer, "Definer.h").Line = 11;
		Sees(first, need, "Need.h");
		Sees(early, need, "Need.h");
		dependent.Includes.Add(new IWYUIncludeEntry { Full = need.File, Printable = "Need.h", Resolved = need, EntryUndefinedSpellings = [("NeedName", definer.File, false)] });
		dependent.Includes.Add(new IWYUIncludeEntry { Full = early.File, Printable = "Early.h", Resolved = early });
		dependent.Projected = true;
		Dictionary<string, IWYUInfo> infos = new[] { dependent, first, early, definer, need }.ToDictionary(info => info.File);

		bool Keeps()
		{
			dependent.KeptForDependents = null;
			first.KeptForDependents = null;
			ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
			plans[dependent] = new IWYUMode.PlannedIncludeEdits { Removed = [first.File] };
			IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
			return dependent.KeptForDependents != null || first.KeptForDependents != null;
		}

		Assert.IsFalse(Keeps());

		// Spelled below the definer, the kept include enters the need after it, so the removed route ahead of it is kept
		seenEarly.Line = 12;
		Assert.IsTrue(Keeps());
	}

	[TestMethod]
	public void TestDependentKeepsNoRouteForANeedWhoseRewriteStopsEnteringTheFilesThatSpellTheName()
	{
		// Dependent.cpp:12 Need.h is read after :11 Definer.h, whose :14 Macros.h #defines a name the unit read undefined in Need.h's closure, and
		// Definer.h:13 Route.h enters Need.h ahead of that. The row is a closure fact: only Spelling.h, which Need.h includes, spells the name
		// (SpelledBy), as DetourAssert.h's closure did through stdint.h before its rewrite moved CoreMinimal.h to the deprecated tail.
		IWYUInfo dependent = Info("Module/Private/Dependent.cpp");
		IWYUInfo definer = Info("Module/Private/Definer.h");
		IWYUInfo route = Info("Module/Public/Route.h");
		IWYUInfo macros = Info("Module/Private/Macros.h");
		IWYUInfo need = Info("Module/Public/Need.h");
		IWYUInfo spelling = Info("Core/Public/Spelling.h");
		IWYUInfo other = Info("Core/Public/Other.h");
		foreach (IWYUInfo info in new[] { dependent, definer, route, need })
		{
			info.Source = new IWYUFile();
		}
		Sees(dependent, definer, "Definer.h").Line = 11;
		Sees(dependent, need, "Need.h").Line = 12;
		Sees(definer, route, "Route.h").Line = 13;
		Sees(definer, macros, "Macros.h").Line = 14;
		Sees(route, need, "Need.h");
		Sees(need, spelling, "Spelling.h");
		(string Name, string Definer, bool Undefiner) row = ("DT_NAME", definer.File, false);
		IWYUIncludeEntry needEntry = new() { Full = need.File, Printable = "Need.h", Resolved = need, EntryUndefinedSpellings = [row] };
		dependent.Includes.Add(needEntry);
		definer.Projected = true;
		need.Projected = true;
		need.RewrittenThisPass = true;
		Dictionary<string, IWYUInfo> infos = new[] { dependent, definer, route, macros, need, spelling, other }.ToDictionary(info => info.File);

		HashSet<string>? Plan(string[] needRemoves, string[]? needAdds = null)
		{
			definer.KeptForDependents = null;
			need.KeptForDependents = null;
			ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
			plans[definer] = new IWYUMode.PlannedIncludeEdits { Removed = [route.File] };
			plans[need] = new IWYUMode.PlannedIncludeEdits { Removed = [.. needRemoves], Added = [.. needAdds ?? []] };
			IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
			return definer.KeptForDependents;
		}

		// A .wio without SpelledBy binds the row wherever the need is written: the route ahead of the definer is kept
		CollectionAssert.AreEqual(new[] { route.File }, Plan([spelling.File])!.ToArray());
		needEntry.EntryUndefinedSpelledBy = new() { [row] = [] };
		CollectionAssert.AreEqual(new[] { route.File }, Plan([spelling.File])!.ToArray());

		// Need.h's rewrite stops entering the only file that spells the name, so the row bounds nothing once written and no route is kept
		needEntry.EntryUndefinedSpelledBy = new() { [row] = [spelling.File] };
		Assert.IsNull(Plan([spelling.File]));

		// Spelling.h still reached once written: by a rewrite that keeps it, or through another include of Need.h
		CollectionAssert.AreEqual(new[] { route.File }, Plan([])!.ToArray());
		IWYUIncludeEntry seenOther = Sees(need, other, "Other.h");
		Sees(other, spelling, "Spelling.h");
		CollectionAssert.AreEqual(new[] { route.File }, Plan([spelling.File])!.ToArray());
		need.IncludesSeenInFile.Remove(seenOther);
		Assert.IsNull(Plan([spelling.File]));

		// A rewrite that adds what the need didn't enter as written may enter a file the row never attributed, so the row still binds
		CollectionAssert.AreEqual(new[] { route.File }, Plan([spelling.File], [other.File])!.ToArray());

		// The need's own text spells the name, so its rewrite can't stop it
		needEntry.EntryUndefinedSpelledBy = new() { [row] = [need.File, spelling.File] };
		CollectionAssert.AreEqual(new[] { route.File }, Plan([spelling.File])!.ToArray());

		// Without the written closures (planning in UpdateFile) every row binds as recorded
		needEntry.EntryUndefinedSpelledBy = new() { [row] = [spelling.File] };
		Assert.IsTrue(IWYUMode.EntryUndefinedRowBinds(needEntry, row, null));
		HashSet<string>? StrippedClosureOf(IWYUIncludeEntry include) => include.Full == need.File ? [] : IWYUMode.SeenClosureOf(include, false);
		HashSet<string>? AsWrittenClosureOf(IWYUIncludeEntry include) => [spelling.File];
		Assert.IsFalse(IWYUMode.EntryUndefinedRowBinds(needEntry, row, StrippedClosureOf, AsWrittenClosureOf));
		Assert.IsTrue(IWYUMode.EntryUndefinedRowBinds(needEntry, ("OTHER_NAME", definer.File, false), StrippedClosureOf, AsWrittenClosureOf));
	}

	[TestMethod]
	public void TestRewrittenDependentKeepsNoRouteForANeedItsAddEntersAheadOfTheDefiner()
	{
		// D3D12CommandList.h:9 RHICommandList.h enters Templates/RefCounting.h ahead of :10 D3D12NvidiaExtensions.h, whose nvapi.h #defines		// InterlockedCompareExchange128 that RefCounting.h spells. The rewrite removes RHICommandList.h and adds D3D12Query.h, which spells a name
		// D3D12NvidiaExtensions.h #defines too, so it is written above it and enters RefCounting.h there: the next run sees the need entered ahead
		// and keeps nothing, so keeping RHICommandList.h now would plan its removal again.
		IWYUInfo commandList = Info("D3D12RHI/Private/D3D12CommandList.h");
		IWYUInfo rhiCommandList = Info("RHI/Public/RHICommandList.h");
		IWYUInfo nvidia = Info("D3D12RHI/Private/D3D12NvidiaExtensions.h");
		IWYUInfo query = Info("D3D12RHI/Private/D3D12Query.h");
		IWYUInfo refCounting = Info("Core/Public/Templates/RefCounting.h");
		foreach (IWYUInfo info in new[] { commandList, rhiCommandList, query })
		{
			info.Source = new IWYUFile();
		}
		Sees(commandList, rhiCommandList, "RHICommandList.h").Line = 9;
		Sees(commandList, nvidia, "D3D12NvidiaExtensions.h").Line = 10;
		Sees(rhiCommandList, refCounting, "Templates/RefCounting.h");
		Sees(query, refCounting, "Templates/RefCounting.h");
		commandList.Includes.Add(new IWYUIncludeEntry { Full = refCounting.File, Printable = "Templates/RefCounting.h", Resolved = refCounting, EntryUndefinedSpellings = [("InterlockedCompareExchange128", nvidia.File, false)] });
		IWYUIncludeEntry addedQuery = new() { Full = query.File, Printable = "D3D12Query.h", Resolved = query, EntryUndefinedSpellings = [("CopyFile", nvidia.File, false)] };
		commandList.Includes.Add(addedQuery);
		commandList.Projected = true;
		Dictionary<string, IWYUInfo> infos = new[] { commandList, rhiCommandList, nvidia, query, refCounting }.ToDictionary(info => info.File);

		HashSet<string>? Plan(bool addsQuery)
		{
			commandList.KeptForDependents = null;
			ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
			plans[commandList] = new IWYUMode.PlannedIncludeEdits { Removed = [rhiCommandList.File], Added = addsQuery ? [query.File] : [] };
			IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
			return commandList.KeptForDependents;
		}

		// Without the add, nothing else enters the need, and the route at :9 is kept
		CollectionAssert.AreEqual(new[] { rhiCommandList.File }, Plan(addsQuery: false)!.ToArray());

		// The add written above the definer enters the need ahead of it
		Assert.IsNull(Plan(addsQuery: true));

		// D3D12Query.h also reaches the definer through D3D12Resources.h. The next run's walk from the written :8 enters the need whatever else
		// that line reaches, so nothing is kept now either
		IWYUInfo resources = Info("D3D12RHI/Private/D3D12Resources.h");
		resources.Source = new IWYUFile();
		infos[resources.File] = resources;
		IWYUIncludeEntry queryResources = Sees(query, resources, "D3D12Resources.h");
		Sees(resources, nvidia, "D3D12NvidiaExtensions.h");
		Assert.IsNull(Plan(addsQuery: true));
		query.IncludesSeenInFile.Remove(queryResources);

		// An add whose recorded closure holds the definer becomes the definer's first entry at :8 above the kept route at :9, so the next run's
		// FirstRouteLine has no written line above it and nothing can be kept now
		query.SeenTransitiveIncludes = [refCounting.File, nvidia.File];
		Assert.IsNull(Plan(addsQuery: true));
		query.SeenTransitiveIncludes = [];

		// An add spelling nothing the definer #defines is not bounded above it, so the route stays kept
		addedQuery.EntryUndefinedSpellings = [];
		CollectionAssert.AreEqual(new[] { rhiCommandList.File }, Plan(addsQuery: true)!.ToArray());
	}

	[TestMethod]
	public void TestRewrittenSourceKeepsTheHeaderRouteEnteringAnUnaddedNeedAheadOfItsOwnIncludeOfTheDefiner()
	{
		// RealTimeStylusUtils.cpp:3 RealTimeStylusUtils.h enters Containers/Array.h through Containers/UnrealString.h, ahead of :8 <comdef.h> inside
		// the AllowWindowsPlatformAtomics wrapper, which #defines max and min that Array.h spells. The -UpdateDependents rewrite of
		// RealTimeStylusUtils.h turns <Containers/UnrealString.h> into class FString;, so Array.h would first enter through :11 StylusInputUtils.h,
		// after comdef.h. The rewritten .cpp adds no Array.h, so the header keeps the removal on the route the .cpp has today.
		IWYUInfo cpp = Info("StylusInputRealTimeStylus/Private/RealTimeStylusUtils.cpp");
		IWYUInfo header = Info("StylusInputRealTimeStylus/Private/RealTimeStylusUtils.h");
		IWYUInfo unrealString = Info("Core/Public/Containers/UnrealString.h");
		IWYUInfo array = Info("Core/Public/Containers/Array.h");
		IWYUInfo allow = Info("Core/Public/Windows/AllowWindowsPlatformAtomics.h");
		IWYUInfo comdef = Info("VS/include/comdef.h");
		IWYUInfo hide = Info("Core/Public/Windows/HideWindowsPlatformAtomics.h");
		IWYUInfo stylusInputUtils = Info("StylusInput/Public/StylusInputUtils.h");
		foreach (IWYUInfo info in new[] { cpp, header, unrealString, stylusInputUtils })
		{
			info.Source = new IWYUFile();
		}
		IWYUIncludeEntry seenHeader = Sees(cpp, header, "RealTimeStylusUtils.h");
		seenHeader.Line = 3;
		Sees(cpp, allow, "Windows/AllowWindowsPlatformAtomics.h").Line = 7;
		Sees(cpp, comdef, "comdef.h").Line = 8;
		Sees(cpp, hide, "Windows/HideWindowsPlatformAtomics.h").Line = 9;
		Sees(cpp, stylusInputUtils, "StylusInputUtils.h").Line = 11;
		Sees(header, unrealString, "Containers/UnrealString.h").Line = 5;
		Sees(unrealString, array, "Containers/Array.h");
		Sees(stylusInputUtils, array, "Containers/Array.h");
		cpp.Includes.Add(new IWYUIncludeEntry { Full = comdef.File, Printable = "comdef.h", Resolved = comdef });
		cpp.Includes.Add(new IWYUIncludeEntry { Full = array.File, Printable = "Containers/Array.h", Resolved = array, EntryUndefinedSpellings = [("max", comdef.File, false), ("min", comdef.File, false)] });
		cpp.IsCpp = true;
		cpp.Projected = true;
		cpp.SeenMatchingHeader = seenHeader;
		header.Projected = true;
		Dictionary<string, IWYUInfo> infos = new[] { cpp, header, unrealString, array, allow, comdef, hide, stylusInputUtils }.ToDictionary(info => info.File);

		HashSet<string>? Plan(bool cppAddsArray)
		{
			header.KeptForDependents = null;
			ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
			plans[header] = new IWYUMode.PlannedIncludeEdits { Removed = [unrealString.File] };
			if (cppAddsArray)
			{
				plans[cpp] = new IWYUMode.PlannedIncludeEdits { Added = [array.File] };
			}
			IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
			return header.KeptForDependents;
		}

		CollectionAssert.AreEqual(new[] { unrealString.File }, Plan(cppAddsArray: false)!.ToArray());
		// Once kept, the re-plan keeps it again, so the write converges
		CollectionAssert.AreEqual(new[] { unrealString.File }, Plan(cppAddsArray: false)!.ToArray());
		// A rewrite that adds Array.h places it above the definer itself
		Assert.IsNull(Plan(cppAddsArray: true));
	}

	[TestMethod]
	public void TestRewrittenSourceKeepsTheHeaderRouteToTheOpenerOfANamespaceItUsesOnlyUnderACondition()
	{
		// ClothAssetBase.cpp:414 using namespace UE::Geometry sits under :410 #if WITH_EDITOR, so the .cpp gets no include for it (every use is
		// conditional) and never a namespace declaration; :6 Dataflow/DataflowObject.h opens the namespace through DataflowCore.h, which the
		// -UpdateDependents rewrite of DataflowObject.h moves to its deprecated block
		IWYUInfo cpp = Info("ChaosClothAssetEngine/Private/ChaosClothAsset/ClothAssetBase.cpp");
		IWYUInfo dataflowObject = Info("DataflowEngine/Public/Dataflow/DataflowObject.h");
		IWYUInfo dataflowCore = Info("DataflowCore/Public/Dataflow/DataflowCore.h");
		IWYUInfo boxTypes = Info("GeometryCore/Public/BoxTypes.h");
		foreach (IWYUInfo info in new[] { cpp, dataflowObject, dataflowCore })
		{
			info.Source = new IWYUFile();
		}
		Sees(cpp, dataflowObject, "Dataflow/DataflowObject.h").Line = 6;
		Sees(dataflowObject, dataflowCore, "Dataflow/DataflowCore.h").Line = 5;
		Sees(dataflowCore, boxTypes, "BoxTypes.h");
		IWYUForwardEntry use = new() { Printable = "namespace UE { namespace Geometry { } }", Present = false, Providers = [boxTypes.File], ConditionChains = [[410]], UseLine = 414 };
		cpp.ForwardDeclarations.Add(use);
		cpp.IsCpp = true;
		cpp.Projected = true;
		dataflowObject.Projected = true;
		Dictionary<string, IWYUInfo> infos = new[] { cpp, dataflowObject, dataflowCore, boxTypes }.ToDictionary(info => info.File);

		HashSet<string>? Plan()
		{
			dataflowObject.KeptForDependents = null;
			ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
			plans[dataflowObject] = new IWYUMode.PlannedIncludeEdits { Removed = [dataflowCore.File] };
			IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
			return dataflowObject.KeptForDependents;
		}

		CollectionAssert.AreEqual(new[] { dataflowCore.File }, Plan()!.ToArray());
		// The re-plan after the write keeps the same include, so nothing more changes
		CollectionAssert.AreEqual(new[] { dataflowCore.File }, Plan()!.ToArray());

		// A namespace the file declares itself relies on no route
		cpp.ForwardDeclarations[0] = use with { Present = true };
		Assert.IsNull(Plan());
	}

	[TestMethod]
	public void TestRewrittenSourceKeepsTheRouteThroughItsMatchingHeaderToANeedThatMustPrecedeIt()
	{
		// LightmapUniformShaderParameters.cpp needs Templates/UnrealTemplate.h before :3 LightmapUniformShaderParameters.h, its matching header,
		// which enters it through Containers/StaticArray.h. IWYUMode writes nothing above the matching header, so the .cpp relies on that route
		// and StaticArray.h keeps its planned removal of UnrealTemplate.h; :4 LightMap.h enters it too, but after the bound.
		IWYUInfo cpp = Info("Engine/Private/LightmapUniformShaderParameters.cpp");
		IWYUInfo matchingHeader = Info("Engine/Public/LightmapUniformShaderParameters.h");
		IWYUInfo lightMap = Info("Engine/Public/LightMap.h");
		IWYUInfo staticArray = Info("Core/Public/Containers/StaticArray.h");
		IWYUInfo unrealTemplate = Info("Core/Public/Templates/UnrealTemplate.h");
		IWYUInfo alignedElement = Info("Core/Public/Templates/AlignedElement.h");
		foreach (IWYUInfo info in new[] { cpp, matchingHeader, lightMap, staticArray })
		{
			info.Source = new IWYUFile();
		}
		IWYUIncludeEntry seenMatchingHeader = Sees(cpp, matchingHeader, "LightmapUniformShaderParameters.h");
		seenMatchingHeader.Line = 3;
		Sees(cpp, lightMap, "LightMap.h").Line = 4;
		Sees(matchingHeader, staticArray, "Containers/StaticArray.h").Line = 5;
		Sees(lightMap, unrealTemplate, "Templates/UnrealTemplate.h").Line = 5;
		Sees(staticArray, unrealTemplate, "Templates/UnrealTemplate.h").Line = 5;
		Sees(staticArray, alignedElement, "Templates/AlignedElement.h").Line = 6;
		IWYUIncludeEntry need = new() { Full = unrealTemplate.File, Printable = "Templates/UnrealTemplate.h", Resolved = unrealTemplate, RequiredBeforeLine = 58, Before = [matchingHeader.File, staticArray.File, alignedElement.File] };
		cpp.Includes.Add(need);
		cpp.IsCpp = true;
		cpp.Projected = true;
		cpp.SeenMatchingHeader = seenMatchingHeader;
		staticArray.Projected = true;
		Dictionary<string, IWYUInfo> infos = new[] { cpp, matchingHeader, lightMap, staticArray, unrealTemplate, alignedElement }.ToDictionary(info => info.File);

		HashSet<string>? Plan()
		{
			staticArray.KeptForDependents = null;
			ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
			plans[staticArray] = new IWYUMode.PlannedIncludeEdits { Removed = [unrealTemplate.File] };
			IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
			return staticArray.KeptForDependents;
		}

		CollectionAssert.AreEqual(new[] { unrealTemplate.File }, Plan()!.ToArray());
		// The re-plan after the write keeps the same include, so nothing more changes
		CollectionAssert.AreEqual(new[] { unrealTemplate.File }, Plan()!.ToArray());

		// A need that only has to precede an include below the matching header is slotted by the .cpp's own plan
		need.Before = [lightMap.File];
		Assert.IsNull(Plan());
	}

	[TestMethod]
	public void TestDependentKeepsTheRemovalThatEntersANeedAheadOfAFileItMustPrecede()
	{
		// LightmapUniformShaderParameters.cpp, never rewritten, instantiates TStaticArray, whose Misc/AlignedElement.h calls MoveTemp, so it
		// needs Templates/UnrealTemplate.h ahead of AlignedElement.h. Its header :3 CoreMinimal.h enters UnrealTemplate.h first; the header's
		// plan removes CoreMinimal.h, after which :5 Containers/StaticArray.h enters :7 AlignedElement.h before :10 UnrealTemplate.h.
		IWYUInfo cpp = Info("Engine/Private/LightmapUniformShaderParameters.cpp");
		IWYUInfo header = Info("Engine/Public/LightmapUniformShaderParameters.h");
		IWYUInfo coreMinimal = Info("Core/Public/CoreMinimal.h");
		IWYUInfo staticArray = Info("Core/Public/Containers/StaticArray.h");
		IWYUInfo alignedElement = Info("Core/Public/Misc/AlignedElement.h");
		IWYUInfo unrealTemplate = Info("Core/Public/Templates/UnrealTemplate.h");
		foreach (IWYUInfo info in new[] { cpp, header, coreMinimal, staticArray })
		{
			info.Source = new IWYUFile();
		}
		Sees(cpp, header, "LightmapUniformShaderParameters.h").Line = 3;
		Sees(header, coreMinimal, "CoreMinimal.h").Line = 3;
		Sees(header, staticArray, "Containers/StaticArray.h").Line = 5;
		Sees(coreMinimal, unrealTemplate, "Templates/UnrealTemplate.h").Line = 20;
		Sees(staticArray, alignedElement, "Misc/AlignedElement.h").Line = 7;
		IWYUIncludeEntry staticArrayTemplate = Sees(staticArray, unrealTemplate, "Templates/UnrealTemplate.h");
		staticArrayTemplate.Line = 10;
		IWYUIncludeEntry need = new() { Full = unrealTemplate.File, Printable = "Templates/UnrealTemplate.h", Resolved = unrealTemplate, RequiredBeforeLine = 58, Before = [alignedElement.File, header.File] };
		cpp.Includes.Add(need);
		cpp.IsCpp = true;
		header.Projected = true;
		Dictionary<string, IWYUInfo> infos = new[] { cpp, header, coreMinimal, staticArray, alignedElement, unrealTemplate }.ToDictionary(info => info.File);

		HashSet<string>? Plan()
		{
			header.KeptForDependents = null;
			ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
			plans[header] = new IWYUMode.PlannedIncludeEdits { Removed = [coreMinimal.File] };
			IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
			return header.KeptForDependents;
		}

		// StaticArray.h still reaches UnrealTemplate.h, but only after AlignedElement.h, so the removal that enters it ahead today is kept
		CollectionAssert.AreEqual(new[] { coreMinimal.File }, Plan()!.ToArray());
		// The re-plan after the write keeps the same include, so nothing more changes
		CollectionAssert.AreEqual(new[] { coreMinimal.File }, Plan()!.ToArray());

		// A need without a file it must precede is supplied by any route
		need.Before = [];
		Assert.IsNull(Plan());

		// StaticArray.h entering UnrealTemplate.h above AlignedElement.h supplies it in order
		need.Before = [alignedElement.File, header.File];
		staticArrayTemplate.Line = 6;
		Assert.IsNull(Plan());
	}

	[TestMethod]
	public void TestDependentKeepsTheRouteEnteringItsProviderAboveTheUse()
	{
		// The dependent uses the provider at line 98; its include at line 120 still reaches the provider, but is read after the use
		IWYUInfo dependent = Info("Plugin/Public/Dependent.h");
		IWYUInfo early = Info("Managed/Public/Early.h");
		IWYUInfo late = Info("Managed/Public/Late.h");
		IWYUInfo provider = Info("Managed/Public/Provider.h");
		foreach (IWYUInfo info in new[] { dependent, early, late })
		{
			info.Source = new IWYUFile();
		}
		Sees(dependent, early, "Early.h").Line = 5;
		Sees(dependent, late, "Late.h").Line = 120;
		Sees(early, provider, "Provider.h");
		Sees(late, provider, "Provider.h");
		IWYUIncludeEntry need = new() { Full = provider.File, Printable = "Provider.h", Resolved = provider };
		dependent.Includes.Add(need);
		early.Projected = true;
		late.Projected = true;
		Dictionary<string, IWYUInfo> infos = new[] { dependent, early, late, provider }.ToDictionary(info => info.File);

		void Plan(params IWYUInfo[] removers)
		{
			foreach (IWYUInfo info in infos.Values)
			{
				info.KeptForDependents = null;
			}
			ConcurrentDictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new();
			foreach (IWYUInfo remover in removers)
			{
				plans[remover] = new IWYUMode.PlannedIncludeEdits { Removed = [provider.File] };
			}
			IWYUMode.KeepIncludesForDependents(infos, plans, NullLogger.Instance);
		}

		// Without a line any route supplies it
		Plan(early);
		Assert.IsNull(early.KeptForDependents);

		need.RequiredBeforeLine = 98;
		Plan(early);
		CollectionAssert.AreEqual(new[] { provider.File }, early.KeptForDependents!.ToArray());

		Plan(early, late);
		CollectionAssert.AreEqual(new[] { provider.File }, early.KeptForDependents!.ToArray());
		Assert.IsNull(late.KeptForDependents);

		// No include sits above the line, so the route through the earliest one is kept
		need.RequiredBeforeLine = 3;
		Plan(early, late);
		CollectionAssert.AreEqual(new[] { provider.File }, early.KeptForDependents!.ToArray());
		Assert.IsNull(late.KeptForDependents);
	}

	[TestMethod]
	public void TestLinesFollowTheLinesTheyHaveToFollowAndKeepTheirOrderOtherwise()
	{
		Dictionary<string, string[]> predecessors = new() { ["C"] = ["B"], ["B"] = ["A"], ["Y"] = ["X"], ["X"] = ["Y"] };
		IEnumerable<string> PredecessorsOf(string line) => predecessors.TryGetValue(line, out string[]? found) ? found : [];
		CollectionAssert.AreEqual(new[] { "D", "A", "B", "C" }, IWYUMode.OrderAfterPredecessors(["C", "B", "D", "A"], PredecessorsOf));
		CollectionAssert.AreEqual(new[] { "D", "B", "C" }, IWYUMode.OrderAfterPredecessors(["C", "D", "B"], PredecessorsOf));
		CollectionAssert.AreEqual(new[] { "X", "Y" }, IWYUMode.OrderAfterPredecessors(["X", "Y"], PredecessorsOf));
		CollectionAssert.AreEqual(new[] { "Y", "X" }, IWYUMode.OrderAfterPredecessors(["Y", "X"], PredecessorsOf));
	}

	[TestMethod]
	public void TestKeptIncludesNamedInBeforeHaveTheKeptNeedAsPredecessor()
	{
		IWYUIncludeEntry character = new() { Full = "d:/p/GameFramework/Character.h", Printable = "GameFramework/Character.h" };
		IWYUIncludeEntry movement = new() { Full = "d:/p/GameFramework/CharacterMovementComponent.h", Printable = "GameFramework/CharacterMovementComponent.h", Before = [character.Full, "d:/p/Unkept.h", "d:/p/GameFramework/CharacterMovementComponent.h"] };
		IWYUIncludeEntry unkept = new() { Full = "d:/p/Other.h", Printable = "Other.h", Before = [character.Full] };
		Dictionary<string, string> kept = new() { ["\"GameFramework/Character.h\""] = character.Full, ["\"GameFramework/CharacterMovementComponent.h\""] = movement.Full };
		Dictionary<string, List<string>>? predecessors = IWYUMode.GetKeptPredecessors([character, movement, unkept, movement], kept);
		Assert.IsNotNull(predecessors);
		Assert.AreEqual(1, predecessors.Count);
		CollectionAssert.AreEqual(new[] { "\"GameFramework/CharacterMovementComponent.h\"" }, predecessors["\"GameFramework/Character.h\""]);
		Assert.IsNull(IWYUMode.GetKeptPredecessors([character], kept));
	}

	[TestMethod]
	public void TestRequiredLineOfAnIncludeWrittenAnewCarriesToTheIncludesThatPrecedeIt()
	{
		Dictionary<string, int> spelled = new() { ["\"Blackboard.h\""] = 15, ["\"Early.h\""] = 20, ["\"Stays.h\""] = 3 };
		Dictionary<string, int> required = new() { ["\"Brain.h\""] = 8, ["\"Blackboard.h\""] = 12, ["\"Stays.h\""] = 5 };
		Dictionary<string, List<string>> predecessors = new() { ["\"Brain.h\""] = ["\"Blackboard.h\""], ["\"Blackboard.h\""] = ["\"Early.h\""], ["\"Stays.h\""] = ["\"Unmoved.h\""] };
		IWYUMode.PropagateRequiredBeforeLines(required, predecessors, quoted => spelled.GetValueOrDefault(quoted));
		Assert.AreEqual(8, required["\"Blackboard.h\""]);
		Assert.AreEqual(8, required["\"Early.h\""]);
		Assert.AreEqual(8, required["\"Brain.h\""]);
		Assert.IsFalse(required.ContainsKey("\"Unmoved.h\""));
	}

	[TestMethod]
	public void TestAddsWrittenAfterTheirPredecessorsLeaveNothingToMoveOnTheNextRun()
	{
		IWYUIncludeEntry character = new() { Full = "d:/p/GameFramework/Character.h", Printable = "GameFramework/Character.h" };
		IWYUIncludeEntry movement = new() { Full = "d:/p/GameFramework/CharacterMovementComponent.h", Printable = "GameFramework/CharacterMovementComponent.h", Before = [character.Full] };
		Dictionary<string, string> kept = new() { ["\"GameFramework/Character.h\""] = character.Full, ["\"GameFramework/CharacterMovementComponent.h\""] = movement.Full };
		Dictionary<string, List<string>> predecessors = IWYUMode.GetKeptPredecessors([character, movement], kept)!;
		IEnumerable<string> PredecessorLinesOf(string line) => predecessors.TryGetValue(line.Substring("#include ".Length), out List<string>? found) ? found.Select(quoted => "#include " + quoted) : [];

		static Dictionary<string, int> SpelledLines(List<string> lines) => lines.Select((line, index) => (Full: "d:/p/" + line.Substring("#include \"".Length).TrimEnd('"'), Line: index + 1)).ToDictionary(spelling => spelling.Full, spelling => spelling.Line);
		static bool Moves(IWYUIncludeEntry entry, Dictionary<string, int> spelledLines) => IWYUMode.GetRequiredBeforeLine(entry, null, spelledLines) is int required && required != 0 && spelledLines[entry.Full] > required;

		Dictionary<string, int> sorted = SpelledLines([.. new SortedSet<string> { CharacterLine, MovementLine }]);
		Assert.IsTrue(Moves(movement, sorted));

		List<string> written = IWYUMode.OrderAfterPredecessors(new SortedSet<string> { CharacterLine, MovementLine }, PredecessorLinesOf);
		CollectionAssert.AreEqual(new[] { MovementLine, CharacterLine }, written);
		Dictionary<string, int> rerun = SpelledLines(written);
		Assert.IsFalse(Moves(movement, rerun));
		Assert.IsFalse(Moves(character, rerun));
		CollectionAssert.AreEqual(written, IWYUMode.OrderAfterPredecessors(written, PredecessorLinesOf));
	}

	[TestMethod]
	public void TestAddWhoseClosureEntersAFileANeedHasToPrecedeIsWrittenBelowThatNeed()
	{
		// CoopNotesClipboard.cpp: both adds share a required line, and WindowsHWrapper.h enters minwindows.h > windows.h > minwindef.h, which
		// WindowsSystemIncludes.h has to precede; written in sorted order, the next run finds WindowsSystemIncludes.h delivered and drops it
		const string MinWindows = "c:/sdk/um/minwindows.h";
		const string MinWinDef = "c:/sdk/shared/minwindef.h";
		IWYUIncludeEntry wrapper = new() { Full = "d:/p/Windows/WindowsHWrapper.h", Printable = "Windows/WindowsHWrapper.h", RequiredBeforeLine = 17 };
		IWYUIncludeEntry system = new() { Full = "d:/p/Windows/WindowsSystemIncludes.h", Printable = "Windows/WindowsSystemIncludes.h", RequiredBeforeLine = 17, Before = [MinWinDef, MinWindows] };
		Dictionary<string, string> kept = new() { ["\"Windows/WindowsHWrapper.h\""] = wrapper.Full, ["\"Windows/WindowsSystemIncludes.h\""] = system.Full };
		Dictionary<string, HashSet<string>> closures = new() { [wrapper.Full] = ["d:/p/Windows/MinWindows.h", "c:/sdk/um/windows.h", MinWindows, MinWinDef], [system.Full] = ["c:/sdk/shared/intsafe.h"] };

		Assert.IsNull(IWYUMode.GetKeptPredecessors([wrapper, system], kept));
		Dictionary<string, List<string>>? predecessors = IWYUMode.GetKeptPredecessors([wrapper, system], kept, include => closures.GetValueOrDefault(include.Full));
		Assert.IsNotNull(predecessors);
		Assert.AreEqual(1, predecessors.Count);
		CollectionAssert.AreEqual(new[] { "\"Windows/WindowsSystemIncludes.h\"" }, predecessors["\"Windows/WindowsHWrapper.h\""]);

		IEnumerable<string> PredecessorLinesOf(string line) => predecessors.TryGetValue(line.Substring("#include ".Length), out List<string>? found) ? found.Select(quoted => "#include " + quoted) : [];
		List<string> written = IWYUMode.OrderAfterPredecessors(new SortedSet<string> { "#include \"Windows/WindowsHWrapper.h\"", "#include \"Windows/WindowsSystemIncludes.h\"" }, PredecessorLinesOf);
		CollectionAssert.AreEqual(new[] { "#include \"Windows/WindowsSystemIncludes.h\"", "#include \"Windows/WindowsHWrapper.h\"" }, written);
		Assert.IsNull(IWYUMode.GetKeptPredecessors([wrapper, system], kept, include => include == wrapper ? null : closures.GetValueOrDefault(include.Full)));
	}

	[TestMethod]
	public void TestNeedBeforeAMovedIncludeIsJudgedAtTheLineThatIncludeMovesTo()
	{
		const int CodeLine = 10;
		IWYUIncludeEntry early = new() { Full = "d:/p/Early.h", Printable = "Early.h" };
		IWYUIncludeEntry moved = new() { Full = "d:/p/Athena/Moved.h", Printable = "Athena/Moved.h", Before = [early.Full] };
		IWYUIncludeEntry defines = new() { Full = "d:/p/Defines.h", Printable = "Defines.h", Before = [moved.Full] };
		IWYUIncludeEntry supplier = new() { Full = "d:/p/Supplier.h", Printable = "Supplier.h" };
		Dictionary<string, int> spelled = new() { ["d:/p/Competitive.h"] = 1, [early.Full] = 2, [supplier.Full] = 3, [moved.Full] = 6 };
		Dictionary<string, string> kept = new() { ["\"Early.h\""] = early.Full, ["\"Athena/Moved.h\""] = moved.Full, ["\"Defines.h\""] = defines.Full, ["\"Supplier.h\""] = supplier.Full };

		int movedLine = IWYUMode.GetRequiredBeforeLine(moved, null, spelled);
		Assert.AreEqual(2, movedLine);
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(0, spelled[supplier.Full], IWYUMode.GetRequiredBeforeLine(defines, null, spelled), CodeLine));

		Dictionary<string, int> required = new() { ["\"Athena/Moved.h\""] = movedLine };
		Dictionary<string, int>? movedLines = IWYUMode.GetMovedBeforeLines([early, moved, defines, supplier], new HashSet<string> { "\"Athena/Moved.h\"" }, required, kept, null);
		Assert.IsNotNull(movedLines);
		Assert.AreEqual(movedLine, movedLines[moved.Full]);
		int definesLine = IWYUMode.GetRequiredBeforeLine(defines, null, spelled, movedLines);
		Assert.AreEqual(movedLine, definesLine);
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(0, spelled[supplier.Full], definesLine, CodeLine));
		Assert.IsNull(IWYUMode.GetMovedBeforeLines([early, moved, defines, supplier], new HashSet<string> { "\"Athena/Moved.h\"" }, required, kept, movedLines));

		Dictionary<string, List<string>> predecessors = IWYUMode.GetKeptPredecessors([early, moved, defines, supplier], kept)!;
		IEnumerable<string> PredecessorLinesOf(string line) => predecessors.TryGetValue(line.Substring("#include ".Length), out List<string>? found) ? found.Select(quoted => "#include " + quoted) : [];
		List<string> anchored = IWYUMode.OrderAfterPredecessors(new SortedSet<string> { "#include \"Athena/Moved.h\"", "#include \"Defines.h\"" }, PredecessorLinesOf);
		CollectionAssert.AreEqual(new[] { "#include \"Defines.h\"", "#include \"Athena/Moved.h\"" }, anchored);

		List<string> written = ["#include \"Competitive.h\"", .. anchored, "#include \"Early.h\"", "#include \"Supplier.h\""];
		Dictionary<string, int> rerun = written.Select((line, index) => (Full: "d:/p/" + line.Substring("#include \"".Length).TrimEnd('"'), Line: index + 1)).ToDictionary(spelling => spelling.Full, spelling => spelling.Line);
		Assert.IsTrue(IWYUMode.GetRequiredBeforeLine(moved, null, rerun) > rerun[moved.Full]);
		Assert.IsTrue(IWYUMode.GetRequiredBeforeLine(defines, null, rerun) > rerun[defines.Full]);
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(0, rerun[supplier.Full], IWYUMode.GetRequiredBeforeLine(defines, null, rerun), CodeLine));
	}

	private static (SortedSet<string> Includes, Dictionary<string, string> Paths, bool Kept) Carry(IWYUInfo info, string target, bool forwardDeclaration)
	{
		SortedSet<string> includes = [];
		Dictionary<string, string> paths = [];
		bool kept = IWYUMode.KeepSeenCarrier(info, target, forwardDeclaration, includes, paths);
		return (includes, paths, kept);
	}

	[TestMethod]
	public void TestUnspelledThirdPartyIncludeKeepsItsSeenCarrier()
	{
		IWYUInfo style = Info("Style.h");
		IWYUInfo kept = Info("Kept.h");
		IWYUInfo debugUtilities = Info("DebugUtilities.h");
		IWYUIncludeEntry keptEntry = Sees(style, kept, "Kept.h");
		Sees(style, debugUtilities, "DebugUtilities.h");
		string imgui = Sees(debugUtilities, null, "imgui.h").Full;
		style.Includes.Add(keptEntry);
		kept.SeenTransitiveIncludes.Add("d:/p/Other.h");

		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(style, imgui, false));
		(SortedSet<string> includes, Dictionary<string, string> paths, bool carried) = Carry(style, imgui, false);
		Assert.IsTrue(carried);
		CollectionAssert.AreEqual(new[] { "\"DebugUtilities.h\"" }, includes.ToArray());
		Assert.AreEqual(debugUtilities.File, paths["\"DebugUtilities.h\""]);

		kept.SeenTransitiveIncludes.Add(imgui);
		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(style, imgui, false));
	}

	[TestMethod]
	public void TestAddedNeedThatSuppliesAnEarlierNeedIsDecidedFirst()
	{
		// The record lists a need before the need whose closure supplies it; deciding it first kept both adds, and the next run dropped it
		IWYUInfo package = Info("UObject/Package.h");
		IWYUInfo tags = Info("NativeGameplayTags.h");
		tags.SeenTransitiveIncludes.Add(package.File);
		tags.SeenTransitiveIncludes.Add("d:/p/GameplayTagContainer.h");
		package.SeenTransitiveIncludes.Add("d:/p/ObjectMacros.h");
		IWYUIncludeEntry packageNeed = new() { Full = package.File, Printable = "UObject/Package.h", Resolved = package, RequiredBeforeLine = 202 };
		IWYUIncludeEntry tagsNeed = new() { Full = tags.File, Printable = "NativeGameplayTags.h", Resolved = tags, RequiredBeforeLine = 459 };
		IWYUIncludeEntry unresolved = new() { Full = "d:/p/Unresolved.h", Printable = "Unresolved.h" };
		CollectionAssert.AreEqual(new[] { tagsNeed, packageNeed, unresolved }, IWYUMode.ExcusersFirst([packageNeed, unresolved, tagsNeed]));
		CollectionAssert.AreEqual(new[] { tagsNeed, packageNeed, unresolved }, IWYUMode.ExcusersFirst([unresolved, tagsNeed, packageNeed]));
	}

	[TestMethod]
	public void TestGeneratedSourceNeedKeepsTheOwningFileSpelling()
	{
		// The file spells the header through its module's Public folder; its inlined .gen.cpp needs the module-relative spelling
		IWYUInfo cpp = Info("PhaseTransitionData.cpp");
		IWYUInfo phaseSelection = Info("Public/Transitions/PhaseSelection.h");
		Sees(cpp, phaseSelection, "ConditionalTransitionsRuntime/Public/Transitions/PhaseSelection.h").Line = 6;
		IWYUIncludeEntry need = new() { Full = phaseSelection.File, Printable = "Transitions/PhaseSelection.h", Resolved = phaseSelection, RequiredBeforeLine = 3 };

		IWYUIncludeEntry transferred = IWYUMode.WithSpellingSeenInFile(need, cpp);
		Assert.AreEqual("ConditionalTransitionsRuntime/Public/Transitions/PhaseSelection.h", transferred.Printable);
		Assert.AreEqual(need.Full, transferred.Full);
		Assert.AreEqual(3, transferred.RequiredBeforeLine);
		Assert.AreEqual("Transitions/PhaseSelection.h", need.Printable);

		// The first spelled line wins when the file spells the header twice
		Sees(cpp, phaseSelection, "Transitions/PhaseSelection.h").Line = 10;
		Assert.AreEqual("ConditionalTransitionsRuntime/Public/Transitions/PhaseSelection.h", IWYUMode.WithSpellingSeenInFile(need, cpp).Printable);

		IWYUInfo unspelled = Info("Other.cpp");
		Assert.AreSame(need, IWYUMode.WithSpellingSeenInFile(need, unspelled));
	}

	[TestMethod]
	public void TestUnspelledThirdPartyIncludeBehindAnotherThirdPartyHeaderIsAdded()
	{
		IWYUInfo metadata = Info("ReplayMetadata.h");
		IWYUInfo utils = Info("ReplayFlatbuffersUtils.h");
		Sees(metadata, utils, "ReplayFlatbuffersUtils.h");
		Sees(utils, null, "flatbuffers/flatbuffers.h");
		IWYUIncludeEntry builder = new() { Full = "d:/p/ThirdParty/flatbuffers/flatbuffer_builder.h", Printable = "flatbuffers/flatbuffer_builder.h" };

		SortedSet<string> includes = [];
		Dictionary<string, string> paths = [];
		IWYUMode.KeepUnspelledExternalInclude(metadata, builder, includes, paths);
		CollectionAssert.AreEqual(new[] { "\"flatbuffers/flatbuffer_builder.h\"" }, includes.ToArray());
		Assert.AreEqual(builder.Full, paths["\"flatbuffers/flatbuffer_builder.h\""]);

		includes.Clear();
		paths.Clear();
		IWYUInfo kept = Info("Kept.h");
		metadata.Includes.Add(Sees(metadata, kept, "Kept.h"));
		Sees(kept, null, "flatbuffers/flatbuffers.h");
		IWYUMode.KeepUnspelledExternalInclude(metadata, builder, includes, paths);
		Assert.AreEqual(0, includes.Count);

		Sees(utils, null, "flatbuffers/flatbuffer_builder.h");
		IWYUMode.KeepUnspelledExternalInclude(metadata, builder, includes, paths);
		CollectionAssert.AreEqual(new[] { "\"ReplayFlatbuffersUtils.h\"" }, includes.ToArray());
	}

	[TestMethod]
	public void TestCarrierIgnoresIncludesThisPassRemoves()
	{
		IWYUInfo style = Info("Style.h");
		IWYUInfo debugUtilities = Info("DebugUtilities.h");
		Sees(style, debugUtilities, "DebugUtilities.h");
		string imgui = Sees(debugUtilities, null, "imgui.h").Full;
		debugUtilities.Projected = true;

		Assert.IsFalse(Carry(style, imgui, false).Kept);
		debugUtilities.RecommendedIncludePaths.Add(imgui);
		Assert.IsTrue(Carry(style, imgui, false).Kept);
	}

	// VEUVPacking.h: VEUVVoxelGrid.h's plan keeps VEUVEigen.h as the carrier of its own Eigen need, so the plan keeps VEUVVoxelGrid.h for Matrix.h
	// as the write does instead of VEUVCharting.h, and FVoxelGrid, which VEUVVoxelGrid.h declares, gets no forward declaration
	[TestMethod]
	public void TestPlanKeepsTheCarrierTheWriteKeepsThroughAPlannedKeep()
	{
		IWYUInfo packing = Info("VEUVPacking.h");
		IWYUInfo voxelGrid = Info("VEUVVoxelGrid.h");
		IWYUInfo charting = Info("VEUVCharting.h");
		IWYUInfo solver = Info("VEUVSolver.h");
		IWYUInfo types = Info("VEUV/VEUVTypes.h");
		IWYUInfo eigen = Info("VEUVEigen.h");
		Sees(packing, null, "CoreMinimal.h");
		Sees(packing, voxelGrid, "VEUVVoxelGrid.h");
		Sees(packing, charting, "VEUVCharting.h");
		voxelGrid.Includes.Add(Sees(voxelGrid, types, "VEUV/VEUVTypes.h"));
		voxelGrid.RecommendedIncludePaths.Add(types.File);
		Sees(voxelGrid, eigen, "VEUVEigen.h");
		voxelGrid.Projected = voxelGrid.RewrittenThisPass = true;
		Sees(charting, eigen, "VEUVEigen.h");
		charting.Includes.Add(Sees(charting, solver, "VEUVSolver.h"));
		charting.RecommendedIncludePaths.Add(solver.File);
		charting.Projected = charting.RewrittenThisPass = true;
		Sees(solver, eigen, "VEUVEigen.h");
		string matrix = Sees(eigen, null, "Eigen/src/Core/Matrix.h").Full;

		Assert.AreEqual(charting.File, Carry(packing, matrix, false).Paths.Values.Single());
		Assert.IsTrue(IWYUMode.RecordPlannedKeeps(voxelGrid, []));
		Assert.AreEqual(voxelGrid.File, Carry(packing, matrix, false).Paths.Values.Single());

		Dictionary<IWYUInfo, IWYUMode.PlannedIncludeEdits> plans = new() { [voxelGrid] = new IWYUMode.PlannedIncludeEdits(), [charting] = new IWYUMode.PlannedIncludeEdits { Removed = [eigen.File] } };
		ConcurrentDictionary<IWYUInfo, HashSet<string>> memo = new();
		SortedSet<string> written = [];
		Dictionary<string, string> writtenPaths = [];
		Assert.IsTrue(IWYUMode.KeepSeenCarrier(packing, matrix, false, written, writtenPaths, null, include => IWYUMode.ClosureAfterEditsOf(include, plans, memo)));
		Assert.AreEqual(voxelGrid.File, writtenPaths.Values.Single());

		IWYUForwardEntry gridForward = new() { Printable = "namespace VEUV { class FVoxelGrid; }", Providers = [solver.File, voxelGrid.File] };
		IWYUForwardEntry contextForward = new() { Printable = "namespace VEUV { struct FGlobalSolveContext; }", Providers = [charting.File] };
		Assert.IsFalse(IWYUMode.IsProvidedByKeptInclude(packing, gridForward));
		Assert.IsTrue(IWYUMode.IsProvidedByKeptInclude(packing, gridForward, keptSeen: writtenPaths.Values));
		Assert.IsFalse(IWYUMode.IsProvidedByKeptInclude(packing, contextForward, keptSeen: writtenPaths.Values));
		Assert.IsFalse(IWYUMode.IsProvidedByKeptInclude(packing, gridForward, new HashSet<string> { voxelGrid.File }, keptSeen: writtenPaths.Values));
	}

	[TestMethod]
	public void TestSpelledIncludeThatStaysExcusesLikeAKeptOne()
	{
		IWYUInfo lint = Info("FogLint.cpp");
		IWYUInfo regionMap = Info("FogOfWarRegionMap.h");
		IWYUInfo platformMemory = Info("PlatformMemory.h");
		IWYUInfo removed = Info("Removed.h");
		IWYUIncludeEntry platformMemoryEntry = Sees(lint, platformMemory, "HAL/PlatformMemory.h");
		lint.Includes.Add(Sees(lint, regionMap, "FogOfWarRegionMap.h"));
		Sees(lint, removed, "Removed.h");
		lint.Includes.Add(new IWYUIncludeEntry { Full = "d:/p/ThirdParty/intrin.h", Printable = "intrin.h", System = true });
		lint.TransitiveIncludes.Add(regionMap.File);
		lint.TransitiveIncludes.Add(platformMemory.File);

		CollectionAssert.AreEqual(lint.Includes, IWYUMode.GetExcusingIncludes(lint, false));
		CollectionAssert.AreEqual(new[] { lint.Includes[0], lint.Includes[1], platformMemoryEntry }, IWYUMode.GetExcusingIncludes(lint, true));
	}

	[TestMethod]
	public void TestNeedIsDeliveredOnlyThroughAnotherNeed()
	{
		IWYUInfo registry = Info("QuestEditorViewRegistry.cpp");
		IWYUInfo objectH = Info("UObject/Object.h");
		IWYUInfo viewTypes = Info("QuestEditorViewTypes.h");
		IWYUInfo objectBase = Info("UObject/UObjectBase.h");
		registry.Includes.Add(new IWYUIncludeEntry { Full = objectH.File, Printable = "UObject/Object.h", Resolved = objectH });
		registry.Includes.Add(new IWYUIncludeEntry { Full = viewTypes.File, Printable = "QuestEditorViewTypes.h", Resolved = viewTypes });
		viewTypes.Includes.Add(new IWYUIncludeEntry { Full = objectBase.File, Printable = "UObject/UObjectBase.h", Resolved = objectBase });
		IWYUMode.CalculateTransitive(registry, registry, registry.TransitiveIncludes, null, false, false);

		Assert.IsTrue(registry.TransitiveIncludes.Contains(objectH.File));
		HashSet<string> delivered = IWYUMode.GetDeliveredByNeeds(registry);
		Assert.IsFalse(delivered.Contains(objectH.File));
		Assert.IsTrue(delivered.Contains(objectBase.File));

		viewTypes.Includes.Add(new IWYUIncludeEntry { Full = objectH.File, Printable = "UObject/Object.h", Resolved = objectH });
		Assert.IsTrue(IWYUMode.GetDeliveredByNeeds(registry).Contains(objectH.File));
	}

	[TestMethod]
	public void RedundantSeenIncludeKnownOnlyByItsTextIsNotKeptInPlace()
	{
		// The header as written: CoreMinimal.h, NaniteDefinitions.h, Rendering/NaniteResources.h; the one need carries the definitions after
		// what they need, while the spelled one, a file no .wio records, needed CoreMinimal.h above it, which the rewrite drops
		IWYUInfo skinning = Info("NaniteEncodeSkinning.h");
		IWYUInfo coreMinimal = Info("CoreMinimal.h");
		IWYUInfo definitions = Info("Shaders/Shared/NaniteDefinitions.h");
		IWYUInfo resources = Info("Rendering/NaniteResources.h");
		IWYUInfo bulkData = Info("Serialization/BulkData.h");
		skinning.HasNeeds = true;
		resources.HasNeeds = true;
		bulkData.HasNeeds = true;
		Sees(skinning, coreMinimal, "CoreMinimal.h");
		IWYUIncludeEntry seenDefinitions = Sees(skinning, definitions, "NaniteDefinitions.h");
		IWYUIncludeEntry seenResources = Sees(skinning, resources, "Rendering/NaniteResources.h");
		IWYUIncludeEntry seenBulkData = Sees(skinning, bulkData, "Serialization/BulkData.h");
		skinning.Includes.Add(new IWYUIncludeEntry { Full = resources.File, Printable = "Rendering/NaniteResources.h", Resolved = resources });
		resources.Includes.Add(new IWYUIncludeEntry { Full = bulkData.File, Printable = "Serialization/BulkData.h", Resolved = bulkData });
		resources.Includes.Add(new IWYUIncludeEntry { Full = definitions.File, Printable = "NaniteDefinitions.h", Resolved = definitions });

		HashSet<string> delivered = IWYUMode.GetDeliveredByNeeds(skinning);
		Assert.IsTrue(delivered.Contains(definitions.File));
		Assert.IsFalse(IWYUMode.IsKeptRedundantSeen(skinning, seenDefinitions, delivered));
		Assert.IsTrue(IWYUMode.IsKeptRedundantSeen(skinning, seenBulkData, delivered));
		Assert.IsFalse(IWYUMode.IsKeptRedundantSeen(skinning, seenResources, delivered));

		// A record without needs states no lines either, so its redundant seen includes stay as before
		skinning.HasNeeds = false;
		Assert.IsTrue(IWYUMode.IsKeptRedundantSeen(skinning, seenDefinitions, delivered));
	}

	[TestMethod]
	public void TestRewrittenHeaderSuppliesTheIncludesItAdds()
	{
		IWYUInfo component = Info("OfferInteractableComponent.h");
		IWYUInfo utils = Info("VerseInteropUtils.h");
		Sees(component, null, "Marketplace.offer_interactable_component.gen.h");
		IWYUIncludeEntry added = new() { Full = utils.File, Printable = "VerseInteropUtils.h", Resolved = utils };
		component.Includes.Add(added);
		component.RecommendedIncludePaths.Add(added.Full);
		component.Projected = true;

		HashSet<string> seen = [];
		IWYUMode.CalculateTransitive(component, component, seen, [], true, true);
		CollectionAssert.Contains(seen.ToArray(), utils.File);

		seen.Clear();
		component.Projected = false;
		IWYUMode.CalculateTransitive(component, component, seen, [], true, true);
		CollectionAssert.DoesNotContain(seen.ToArray(), utils.File);
	}

	[TestMethod]
	public void TestPlannedClosureKeepsWhatThePlanWritesWhicheverScopeRewritesTheFile()
	{
		// DelMarObjectiveProcessor_RaceFinished.h needs Math/Range.h, which its base reaches only through a spelling VerbFilter.h does not need
		IWYUInfo raceFinished = Info("DelMarObjectiveProcessor_RaceFinished.h");
		IWYUInfo processorBase = Info("DelMarObjectiveProcessorBase.h");
		IWYUInfo verbFilter = Info("VerbFilter.h");
		IWYUInfo verbTypes = Info("VerbTypes.h");
		IWYUInfo range = Info("Math/Range.h");
		IWYUIncludeEntry baseEntry = Sees(raceFinished, processorBase, "DelMarObjectiveProcessorBase.h");
		raceFinished.Includes.Add(baseEntry);
		raceFinished.Includes.Add(new IWYUIncludeEntry { Full = range.File, Printable = "Math/Range.h", Resolved = range });
		processorBase.Includes.Add(Sees(processorBase, verbFilter, "VerbFilter.h"));
		Sees(verbFilter, verbTypes, "VerbTypes.h");
		Sees(verbTypes, range, "Math/Range.h");
		IWYUInfo[] infos = [raceFinished, processorBase, verbFilter, verbTypes, range];
		foreach (IWYUInfo info in infos)
		{
			info.RecommendedIncludePaths.UnionWith(info.Includes.Select(include => include.Full));
		}
		raceFinished.Projected = true;
		processorBase.NeedsSeenClosure = true;

		HashSet<string> ClosureWithVerbFilter(bool rewritten, HashSet<string>? planRemoved, bool keptForDependents)
		{
			verbFilter.Projected = rewritten;
			verbFilter.PlannedKeeps = null;
			verbFilter.KeptForDependents = keptForDependents ? [verbTypes.File] : null;
			processorBase.SeenTransitiveIncludes.Clear();
			IWYUMode.CalculateTransitive(processorBase, processorBase, processorBase.SeenTransitiveIncludes, processorBase.SeenTransitiveForwardDeclarations, true, true);
			if (rewritten && IWYUMode.RecordPlannedKeeps(verbFilter, planRemoved))
			{
				CollectionAssert.AreEqual(new[] { raceFinished }, IWYUMode.RecalculateSeenClosures(infos, [verbFilter], false));
			}
			return [.. processorBase.SeenTransitiveIncludes];
		}

		// Never rewritten, VerbFilter.h is as written; a dependent that is never rewritten keeping the planned removal, or no plan at all, writes the same
		HashSet<string> asWritten = ClosureWithVerbFilter(false, null, false);
		CollectionAssert.Contains(asWritten.ToArray(), range.File);
		Assert.IsTrue(asWritten.SetEquals(ClosureWithVerbFilter(true, [verbTypes.File], true)));
		Assert.IsTrue(asWritten.SetEquals(ClosureWithVerbFilter(true, null, false)));
		Assert.IsTrue(IWYUMode.SeenClosureOf(baseEntry, false)!.Contains(range.File));

		// A removal the plan carries out is gone from the closure, and the explained chain follows the same edges
		HashSet<string> removed = ClosureWithVerbFilter(true, [verbTypes.File], false);
		CollectionAssert.DoesNotContain(removed.ToArray(), range.File);
		Assert.IsNull(IWYUMode.FindSeenClosurePath(raceFinished, baseEntry, range.File));
		ClosureWithVerbFilter(true, [verbTypes.File], true);
		CollectionAssert.AreEqual(new[] { processorBase.File, verbFilter.File, verbTypes.File, range.File }, IWYUMode.FindSeenClosurePath(raceFinished, baseEntry, range.File)!);
	}

	[TestMethod]
	public void TestSeenWalkContinuesThroughFilesWithoutRecord()
	{
		IWYUInfo component = Info("Component.h");
		IWYUInfo utils = Info("VerseInteropUtils.h");
		IWYUInfo core = Info("CoreMinimal.h");
		Sees(utils, core, "CoreMinimal.h");
		IWYUIncludeEntry genH = Sees(component, null, "SceneGraph.tick_events.gen.h");
		string nestedGenH = "d:/p/VNI/SceneGraph.verse_types.gen.h";
		Dictionary<string, IWYUInfo> infos = new() { [component.File] = component, [utils.File] = utils, [core.File] = core };
		Dictionary<string, ConcurrentDictionary<string, StrongBox<int>>> graph = new()
		{
			[genH.Full] = new() { [nestedGenH] = new(1) },
			[nestedGenH] = new() { [utils.File] = new(1) },
			[utils.File] = new() { [core.File] = new(1) },
		};
		genH.UnrecordedIncludes = IWYUMode.ResolveUnrecordedIncludes(graph, EnteredByOneUnit(graph), infos).GetValueOrDefault(genH.Full);

		HashSet<string> seen = [];
		IWYUMode.CalculateTransitive(component, component, seen, [], true, true);
		CollectionAssert.IsSubsetOf(new[] { genH.Full, nestedGenH, utils.File, core.File }, seen.ToArray());

		IWYUInfo cpp = Info("Component.cpp");
		Sees(cpp, component, "Component.h");
		(SortedSet<string> includes, _, bool kept) = Carry(cpp, utils.File, false);
		Assert.IsTrue(kept);
		CollectionAssert.AreEqual(new[] { "\"Component.h\"" }, includes.ToArray());
	}

	[TestMethod]
	public void TestSeenWalkFollowsIncludeNextOfATextParsedHeader()
	{
		IWYUInfo component = Info("OfferInteractableComponent.h");
		IWYUInfo typeHash = Info("TypeHash.h");
		IWYUInfo wrapper = Info("clang/include/stdint.h");
		IWYUInfo toolchain = Info("msvc/include/stdint.h");
		component.Includes.Add(Sees(component, typeHash, "Templates/TypeHash.h"));
		Sees(typeHash, wrapper, "stdint.h");
		Dictionary<string, IWYUInfo> infos = new() { [component.File] = component, [typeHash.File] = typeHash, [wrapper.File] = wrapper, [toolchain.File] = toolchain };
		Dictionary<string, ConcurrentDictionary<string, StrongBox<int>>> graph = new()
		{
			[typeHash.File] = new() { [wrapper.File] = new(1) },
			[wrapper.File] = new() { [toolchain.File] = new(1) },
		};
		typeHash.Source = new IWYUFile();
		IWYUMode.ResolveUnrecordedIncludes(graph, EnteredByOneUnit(graph), infos);
		Assert.AreEqual(1, typeHash.IncludesSeenInFile.Count);
		IWYUMode.CalculateTransitive(typeHash, typeHash, typeHash.SeenTransitiveIncludes, typeHash.SeenTransitiveForwardDeclarations, true, true);

		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(component, toolchain.File, false));
	}

	[TestMethod]
	public void TestTextParsedHeaderTakesNoGraphEdgeForAnIncludeWrittenUnderAnUnsettledCondition()
	{
		IWYUInfo analysis = Info("ClangPlatformCodeAnalysis.h");
		IWYUInfo constants = Info("AutoRTFM/Constants.h");
		IWYUInfo stdint = Info("msvc/include/stdint.h");
		analysis.Includes.Add(new IWYUIncludeEntry { Full = constants.File, Printable = "\"AutoRTFM/Constants.h\"", Resolved = constants });
		analysis.ConditionalTextIncludes = [constants.File];
		Dictionary<string, IWYUInfo> infos = new() { [analysis.File] = analysis, [constants.File] = constants, [stdint.File] = stdint };
		// Two units enter the header and one of them takes the condition
		Dictionary<string, ConcurrentDictionary<string, StrongBox<int>>> graph = new()
		{
			[analysis.File] = new() { [constants.File] = new(1), [stdint.File] = new(2) },
		};
		Dictionary<string, StrongBox<int>> enteredUnits = new() { [analysis.File] = new(2), [constants.File] = new(1), [stdint.File] = new(2) };
		IWYUMode.ResolveUnrecordedIncludes(graph, enteredUnits, infos);

		CollectionAssert.AreEqual(new[] { stdint.File }, analysis.IncludesSeenInFile.Select(seen => seen.Full).ToArray());
	}

	[TestMethod]
	public void TestTextParsedHeaderTakesTheGraphEdgeForAnUnsettledConditionEveryUnitEnteringItTakes()
	{
		IWYUInfo wrapper = Info("UnrealUSDWrapper.h");
		IWYUInfo start = Info("USDIncludesStart.h");
		IWYUInfo windowsHWrapper = Info("Windows/WindowsHWrapper.h");
		IWYUInfo minWindows = Info("Windows/MinWindows.h");
		IWYUInfo windows = Info("sdk/um/windows.h");
		IWYUInfo winbase = Info("sdk/um/winbase.h");
		IWYUInfo processEnv = Info("sdk/um/processenv.h");
		wrapper.Includes.Add(Sees(wrapper, start, "USDIncludesStart.h"));
		start.Includes.Add(new IWYUIncludeEntry { Full = windowsHWrapper.File, Printable = "\"Windows/WindowsHWrapper.h\"", Resolved = windowsHWrapper });
		start.ConditionalTextIncludes = [windowsHWrapper.File];
		windowsHWrapper.Includes.Add(Sees(windowsHWrapper, minWindows, "Windows/MinWindows.h"));
		minWindows.Includes.Add(new IWYUIncludeEntry { Full = windows.File, Printable = "<Windows.h>", Resolved = windows, System = true });
		minWindows.ConditionalTextIncludes = [windows.File];
		Sees(windows, winbase, "winbase.h");
		Sees(winbase, processEnv, "processenv.h");
		foreach (IWYUInfo recorded in new[] { wrapper, windowsHWrapper, windows, winbase, processEnv })
		{
			recorded.Source = new IWYUFile();
		}
		Dictionary<string, IWYUInfo> infos = new[] { wrapper, start, windowsHWrapper, minWindows, windows, winbase, processEnv }.ToDictionary(info => info.File);
		Dictionary<string, ConcurrentDictionary<string, StrongBox<int>>> graph = new()
		{
			[wrapper.File] = new() { [start.File] = new(3) },
			[start.File] = new() { [windowsHWrapper.File] = new(3) },
			[windowsHWrapper.File] = new() { [minWindows.File] = new(3) },
			[minWindows.File] = new() { [windows.File] = new(3) },
			[windows.File] = new() { [winbase.File] = new(3) },
			[winbase.File] = new() { [processEnv.File] = new(3) },
		};
		Dictionary<string, StrongBox<int>> enteredUnits = graph.Values.SelectMany(includedFiles => includedFiles.Keys).ToDictionary(file => file, _ => new StrongBox<int>(3));
		IWYUMode.ResolveUnrecordedIncludes(graph, enteredUnits, infos);

		CollectionAssert.AreEqual(new[] { windowsHWrapper.File }, start.IncludesSeenInFile.Select(seen => seen.Full).ToArray());
		CollectionAssert.AreEqual(new[] { windows.File }, minWindows.IncludesSeenInFile.Select(seen => seen.Full).ToArray());
		IWYUMode.CalculateTransitive(start, start, start.SeenTransitiveIncludes, start.SeenTransitiveForwardDeclarations, true, true);
		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(wrapper, processEnv.File, false));
	}

	[TestMethod]
	public void TestUnenteredNeedAheadOfExternalsTheFileSpellsAsWrittenIsDropped()
	{
		IWYUInfo cpp = Info("SymbolHelpers.cpp");
		string windows = "sdk/um/Windows.h";
		string rpc = "sdk/shared/rpc.h";
		cpp.KeptAsWritten = [windows];
		cpp.UnspelledExternalIncludes = [new IWYUIncludeEntry { Full = rpc, Printable = rpc }];
		IWYUInfo wrapperInfo = Info("Windows/WindowsHWrapper.h");
		IWYUIncludeEntry wrapper = new() { Full = wrapperInfo.File, Printable = "Windows/WindowsHWrapper.h", Resolved = wrapperInfo, RequiredBeforeLine = 18, Before = [rpc] };
		// The pass adds the need to the file itself; that never makes it entered as written
		cpp.Projected = true;
		cpp.Includes.Add(wrapper);
		Dictionary<string, int> spelledLines = new() { [windows] = 13 };

		HashSet<string>? entered = null;
		Assert.IsTrue(IWYUMode.IsUnenteredNeedAheadOfKeptExternals(cpp, wrapper, spelledLines, ref entered));

		IWYUInfo paths = Info("Misc/Paths.h");
		Sees(cpp, paths, "Misc/Paths.h");
		Sees(paths, wrapperInfo, "Windows/WindowsHWrapper.h");
		entered = null;
		Assert.IsFalse(IWYUMode.IsUnenteredNeedAheadOfKeptExternals(cpp, wrapper, spelledLines, ref entered));
		cpp.IncludesSeenInFile.Clear();

		spelledLines[windows] = 20;
		entered = null;
		Assert.IsFalse(IWYUMode.IsUnenteredNeedAheadOfKeptExternals(cpp, wrapper, spelledLines, ref entered));
	}

	// WmfMediaCodecGenerator.h: its SDK includes come only through WmfMediaCommon.h, whose own Allow/Hide bracket wraps them. The Allow need
	// that has to precede them is carried with them, so it is never added on its own; it is once any of them enters without it or the file writes one.
	[TestMethod]
	public void TestPrerequisiteOfIncludesAKeptCarrierBracketsIsNotAdded()
	{
		string common = "e:/p/WmfMediaCommon.h";
		string codec = "e:/p/IWmfMediaCodec.h";
		string allow = "e:/e/Windows/AllowWindowsPlatformTypes.h";
		string hide = "e:/e/Windows/HideWindowsPlatformTypes.h";
		string d3d9 = "sdk/shared/d3d9.h";
		string mfidl = "sdk/um/mfidl.h";
		IWYUIncludeEntry need = new() { Full = allow, Printable = "Windows/AllowWindowsPlatformTypes.h", RequiredBeforeLine = 38, Before = [d3d9, mfidl] };
		Dictionary<string, int> spelledLines = new() { [common] = 5, [codec] = 6 };
		Dictionary<string, HashSet<string>> closures = new()
		{
			[common] = [allow, d3d9, mfidl, hide],
			[codec] = ["e:/e/Windows/WindowsHWrapper.h"],
		};
		HashSet<string>? ClosureOf(string full) => closures.GetValueOrDefault(full);
		List<string> kept = [common, codec, allow];
		Assert.IsTrue(IWYUMode.IsPrerequisiteCarriedByKeptIncludes(need, spelledLines, kept, ClosureOf, carrier => spelledLines[carrier] < need.RequiredBeforeLine));

		// A carrier written below the required line does not carry it there
		Assert.IsFalse(IWYUMode.IsPrerequisiteCarriedByKeptIncludes(need, spelledLines, kept, ClosureOf, carrier => false));

		// The file writes one of the includes itself
		Assert.IsFalse(IWYUMode.IsPrerequisiteCarriedByKeptIncludes(need, spelledLines, [.. kept, d3d9], ClosureOf, carrier => true));

		// Another kept include enters one of them without the need
		closures[codec] = [mfidl];
		Assert.IsFalse(IWYUMode.IsPrerequisiteCarriedByKeptIncludes(need, spelledLines, kept, ClosureOf, carrier => true));
		closures[codec] = [];

		// A spelled need stays
		spelledLines[allow] = 4;
		Assert.IsFalse(IWYUMode.IsPrerequisiteCarriedByKeptIncludes(need, spelledLines, kept, ClosureOf, carrier => true));
		spelledLines.Remove(allow);

		// An add is no carrier: it is written below the need
		spelledLines.Remove(common);
		Assert.IsFalse(IWYUMode.IsPrerequisiteCarriedByKeptIncludes(need, spelledLines, kept, ClosureOf, carrier => true));
	}

	// D3D11StateCache.cpp: its matching header carried D3D11StateCachePrivate.h as written, but the same pass rewrites that header without it.
	// The need (own use at line 13, before the SDK headers) is carried only by what the carrier still includes once written, so it is added.
	[TestMethod]
	public void TestPrerequisiteIsNotCarriedByACarrierThisPassRewritesWithoutIt()
	{
		string header = "e:/p/D3D11StateCache.h";
		string stateCachePrivate = "e:/p/D3D11StateCachePrivate.h";
		string d3d11 = "sdk/um/d3d11.h";
		string d3dcommon = "sdk/um/d3dcommon.h";
		IWYUIncludeEntry need = new() { Full = stateCachePrivate, Printable = "D3D11StateCachePrivate.h", RequiredBeforeLine = 13, Before = [d3d11, d3dcommon] };
		IWYUIncludeEntry headerEntry = new() { Full = header, Printable = "D3D11StateCache.h" };
		Dictionary<string, int> spelledLines = new() { [header] = 9 };
		List<string> kept = [header, stateCachePrivate];
		HashSet<string>? AsWritten(IWYUIncludeEntry entry) => entry.Full == header ? [stateCachePrivate, d3d11, d3dcommon] : null;
		HashSet<string>? PostEdit(IWYUIncludeEntry entry) => entry.Full == header ? ["e:/e/HAL/Platform.h"] : null;
		bool Carried(Func<IWYUIncludeEntry, HashSet<string>?>? postEdit) => IWYUMode.IsPrerequisiteCarriedByKeptIncludes(need, spelledLines, kept,
			full => full == header ? IWYUMode.GetKeptCarrierClosure(headerEntry, spelledLines.ContainsKey(full), postEdit, AsWritten) : null, carrier => spelledLines[carrier] < need.RequiredBeforeLine);

		// Planned on the text as written the header carries it; once the header's own rewrite is known it no longer does
		Assert.IsTrue(Carried(null));
		Assert.IsFalse(Carried(PostEdit));

		// A rewrite that keeps the carrier's include still carries it
		Assert.IsTrue(Carried(entry => AsWritten(entry)));
	}

	// The matching header (line 3) as written enters both the need and the include it must precede; this pass rewrites the header to keep only the latter.
	// The header still supplies the before but no longer the need, so the need is not dropped as carried and is added for its own use at line 47.
	[TestMethod]
	public void TestNeedBeforeAnIncludeTheRewrittenMatchingHeaderStillEntersIsNotPrerequisiteCarried()
	{
		string header = "e:/p/MeshMergingSettingsCustomization.h";
		string settings = "e:/e/MeshMerge/MeshMergingSettings.h";
		string overrideReset = "e:/e/PropertyEditor/OverrideResetToDefault.h";
		IWYUIncludeEntry need = new() { Full = settings, Printable = "MeshMerge/MeshMergingSettings.h", RequiredBeforeLine = 47, Before = [overrideReset] };
		IWYUIncludeEntry headerEntry = new() { Full = header, Printable = "MeshMergingSettingsCustomization.h" };
		Dictionary<string, int> spelledLines = new() { [header] = 3 };
		List<string> kept = [header, settings];
		HashSet<string>? AsWritten(IWYUIncludeEntry entry) => entry.Full == header ? [settings, overrideReset] : null;
		HashSet<string>? PostEdit(IWYUIncludeEntry entry) => entry.Full == header ? [overrideReset] : null;
		bool Carried(Func<IWYUIncludeEntry, HashSet<string>?>? postEdit) => IWYUMode.IsPrerequisiteCarriedByKeptIncludes(need, spelledLines, kept,
			full => full == header ? IWYUMode.GetKeptCarrierClosure(headerEntry, spelledLines.ContainsKey(full), postEdit, AsWritten) : null, carrier => spelledLines[carrier] < need.RequiredBeforeLine);

		Assert.IsTrue(Carried(null));
		Assert.IsFalse(Carried(PostEdit));
	}

	[TestMethod]
	public void TestKeptIncludeWithoutRecordSuppliesWhatTheGraphsShowItIncluding()
	{
		IWYUInfo header = Info("VerseUnlockChangedEvent.h");
		IWYUInfo utils = Info("VerseInteropUtils.h");
		IWYUIncludeEntry genH = Sees(header, null, "GameplayProgression.Unlocks.unlock_changed_event.gen.h");
		header.Includes.Add(genH);
		Dictionary<string, IWYUInfo> infos = new() { [header.File] = header, [utils.File] = utils };
		Dictionary<string, ConcurrentDictionary<string, StrongBox<int>>> graph = new()
		{
			[genH.Full] = new() { [utils.File] = new(1) },
		};
		genH.UnrecordedIncludes = IWYUMode.ResolveUnrecordedIncludes(graph, EnteredByOneUnit(graph), infos).GetValueOrDefault(genH.Full);
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(header, utils.File, false));

		IWYUMode.CalculateUnrecordedSeenClosures(header, false);
		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(header, utils.File, false));
	}

	[TestMethod]
	public void TestForwardDeclarationIsSuppliedByAKeptIncludeReachingItsProvider()
	{
		IWYUInfo module = Info("VestaModule.h");
		IWYUInfo kept = Info("Kept.h");
		string moduleInterface = "d:/p/Modules/ModuleInterface.h";
		module.Includes.Add(new IWYUIncludeEntry { Full = kept.File, Printable = "Kept.h", Resolved = kept });
		kept.SeenTransitiveIncludes.Add(moduleInterface);
		IWYUForwardEntry forward = new() { Printable = "class IModuleInterface;", Present = false, Providers = [moduleInterface] };

		Assert.IsTrue(IWYUMode.IsProvidedByKeptInclude(module, forward));
		Assert.IsFalse(IWYUMode.IsProvidedByKeptInclude(module, forward, new HashSet<string> { kept.File }));
		Assert.IsFalse(IWYUMode.IsProvidedByKeptInclude(module, forward with { Providers = [] }));
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(module, forward.Printable, true));

		IWYUInfo cpp = Info("VestaModule.cpp");
		Sees(cpp, null, "Modules/ModuleInterface.h").Full = moduleInterface;
		SortedSet<string> includes = [];
		Dictionary<string, string> paths = [];
		Assert.IsTrue(IWYUMode.KeepSeenProvider(cpp, forward, includes, paths));
		CollectionAssert.AreEqual(new[] { "\"Modules/ModuleInterface.h\"" }, includes.ToArray());
		Assert.AreEqual(moduleInterface, paths["\"Modules/ModuleInterface.h\""]);
	}

	[TestMethod]
	public void TestForwardingHeaderNameEndsInFwd()
	{
		Assert.IsTrue(IWYUMode.IsForwardingHeaderName("d:/p/RHI/Public/RHIFwd.h"));
		Assert.IsTrue(IWYUMode.IsForwardingHeaderName("d:/p/Core/Public/Containers/ContainersFwd.h"));
		Assert.IsFalse(IWYUMode.IsForwardingHeaderName("d:/p/Fwd/Public/Types.h"));
		Assert.IsFalse(IWYUMode.IsForwardingHeaderName("d:/p/Core/Public/FwdHelpers.h"));
		Assert.IsFalse(IWYUMode.IsForwardingHeaderName("d:/p/Core/Public/RHIFWD.h"));
	}

	[TestMethod]
	public void TestHeaderKeepsTheForwardingHeaderItIncludesInsteadOfWritingItsDeclarations()
	{
		// SceneTextureReductions.h: RHIFwd.h declares EShaderPlatform and ERHIFeatureLevel::Type, the header's only uses of it, so it stays and
		// neither declaration is written; the kept include then supplies the second declaration like a kept need
		IWYUInfo header = Info("Renderer/Private/SceneTextureReductions.h");
		IWYUInfo rhiFwd = Info("RHI/Public/RHIFwd.h");
		IWYUInfo renderGraphFwd = Info("RenderCore/Public/RenderGraphFwd.h");
		Sees(header, renderGraphFwd, "RenderGraphFwd.h");
		Sees(header, rhiFwd, "RHIFwd.h");
		IWYUForwardEntry shaderPlatform = new() { Printable = "enum EShaderPlatform : uint16;", Present = false, Providers = [rhiFwd.File, "d:/p/RHI/Public/RHIShaderPlatform.h"] };
		IWYUForwardEntry featureLevel = new() { Printable = "namespace ERHIFeatureLevel { enum Type : int; }", Present = false, Providers = [rhiFwd.File] };
		SortedSet<string> includes = [];
		Dictionary<string, string> paths = [];

		Assert.IsFalse(IWYUMode.IsProvidedByKeptInclude(header, featureLevel, keptSeen: IWYUMode.GetKeptSeenForForwards(header, paths)));
		Assert.IsTrue(IWYUMode.KeepSeenForwardingHeader(header, shaderPlatform, includes, paths));
		CollectionAssert.AreEqual(new[] { "\"RHIFwd.h\"" }, includes.ToArray());
		Assert.AreEqual(rhiFwd.File, paths["\"RHIFwd.h\""]);
		Assert.IsTrue(IWYUMode.IsProvidedByKeptInclude(header, featureLevel, keptSeen: IWYUMode.GetKeptSeenForForwards(header, paths)));

		// Written below the use it supplies nothing, so the declaration is written
		SortedSet<string> belowUse = [];
		Assert.IsFalse(IWYUMode.KeepSeenForwardingHeader(header, shaderPlatform, belowUse, [], new HashSet<string> { rhiFwd.File }));
		Assert.AreEqual(0, belowUse.Count);
	}

	[TestMethod]
	public void TestHeaderStillWritesTheDeclarationWhenOnlyANonForwardingHeaderItIncludesDeclaresIt()
	{
		// The rule is for forwarding headers only: a seen RHIDefinitions.h declaring the entity still goes, a seen forwarding header that does not
		// declare it is not kept, and the header writes the declaration as before
		IWYUInfo header = Info("Renderer/Private/SceneTextureReductions.h");
		IWYUInfo definitions = Info("RHI/Public/RHIDefinitions.h");
		IWYUInfo renderGraphFwd = Info("RenderCore/Public/RenderGraphFwd.h");
		Sees(header, renderGraphFwd, "RenderGraphFwd.h");
		Sees(header, definitions, "RHIDefinitions.h");
		IWYUForwardEntry shaderPlatform = new() { Printable = "enum EShaderPlatform : uint16;", Present = false, Providers = [definitions.File] };
		SortedSet<string> includes = [];
		Dictionary<string, string> paths = [];

		Assert.IsFalse(IWYUMode.KeepSeenForwardingHeader(header, shaderPlatform, includes, paths));
		Assert.IsFalse(IWYUMode.KeepSeenForwardingHeader(header, shaderPlatform with { Providers = null! }, includes, paths));
		Assert.AreEqual(0, includes.Count);
		Assert.AreEqual(0, paths.Count);
	}

	[TestMethod]
	public void TestSourceFileIsUnaffectedByTheForwardingHeaderRule()
	{
		// A source file never writes a forward declaration; KeepSeenProvider keeps any seen provider, a forwarding header among them
		IWYUInfo cpp = Info("Renderer/Private/SceneTextureReductions.cpp");
		cpp.IsCpp = true;
		IWYUInfo rhiFwd = Info("RHI/Public/RHIFwd.h");
		Sees(cpp, rhiFwd, "RHIFwd.h");
		IWYUForwardEntry shaderPlatform = new() { Printable = "enum EShaderPlatform : uint16;", Present = false, Providers = [rhiFwd.File] };
		SortedSet<string> includes = [];
		Dictionary<string, string> paths = [];

		Assert.IsFalse(IWYUMode.KeepSeenForwardingHeader(cpp, shaderPlatform, includes, paths));
		Assert.AreEqual(0, includes.Count);
		Assert.IsTrue(IWYUMode.KeepSeenProvider(cpp, shaderPlatform, includes, paths));
		CollectionAssert.AreEqual(new[] { "\"RHIFwd.h\"" }, includes.ToArray());
	}

	// SRenderDocPluginHelpWindow.cpp: UnrealEngine.h, added at its required line 50, reaches Engine.h, which declares UEditorEngine, but the
	// extern at :17 uses it above the add, so the add supplies neither the provider nor Engine.h's forward declaration
	[TestMethod]
	public void TestForwardDeclarationIsNotSuppliedByAnAddWrittenBelowItsUse()
	{
		const string Declaration = "class UEditorEngine;";
		IWYUInfo window = Info("SRenderDocPluginHelpWindow.cpp");
		IWYUInfo unrealEngine = Info("UnrealEngine.h");
		string engine = "d:/p/Engine/Engine.h";
		unrealEngine.SeenTransitiveIncludes.Add(engine);
		unrealEngine.SeenTransitiveForwardDeclarations.Add(Declaration);
		IWYUIncludeEntry add = new() { Full = unrealEngine.File, Printable = "UnrealEngine.h", Resolved = unrealEngine };
		window.Includes.Add(add);
		IWYUForwardEntry forward = new() { Printable = Declaration, Present = false, Providers = ["d:/p/Editor/EditorEngine.h", engine] };
		Dictionary<string, int> writtenLines = new() { [unrealEngine.File] = 50 };

		IReadOnlySet<string> unplaced = IWYUMode.GetUnplacedForForwardUse(window, forward, new HashSet<string>(), full => writtenLines.GetValueOrDefault(full));
		CollectionAssert.AreEqual(new[] { unrealEngine.File }, unplaced.ToArray());
		Assert.IsFalse(IWYUMode.IsProvidedByKeptInclude(window, forward, unplaced));
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(window, Declaration, true, unplaced));

		// The use line places the add: above the use it supplies, below it it does not
		Assert.AreEqual(1, IWYUMode.GetUnplacedForForwardUse(window, forward with { UseLine = 17 }, new HashSet<string>(), full => writtenLines.GetValueOrDefault(full)).Count);
		writtenLines[unrealEngine.File] = 17;
		Assert.AreEqual(0, IWYUMode.GetUnplacedForForwardUse(window, forward with { UseLine = 17 }, new HashSet<string>(), full => writtenLines.GetValueOrDefault(full)).Count);

		// A kept spelled include reaching the provider supplies it, unless the use line shows it spelled below the use
		window.IncludesSeenInFile.Add(add);
		writtenLines[unrealEngine.File] = 18;
		unplaced = IWYUMode.GetUnplacedForForwardUse(window, forward, new HashSet<string>(), full => writtenLines.GetValueOrDefault(full));
		Assert.AreEqual(0, unplaced.Count);
		Assert.IsTrue(IWYUMode.IsProvidedByKeptInclude(window, forward, unplaced));
		Assert.AreEqual(1, IWYUMode.GetUnplacedForForwardUse(window, forward with { UseLine = 17 }, new HashSet<string>(), full => writtenLines.GetValueOrDefault(full)).Count);
	}

	[TestMethod]
	public void TestCppForwardDeclarationKeepsTheSeenIncludeThatSuppliesIt()
	{
		const string Declaration = "extern bool bValidity;";
		IWYUInfo actor = Info("Actor.cpp");
		IWYUInfo unrelated = Info("Unrelated.h");
		IWYUInfo utility = Info("Utility.h");
		IWYUInfo prop = Info("Prop.h");
		Sees(actor, unrelated, "Unrelated.h");
		Sees(actor, utility, "Utility.h");
		Sees(utility, prop, "Prop.h");
		Sees(prop, actor, "Actor.cpp");
		prop.ForwardDeclarations.Add(new IWYUForwardEntry { Printable = Declaration, Present = true });

		(SortedSet<string> includes, _, bool carried) = Carry(actor, Declaration, true);
		Assert.IsTrue(carried);
		CollectionAssert.AreEqual(new[] { "\"Utility.h\"" }, includes.ToArray());
		Assert.IsFalse(Carry(actor, "class FMissing;", true).Kept);

		IWYUIncludeEntry keptEntry = new() { Full = unrelated.File, Printable = "Unrelated.h", Resolved = unrelated };
		actor.Includes.Add(keptEntry);
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(actor, Declaration, true));
		unrelated.SeenTransitiveForwardDeclarations.Add(Declaration);
		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(actor, Declaration, true));
	}

	[TestMethod]
	public void TestPlanningSupplyCountsOnlyTheNeedsTheFileWrites()
	{
		// An excused need is supplied by its excuser, not written, so the planning check reaches only through the needs kept
		IWYUInfo cpp = Info("Planned.cpp");
		IWYUInfo excused = Info("Excused.h");
		IWYUInfo kept = Info("Kept.h");
		cpp.Includes.Add(Sees(cpp, excused, "Excused.h"));
		cpp.Includes.Add(Sees(cpp, kept, "Kept.h"));
		const string External = "d:/p/External.h";
		excused.SeenTransitiveIncludes.Add(External);

		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(cpp, External, false));
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(cpp, External, false, null, null, new HashSet<string> { kept.File }));
		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(cpp, External, false, null, null, new HashSet<string> { excused.File }));
	}

	[TestMethod]
	public void TestSupplierAddEntersAnUnspelledNeedItsClosureReaches()
	{
		const string Need = "d:/p/Need.h";
		const string Supplier = "d:/p/Supplier.h";
		const string Spelled = "d:/p/Spelled.h";
		Dictionary<string, int> spelledLines = new() { [Spelled] = 4 };
		HashSet<string> closure = [Need, Spelled];

		Assert.IsTrue(IWYUMode.IsEnteredBySupplierAdd(Need, Supplier, spelledLines, closure));
		// A spelled supplier enters its files where it stands, and a spelled need is placed by its own line
		Assert.IsFalse(IWYUMode.IsEnteredBySupplierAdd(Need, Spelled, spelledLines, closure));
		Assert.IsFalse(IWYUMode.IsEnteredBySupplierAdd(Spelled, Supplier, spelledLines, closure));
		Assert.IsFalse(IWYUMode.IsEnteredBySupplierAdd(Supplier, Supplier, spelledLines, [Supplier]));
		Assert.IsFalse(IWYUMode.IsEnteredBySupplierAdd(Need, Supplier, spelledLines, null));
	}

	[TestMethod]
	public void TestForwardDeclarationIsNotExcusedByAnIncludeSpelledAfterCode()
	{
		const string Declaration = "class UObject;";
		IWYUInfo utils = Info("FortEngineUtils.h");
		IWYUInfo evo = Info("EvoEngineUtils.h");
		utils.Includes.Add(Sees(utils, evo, "EvoEngineUtils.h"));
		evo.SeenTransitiveForwardDeclarations.Add(Declaration);
		HashSet<string> unplaced = [evo.File];

		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(utils, Declaration, true));
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(utils, Declaration, true, unplaced));
		Assert.IsFalse(IWYUMode.KeepSeenCarrier(utils, Declaration, true, [], [], unplaced));

		IWYUIncludeEntry anywhere = new() { Printable = "CoreTypes.h" };
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(anywhere, 10, anywhere, 13));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(anywhere, 47, anywhere, 13));
	}

	[TestMethod]
	public void TestConditionalIncludeAboveCodeSuppliesAForwardDeclarationUsedUnderItsCondition()
	{
		string[] lines =
		[
			"#include \"PrefabManager.h\"",
			"",
			"#if !UE_BUILD_SHIPPING",
			"#include \"SpawnLocation.h\"",
			"#endif",
			"",
			"void Setup();",
			"",
			"#if !UE_BUILD_SHIPPING",
			"void Spawn(ISpawnLocation* Location);",
			"#endif",
			"#if WITH_EDITOR",
			"#include \"EditorOnly.h\"",
			"#endif",
		];
		const string Spawn = "d:/p/SpawnLocation.h";
		const string Editor = "d:/p/EditorOnly.h";
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		Dictionary<string, int> spelled = new() { [Spawn] = 4, [Editor] = 13 };
		HashSet<string> unplaced = [Spawn, Editor];
		IReadOnlySet<string> Unplaced(int[][]? useChains) => IWYUMode.GetUnplacedForForward(lines, blocks, parents, spelled, unplaced, useChains);

		CollectionAssert.AreEquivalent(new[] { Editor }, Unplaced([[9]]).ToArray());
		Assert.AreSame(unplaced, Unplaced(null));
		Assert.AreSame(unplaced, Unplaced([[9], []]));
		// Below the code, in the branch of the use, it supplies it as well; whether it is written above the use is GetUnplacedForForwardUse's to judge
		CollectionAssert.AreEquivalent(new[] { Spawn }, Unplaced([[12]]).ToArray());
	}

	[TestMethod]
	public void TestCppIncludeBelowCodeInTheUseConditionSuppliesTheForwardDeclarationUsedAfterIt()
	{
		// BlackboardData.cpp: EditorEngine.h, included under the #if WITH_EDITOR below the code, delivers UEditorEngine to the extern after it in
		// that #if; no forward declaration may be added for it
		string[] lines =
		[
			"#include \"BehaviorTree/BlackboardData.h\"",
			"#include \"UObject/UObjectIterator.h\"",
			"",
			"#include UE_INLINE_GENERATED_CPP_BY_NAME(BlackboardData)",
			"",
			"UBlackboardData::FKeyUpdate UBlackboardData::OnUpdateKeys;",
			"",
			"#if WITH_EDITOR",
			"#include \"Async/Async.h\"",
			"#include \"Editor/EditorEngine.h\"",
			"",
			"extern UNREALED_API UEditorEngine* GEditor;",
			"#endif",
			"#if WITH_EDITORONLY_DATA",
			"#include \"Editor/Other.h\"",
			"#endif",
		];
		const string Async = "d:/p/Async.h";
		const string EditorEngine = "d:/p/EditorEngine.h";
		const string Other = "d:/p/Other.h";
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		Assert.IsTrue(IWYUMode.GetFirstCodeLine(lines) < 10);
		Dictionary<string, int> spelled = new() { [Async] = 9, [EditorEngine] = 10, [Other] = 15 };
		HashSet<string> unplaced = [Async, EditorEngine, Other];
		IReadOnlySet<string> Unplaced(int[][]? useChains) => IWYUMode.GetUnplacedForForward(lines, blocks, parents, spelled, unplaced, useChains);

		CollectionAssert.AreEquivalent(new[] { Other }, Unplaced([[8]]).ToArray());
		Assert.IsTrue(IWYUMode.IsInEveryUseBranch(lines, blocks, parents, blocks[10 - 1], [[8]]));
		Assert.IsFalse(IWYUMode.IsInEveryUseBranch(lines, blocks, parents, blocks[15 - 1], [[8]]));
		// An unconditional use is not supplied by an include under WITH_EDITOR
		Assert.AreSame(unplaced, Unplaced(null));
	}

	[TestMethod]
	public void TestTopLevelIncludeBelowAPragmaMacroSuppliesTheForwardDeclarationItsChainProvides()
	{
		// SValkyrieAssetReferencerTreeView.cpp: PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS at :34 is the first code line, so STreeView.h at :56 counts as
		// after code; it still reaches Overscroll.h, which declares EAllowOverscroll for the FArguments use at :1429, and nothing may be added for it
		string[] lines =
		[
			"#include \"Widgets/SValkyrieAssetReferencerTreeView.h\"",
			"",
			"PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS",
			"#include \"TedsOutlinerItem.h\"",
			"PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS",
			"#include \"Widgets/Views/STreeView.h\"",
			"",
			"void Construct()",
			"{",
			"	SAssignNew(ConflictListView, STreeView<FReferencerItem>);",
			"}",
		];
		const string Overscroll = "d:/p/Framework/Layout/Overscroll.h";
		IWYUInfo cpp = Info("SValkyrieAssetReferencerTreeView.cpp");
		IWYUInfo treeView = Info("STreeView.h");
		IWYUInfo outlinerItem = Info("TedsOutlinerItem.h");
		treeView.SeenTransitiveIncludes.Add(Overscroll);
		cpp.Includes.Add(new IWYUIncludeEntry { Full = outlinerItem.File, Printable = "TedsOutlinerItem.h", Resolved = outlinerItem });
		cpp.Includes.Add(new IWYUIncludeEntry { Full = treeView.File, Printable = "Widgets/Views/STreeView.h", Resolved = treeView });
		IWYUForwardEntry use = new() { Printable = "enum class EAllowOverscroll : uint8;", Present = false, UseLine = 10, Providers = [Overscroll] };
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		Assert.AreEqual(3, IWYUMode.GetFirstCodeLine(lines));
		Dictionary<string, int> spelled = new() { [outlinerItem.File] = 4, [treeView.File] = 6 };
		HashSet<string> unplaced = [outlinerItem.File, treeView.File];

		IReadOnlySet<string> unplacedForForward = IWYUMode.GetUnplacedForForwardUse(cpp, use, IWYUMode.GetUnplacedForForward(lines, blocks, parents, spelled, unplaced, use.ConditionChains),
			full => spelled.GetValueOrDefault(full));
		Assert.AreEqual(0, unplacedForForward.Count);
		Assert.IsTrue(IWYUMode.IsProvidedByKeptInclude(cpp, use, unplacedForForward));
		// Treated as after code, as before, STreeView.h supplied nothing and the cpp got the forward declaration
		Assert.IsFalse(IWYUMode.IsProvidedByKeptInclude(cpp, use, unplaced));
	}

	[TestMethod]
	public void TestIncludeAfterCodeInTheUseBranchSuppliesAForwardDeclaration()
	{
		// TurnkeySupportModule.cpp: the includes sit in the #else of a #if !UE_WITH_TURNKEY_SUPPORT whose #if holds code, so every one is below the
		// first code line; ToolMenus.h there supplies FUICommandInfo to a use in that #else, and no forward declaration may be added for it
		string[] lines =
		[
			"#include \"TurnkeySupportModule.h\"",
			"",
			"#if !UE_WITH_TURNKEY_SUPPORT",
			"class FTurnkeySupportModuleEmpty : public IModuleInterface {};",
			"IMPLEMENT_MODULE(FTurnkeySupportModuleEmpty, TurnkeySupport)",
			"#else // UE_WITH_TURNKEY_SUPPORT",
			"",
			"#include \"ToolMenus.h\"",
			"#if WITH_EDITOR",
			"#include \"LevelEditor.h\"",
			"#endif",
			"",
			"void Register(TSharedPtr<FUICommandInfo> Command);",
			"#endif",
			"#include \"Trailing.h\"",
		];
		const string Menus = "d:/p/ToolMenus.h";
		const string Level = "d:/p/LevelEditor.h";
		const string Trailing = "d:/p/Trailing.h";
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		Dictionary<string, int> spelled = new() { [Menus] = 8, [Level] = 10, [Trailing] = 15 };
		HashSet<string> unplaced = [Menus, Level, Trailing];
		Assert.IsTrue(IWYUMode.GetFirstCodeLine(lines) < 8);
		IReadOnlySet<string> Unplaced(int[][]? useChains) => IWYUMode.GetUnplacedForForward(lines, blocks, parents, spelled, unplaced, useChains);

		// The use at line 13 is in the #else (line 6): ToolMenus.h supplies it, LevelEditor.h only under WITH_EDITOR does not
		CollectionAssert.AreEquivalent(new[] { Level }, Unplaced([[6]]).ToArray());
		// An unconditional use: a top-level include supplies it wherever it is spelled, and the before-use judgment drops the one below it
		CollectionAssert.AreEquivalent(new[] { Menus, Level }, Unplaced(null).ToArray());
		CollectionAssert.AreEquivalent(new[] { Menus, Level }, Unplaced([[6], []]).ToArray());
	}

	[TestMethod]
	public void TestKeptConditionalAddInEveryUseBranchSuppliesForwardDeclarationAsWhenSpelled()
	{
		// MassDebugStateTreeProcessor.cpp: the first pass kept a seen include for a forward declaration the conditional add MassStateTreeSubsystem.h
		// supplies, and the next run, seeing that add spelled, removed it
		string[] lines =
		[
			"#include \"Processor.h\"",
			"#include \"Engine/World.h\"",
			"",
			"void Execute()",
			"{",
			"#if WITH_DEBUG",
			"	FInstanceData* Data = Subsystem->GetInstanceData();",
			"#endif",
			"#if WITH_EDITOR",
			"	Edit();",
			"#endif",
			"}",
		];
		const string Subsystem = "d:/p/Subsystem.h";
		const string Editor = "d:/p/EditorOnly.h";
		const string Dropped = "d:/p/Dropped.h";
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int firstCodeLine = IWYUMode.GetFirstCodeLine(lines);
		IWYUMode.ConditionElement[] debug = IWYUMode.GetConditionChain(lines, blocks, parents, 0, [6])!;
		IWYUMode.ConditionElement[] editor = IWYUMode.GetConditionChain(lines, blocks, parents, 0, [9])!;
		HashSet<string> unplaced = [Subsystem, Editor, Dropped];
		Dictionary<string, (IWYUMode.ConditionElement[] Chain, int OpeningLine)> keptAdds = new() { [Subsystem] = (debug, 2), [Editor] = (editor, 2) };
		IReadOnlySet<string> Unplaced(int[][]? useChains, IReadOnlyDictionary<string, (IWYUMode.ConditionElement[] Chain, int OpeningLine)>? adds) =>
			IWYUMode.GetUnplacedForForward(lines, blocks, parents, new Dictionary<string, int>(), unplaced, useChains, adds);

		CollectionAssert.AreEquivalent(new[] { Editor, Dropped }, Unplaced([[6]], keptAdds).ToArray());
		CollectionAssert.AreEquivalent(new[] { Subsystem, Dropped }, Unplaced([[9]], keptAdds).ToArray());
		Assert.AreSame(unplaced, Unplaced([[6]], null));
		Assert.AreSame(unplaced, Unplaced([[6], []], keptAdds));
		// PathTracingSpatialTemporalDenoising.cpp: an add written into a branch below the code supplies a use in that branch too; whether it is
		// written above the use is GetUnplacedForForwardUse's to judge
		CollectionAssert.AreEquivalent(new[] { Editor, Dropped },
			Unplaced([[6]], new Dictionary<string, (IWYUMode.ConditionElement[] Chain, int OpeningLine)> { [Subsystem] = (debug, firstCodeLine), [Editor] = (editor, firstCodeLine) }).ToArray());
	}

	[TestMethod]
	public void TestKeptConditionalAddSuppliesForwardDeclarationOnlyWhenWrittenAboveTheUse()
	{
		// An add written into a branch below the code is written after its group's opening line: it is above a use below that line and not above
		// one above it
		IWYUInfo denoising = Info("PathTracingSpatialTemporalDenoising.cpp");
		IWYUInfo sceneRendering = Info("SceneRendering.h");
		denoising.Includes.Add(new IWYUIncludeEntry { Full = sceneRendering.File, Printable = "SceneRendering.h", Resolved = sceneRendering });
		IWYUForwardEntry use = new() { Printable = "class FViewUniformShaderParameters;", Present = false, UseLine = 40 };
		IReadOnlySet<string> Unplaced(int openingLine) => IWYUMode.GetUnplacedForForwardUse(denoising, use, new HashSet<string>(), full => full == sceneRendering.File ? openingLine : 0);

		Assert.AreEqual(0, Unplaced(30).Count);
		CollectionAssert.AreEquivalent(new[] { sceneRendering.File }, Unplaced(41).ToArray());
		CollectionAssert.AreEquivalent(new[] { sceneRendering.File }, Unplaced(0).ToArray());
	}

	[TestMethod]
	public void TestRequiredAddSuppliesAForwardUseAboveItsRequiredLineWhenWrittenAboveTheUse()
	{
		// SkinningRayTracingBudgetTests.cpp: SkinningCacheAlgorithms.h is required above :18 and written below SkinningCache.h at :9, so it is above
		// the namespace use at :13 and the next run, seeing it spelled there, keeps no carrier for that use
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"CoreTypes.h\"",
			"",
			"#if WITH_DEV_AUTOMATION_TESTS",
			"",
			"#include \"Misc/AutomationTest.h\"",
			"#include \"SceneManagement.h\"",
			"#include \"Skinning/SkinningCache.h\"",
			"",
			"namespace UE::SkinningRayTracingBudgetTests",
			"{",
			"	using namespace UE::SkinningCache;",
			"",
			"	static const TArray<uint64> Costs = { 400, 200, 100 };",
			"",
			"	static Budget::FRayTracingSlotCandidate MakeCandidate();",
			"	static Budget::FRayTracingSlotCandidate Admit();",
			"}",
			"",
			"#endif",
		];
		IWYUInfo tests = Info("Renderer/Private/Tests/SkinningRayTracingBudgetTests.cpp");
		IWYUInfo algorithms = Info("Renderer/Public/Skinning/SkinningCacheAlgorithms.h");
		tests.Includes.Add(new IWYUIncludeEntry { Full = algorithms.File, Printable = "Skinning/SkinningCacheAlgorithms.h", Resolved = algorithms, RequiredBeforeLine = 18 });
		IWYUForwardEntry use = new() { Printable = "namespace UE { namespace SkinningCache { } }", Present = false, UseLine = 13 };
		bool IsBeforeUse(int writtenAboveLine) => IWYUMode.IsBeforeForwardUse(tests, use, algorithms.File, full => full == algorithms.File ? writtenAboveLine : 0);

		Assert.IsFalse(IsBeforeUse(18));
		Assert.AreEqual(10, IWYUMode.GetRequiredAddWrittenAboveLine(lines, 18, 0));
		Assert.IsTrue(IsBeforeUse(IWYUMode.GetRequiredAddWrittenAboveLine(lines, 18, 0)));

		// An add the writer floors below the use is written after it
		Assert.AreEqual(15, IWYUMode.GetRequiredAddWrittenAboveLine(lines, 18, 14));
		Assert.IsFalse(IsBeforeUse(IWYUMode.GetRequiredAddWrittenAboveLine(lines, 18, 14)));
	}

	[TestMethod]
	public void TestKeptConditionalAddIsJudgedAtItsOpeningLineNotItsRequiredLine()
	{
		// SkinningRayTracingBudgetTests.cpp: SkinningCacheAlgorithms.h, required above :18, goes into the WITH_DEV_AUTOMATION_TESTS branch after
		// SkinningCache.h at :9; written at :10 it supplies the namespace use at :13, as the next run sees it spelled there
		IWYUInfo tests = Info("SkinningRayTracingBudgetTests.cpp");
		IWYUInfo algorithms = Info("SkinningCacheAlgorithms.h");
		tests.Includes.Add(new IWYUIncludeEntry { Full = algorithms.File, Printable = "Skinning/SkinningCacheAlgorithms.h", Resolved = algorithms, RequiredBeforeLine = 18 });
		IWYUForwardEntry use = new() { Printable = "namespace UE { namespace SkinningCache { } }", Present = false, UseLine = 13 };
		Dictionary<string, int> spelled = new() { ["d:/p/SkinningCache.h"] = 9 };
		Dictionary<string, (IWYUMode.ConditionElement[] Chain, int OpeningLine)> keptConditionalAdds = new() { [algorithms.File] = ([], 10) };
		int WrittenLineOf(string full) => IWYUMode.GetKeptIncludeWrittenLine(full, spelled, keptConditionalAdds, _ => 18);

		Assert.AreEqual(10, WrittenLineOf(algorithms.File));
		Assert.IsTrue(IWYUMode.IsBeforeForwardUse(tests, use, algorithms.File, WrittenLineOf));
		Assert.AreEqual(9, WrittenLineOf("d:/p/SkinningCache.h"));
		Assert.AreEqual(18, IWYUMode.GetKeptIncludeWrittenLine(algorithms.File, spelled, null, _ => 18));
		Assert.IsFalse(IWYUMode.IsBeforeForwardUse(tests, use, algorithms.File, full => IWYUMode.GetKeptIncludeWrittenLine(full, spelled, null, _ => 18)));
	}

	[TestMethod]
	public void TestForwardDeclarationInABranchTheUseDoesNotTakeIsNotPresent()
	{
		string[] lines =
		[
			"#pragma once",
			"class UTop;",
			"#if WITH_SERVER_CODE",
			"class UServer;",
			"#if !WITH_UAC_PRIVATE",
			"enum class EUACCommandType : uint8;",
			"#endif",
			"#if WITH_EDITOR",
			"void Run(EUACCommandType Type, UServer* Server);",
			"#endif",
			"#endif",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		bool InUseBranch(int line, int[][]? useChains) => IWYUMode.IsInEveryUseBranch(lines, blocks, parents, blocks[line - 1], useChains);

		Assert.IsTrue(InUseBranch(2, null));
		Assert.IsTrue(InUseBranch(4, [[3, 8]]));
		Assert.IsFalse(InUseBranch(6, [[3, 8]]));
		Assert.IsFalse(InUseBranch(4, null));
		Assert.IsFalse(InUseBranch(4, [[3, 8], []]));
	}

	[TestMethod]
	public void TestGeneratedContentIsNeverRewritten()
	{
		Assert.AreEqual("skipped-automatically-generated", IWYUMode.GetGeneratedContentOutcome(["// This file is automatically generated", "#include \"A.h\""]));
		Assert.AreEqual("skipped-auto-generated-content", IWYUMode.GetGeneratedContentOutcome(["#pragma once", "// AUTO GENERATED CONTENT, DO NOT MODIFY", "#include \"A.h\""]));
		Assert.IsNull(IWYUMode.GetGeneratedContentOutcome(["#pragma once", "#include \"A.h\""]));
	}

	[TestMethod]
	public void TestConditionalBlocksSkipTheIncludeGuard()
	{
		string[] traces =
		[
			"#pragma once",
			"#include \"Athena/AI/FortPlayerBotUtils.h\"",
			"#if WITH_EDITOR",
			"#include \"AITraceManager.h\"",
			"#else",
			"#include \"Other.h\"",
			"#endif",
			"class UObject;",
		];
		CollectionAssert.AreEqual(new[] { 0, 0, 1, 1, 2, 2, 0, 0 }, IWYUMode.GetConditionalBlocks(traces));

		string[] guarded = ["// c", "#ifndef FOO_H", "#define FOO_H", "#include \"A.h\"", "#ifdef BAR", "#include \"B.h\"", "#endif", "#endif"];
		CollectionAssert.AreEqual(new[] { 0, 0, 0, 0, 1, 1, 0, 0 }, IWYUMode.GetConditionalBlocks(guarded));

		string[] notGuard = ["#ifndef UE_BUILD_SHIPPING", "#include \"A.h\"", "#endif", "#include \"B.h\""];
		CollectionAssert.AreEqual(new[] { 0, 1, 0, 0 }, IWYUMode.GetConditionalBlocks(notGuard));
	}

	private static string[] RemoveIncludeLines(string[] lines, params string[] removedLines)
	{
		bool[] removed = [.. lines.Select(line => removedLines.Contains(line))];
		bool[] emptied = IWYUMode.GetEmptiedConditionalLines(lines, IWYUMode.MaskBlockCommentLines(lines), removed, null);
		return [.. lines.Where((line, index) => !removed[index] && !emptied[index])];
	}

	[TestMethod]
	public void TestRewriteKeepsTheFilesByteOrderMark()
	{
		string path = Path.GetTempFileName();
		try
		{
			File.WriteAllText(path, "#include \"A.h\"\n", new UTF8Encoding(true));
			IWYUMode.WriteAllLinesRetrying(path, ["#include \"B.h\""], NullLogger.Instance);
			Assert.IsTrue(IWYUMode.HasUtf8ByteOrderMark(path));
			Assert.AreEqual("#include \"B.h\"", File.ReadAllLines(path).Single());

			File.WriteAllText(path, "#include \"A.h\"\n", new UTF8Encoding(false));
			IWYUMode.WriteAllLinesRetrying(path, ["#include \"B.h\""], NullLogger.Instance);
			Assert.IsFalse(IWYUMode.HasUtf8ByteOrderMark(path));
		}
		finally
		{
			File.Delete(path);
		}
	}

	[TestMethod]
	public void TestRewriteKeepsTheFilesLineTerminatorAndMissingFinalNewline()
	{
		// CollisionPushSceneGraphEntityNode.cpp ends without a newline; the rewrite must not add one
		string path = Path.GetTempFileName();
		try
		{
			File.WriteAllText(path, "#include \"A.h\"\n\nvoid F() {}", new UTF8Encoding(false));
			IWYUMode.WriteAllLinesRetrying(path, ["#include \"B.h\"", "", "void F() {}"], NullLogger.Instance);
			Assert.AreEqual("#include \"B.h\"\n\nvoid F() {}", File.ReadAllText(path));

			File.WriteAllText(path, "#include \"A.h\"\r\nvoid F() {}", new UTF8Encoding(true));
			IWYUMode.WriteAllLinesRetrying(path, ["#include \"B.h\"", "void F() {}"], NullLogger.Instance);
			Assert.IsTrue(IWYUMode.HasUtf8ByteOrderMark(path));
			Assert.AreEqual("#include \"B.h\"\r\nvoid F() {}", File.ReadAllText(path));

			File.WriteAllText(path, "#include \"A.h\"\r\nvoid F() {}\r\n", new UTF8Encoding(false));
			IWYUMode.WriteAllLinesRetrying(path, ["#include \"B.h\"", "void F() {}"], NullLogger.Instance);
			Assert.AreEqual("#include \"B.h\"\r\nvoid F() {}\r\n", File.ReadAllText(path));

			File.WriteAllText(path, "#include \"A.h\"\n", new UTF8Encoding(false));
			IWYUMode.WriteAllLinesRetrying(path, ["#include \"B.h\"", "#include \"C.h\""], NullLogger.Instance);
			Assert.AreEqual("#include \"B.h\"\n#include \"C.h\"\n", File.ReadAllText(path));
		}
		finally
		{
			File.Delete(path);
		}
	}

	[TestMethod]
	public void TestEmptiedConditionalBlockIsRemovedWhole()
	{
		string[] lines = ["#include \"A.h\"", "", "#if WITH_EDITOR", "#include \"Editor.h\"", "#endif", "", "#include \"B.h\""];
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "", "#include \"B.h\"" }, RemoveIncludeLines(lines, "#include \"Editor.h\""));

		string[] adjacent = ["#include \"A.h\"", "#if WITH_EDITOR", "#include \"Editor.h\"", "", "#endif", "#include \"B.h\""];
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "#include \"B.h\"" }, RemoveIncludeLines(adjacent, "#include \"Editor.h\""));
	}

	[TestMethod]
	public void TestConditionalBlockWithAKeptBranchStays()
	{
		string[] lines = ["#if WITH_EDITOR", "#include \"Editor.h\"", "#else", "#include \"Other.h\"", "#endif"];
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR", "#else", "#include \"Other.h\"", "#endif" }, RemoveIncludeLines(lines, "#include \"Editor.h\""));

		string[] bothRemoved = ["#include \"A.h\"", "#if WITH_EDITOR", "#include \"Editor.h\"", "#elif WITH_SERVER_CODE", "#include \"Server.h\"", "#else", "", "#endif"];
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"" }, RemoveIncludeLines(bothRemoved, "#include \"Editor.h\"", "#include \"Server.h\""));

		string[] withCode = ["#if WITH_EDITOR", "#include \"Editor.h\"", "#define FOO 1", "#endif"];
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR", "#define FOO 1", "#endif" }, RemoveIncludeLines(withCode, "#include \"Editor.h\""));
	}

	[TestMethod]
	public void TestEmptiedTrailingBranchGoesWithItsDirective()
	{
		// NNEEditorOnnxTools.h: CoreMinimal.h was all its #else held
		string[] lines = ["#if defined(NNE_STANDALONE)", "#include <cstdint>", "typedef uint8_t uint8;", "#else", "#include \"CoreMinimal.h\"", "#endif", "", "enum class EStatus : uint8;"];
		CollectionAssert.AreEqual(new[] { "#if defined(NNE_STANDALONE)", "#include <cstdint>", "typedef uint8_t uint8;", "#endif", "", "enum class EStatus : uint8;" },
			RemoveIncludeLines(lines, "#include \"CoreMinimal.h\""));

		string[] chain = ["#if A", "#define X 1", "#elif B", "#include \"B.h\"", "#else", "", "#include \"C.h\"", "#endif"];
		CollectionAssert.AreEqual(new[] { "#if A", "#define X 1", "#endif" }, RemoveIncludeLines(chain, "#include \"B.h\"", "#include \"C.h\""));
		CollectionAssert.AreEqual(new[] { "#if A", "#define X 1", "#elif B", "#include \"B.h\"", "#endif" }, RemoveIncludeLines(chain, "#include \"C.h\""));

		string[] emptyInTheInput = ["#if A", "#define X 1", "#else", "#endif"];
		CollectionAssert.AreEqual(emptyInTheInput, RemoveIncludeLines(emptyInTheInput));

		string[] middle = ["#if A", "#define X 1", "#elif B", "#include \"B.h\"", "#else", "#define X 2", "#endif"];
		CollectionAssert.AreEqual(new[] { "#if A", "#define X 1", "#elif B", "#else", "#define X 2", "#endif" }, RemoveIncludeLines(middle, "#include \"B.h\""));
	}

	[TestMethod]
	public void TestEmptiedNestedConditionalBlockEmptiesItsParent()
	{
		string[] lines = ["#include \"A.h\"", "#if WITH_EDITOR", "#ifdef FOO", "#include \"Foo.h\"", "#endif", "#include \"Editor.h\"", "#endif", "#include \"B.h\""];
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "#include \"B.h\"" }, RemoveIncludeLines(lines, "#include \"Foo.h\"", "#include \"Editor.h\""));
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "#if WITH_EDITOR", "#include \"Editor.h\"", "#endif", "#include \"B.h\"" }, RemoveIncludeLines(lines, "#include \"Foo.h\""));

		string[] withEmptyInner = ["#if WITH_EDITOR", "#ifdef FOO", "#endif", "#include \"Editor.h\"", "#endif"];
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR", "#ifdef FOO", "#endif", "#endif" }, RemoveIncludeLines(withEmptyInner, "#include \"Editor.h\""));
	}

	[TestMethod]
	public void TestConditionalBlockEmptyInTheInputStays()
	{
		string[] lines = ["#include \"A.h\"", "#if WITH_EDITOR", "", "#endif", "#include \"B.h\""];
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "#if WITH_EDITOR", "", "#endif" }, RemoveIncludeLines(lines, "#include \"B.h\""));
	}

	[TestMethod]
	public void TestConditionalBlockKeepingACommentStays()
	{
		string[] lines = ["#if WITH_EDITOR", "// Editor only", "#include \"Editor.h\"", "#endif"];
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR", "// Editor only", "#endif" }, RemoveIncludeLines(lines, "#include \"Editor.h\""));

		string[] blockComment = ["#if WITH_EDITOR", "/*", "#include \"Old.h\"", "*/", "#include \"Editor.h\"", "#endif"];
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR", "/*", "#include \"Old.h\"", "*/", "#endif" }, RemoveIncludeLines(blockComment, "#include \"Editor.h\""));
	}

	[TestMethod]
	public void TestConditionalBlockHoldingAnAnchorOfAddedLinesStays()
	{
		string[] lines = ["#if WITH_EDITOR", "#include \"Editor.h\"", "#endif"];
		bool[] removed = [false, true, false];
		CollectionAssert.AreEqual(new[] { false, false, false }, IWYUMode.GetEmptiedConditionalLines(lines, lines, removed, [1]));
		CollectionAssert.AreEqual(new[] { true, true, true }, IWYUMode.GetEmptiedConditionalLines(lines, lines, removed, [2]));
	}

	[TestMethod]
	public void TestEmptiedConditionalBlockRemovalIsIdempotent()
	{
		string[] lines = ["#include \"A.h\"", "", "#if WITH_EDITOR", "#ifdef FOO", "#include \"Foo.h\"", "#endif", "#include \"Editor.h\"", "#endif", "", "#if WITH_SERVER_CODE", "#endif", "", "void Foo();"];
		string[] once = RemoveIncludeLines(lines, "#include \"Foo.h\"", "#include \"Editor.h\"");
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "", "#if WITH_SERVER_CODE", "#endif", "", "void Foo();" }, once);
		Assert.IsFalse(IWYUMode.GetEmptiedConditionalLines(once, IWYUMode.MaskBlockCommentLines(once), new bool[once.Length], null).Any(emptied => emptied));
		CollectionAssert.AreEqual(once, RemoveIncludeLines(once));
	}

	[TestMethod]
	public void TestAddedIncludeSharesTheBlockOfTheFirstIncludeBlock()
	{
		string[] gated = ["#pragma once", "#if WITH_GAMEPLAY_DEBUGGER_CORE", "#include \"A.h\"", "#include \"B.h\"", "struct FFoo {};", "#endif"];
		Dictionary<string, int> spelled = new() { ["A.h"] = 3, ["B.h"] = 4 };
		Assert.AreEqual(1, IWYUMode.GetAddedIncludeBlock(spelled, IWYUMode.GetConditionalBlocks(gated), 5));

		string[] partly = ["#pragma once", "#include \"A.h\"", "#if WITH_EDITOR", "#include \"B.h\"", "#endif", "struct FFoo {};"];
		spelled = new() { ["A.h"] = 2, ["B.h"] = 4 };
		Assert.AreEqual(0, IWYUMode.GetAddedIncludeBlock(spelled, IWYUMode.GetConditionalBlocks(partly), 6));

		Assert.AreEqual(0, IWYUMode.GetAddedIncludeBlock(new Dictionary<string, int>(), IWYUMode.GetConditionalBlocks(gated), 5));
	}

	[TestMethod]
	public void TestIncludeBlockAfterLeadingForwardDeclarationsIsAboveCode()
	{
		string[] lines = ["#pragma once", "class AFoo;", "", "#include \"A.h\"", "#include \"B.h\"", "", "struct FFoo {};"];
		int firstCodeLine = IWYUMode.GetFirstCodeLine(lines);
		Assert.AreEqual(7, firstCodeLine);
		int includeBlockCodeLine = IWYUMode.GetIncludeBlockCodeLine(lines, lines, firstCodeLine);
		Assert.AreEqual(7, includeBlockCodeLine);

		IWYUIncludeEntry excuser = new() { Full = "B.h", Printable = "B.h" };
		IWYUIncludeEntry excused = new() { Full = "C.h", Printable = "C.h" };
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(excuser, 5, excused, includeBlockCodeLine));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(excuser, 0, excused, includeBlockCodeLine));

		string[] below = ["#pragma once", "#include \"A.h\"", .. Enumerable.Repeat("int X;", 11), "#include \"B.h\""];
		Assert.AreEqual(3, IWYUMode.GetIncludeBlockCodeLine(below, below, IWYUMode.GetFirstCodeLine(below)));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(excuser, 14, excused, 3));
	}

	[TestMethod]
	public void TestIncludeBlockRunsOverAFewCodeLinesBetweenIncludes()
	{
		string[] lines = ["#include \"Module.h\"", "", "DEFINE_LOG_CATEGORY(LogFoo);", "", "#include \"A.h\"", "", "class FFoo;", "void Foo();"];
		int firstCodeLine = IWYUMode.GetFirstCodeLine(lines);
		Assert.AreEqual(3, firstCodeLine);
		int includeBlockCodeLine = IWYUMode.GetIncludeBlockCodeLine(lines, lines, firstCodeLine);
		Assert.AreEqual(8, includeBlockCodeLine);

		IWYUIncludeEntry excuser = new() { Full = "A.h", Printable = "A.h" };
		IWYUIncludeEntry excused = new() { Full = "C.h", Printable = "C.h" };
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(excuser, 5, excused, includeBlockCodeLine));

		string[] gated = ["#include \"Module.h\"", "", "#if WITH_FOO", "#include \"A.h\"", "#endif", "class FFoo;"];
		Assert.AreEqual(0, IWYUMode.GetFirstIncludeBlockLastInclude(gated));
	}

	[TestMethod]
	public void TestRequiredAddedIncludeTakesTheBlockOfItsAnchor()
	{
		string[] lines = ["#include \"Icon.h\"", "", "#if WITH_FOO", "#include \"A.h\"", "void F() {}", "#else", "#include \"B.h\"", "#endif"];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		Assert.AreNotEqual(0, blocks[3]);
		Assert.AreEqual(blocks[3], IWYUMode.GetAddedIncludeBlock(lines, blocks, parents, 5, 0));
		Assert.AreEqual(0, IWYUMode.GetAddedIncludeBlock(lines, blocks, parents, 0, 0));
	}

	[TestMethod]
	public void TestRequiredAddedIncludeAnchoredBelowTheInlinedGeneratedSourceTakesItsBlock()
	{
		// PlaysetGeneration.cpp: the add required in the WITH_EDITOR code is written above the inlined generated source, so the spelled
		// include in the first block is excused by it in this run as the next run excuses it
		string[] lines = ["#include \"Playset.h\"", "#include \"ARFilter.h\"", "", "#include UE_INLINE_GENERATED_CPP_BY_NAME(Playset)", "", "#if WITH_EDITOR", "#include \"Editor.h\"", "void F() {}", "#endif"];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		Assert.AreNotEqual(0, blocks[6]);
		Assert.AreEqual(0, IWYUMode.GetAddedIncludeBlock(lines, blocks, parents, 8, 0));
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(IWYUMode.GetAddedIncludeBlock(lines, blocks, parents, 8, 0), blocks[1], true, 0, parents));
	}

	[TestMethod]
	public void TestNeedWrittenBeforeANormalGroupAddIsRequiredAboveItsSlot()
	{
		// ItemizationTests.cpp: a need written before an add without a required line goes above the add's slot in the normal group, so the
		// include in the WITH_AUTOMATION_TESTS block below it does not excuse it in this run, as it does not once the add is spelled
		string[] lines = ["#include \"Itemization.h\"", "#include \"Alpha.h\"", "#include \"Gamma.h\"", "", "#include UE_INLINE_GENERATED_CPP_BY_NAME(Itemization)", "", "#if WITH_AUTOMATION_TESTS", "#include \"Icon.h\"", "void F() {}", "#endif"];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		Assert.AreEqual(3, IWYUMode.GetNormalGroupAddLine(lines, blocks, parents, blocks[8], true, 0, 8, "#include \"Beta.h\""));
		Assert.AreEqual(4, IWYUMode.GetNormalGroupAddLine(lines, blocks, parents, blocks[8], true, 0, 8, "#include \"Zeta.h\""));
		// An add required in the code is held above the inlined generated source, in its normal group slot
		Assert.AreEqual(3, IWYUMode.GetAddWrittenLine(lines, blocks, parents, 9, 3));
		Assert.AreEqual(3, IWYUMode.GetAddWrittenLine(lines, blocks, parents, 0, 3));
	}

	[TestMethod]
	public void TestAddBoundingANeedIsWrittenAtItsAnchorAboveAClosedBlock()
	{
		// SocketsBSD.h: an add required below a closed #if block is written after the last include enclosing its line, above the block, so it
		// bounds a need it precedes there and the include in the block does not excuse that need in this run, as it does not once the add is spelled
		string[] lines = ["#pragma once", "", "#include \"PlatformTime.h\"", "", "#include <atomic>", "", "class FInternetAddr;", "", "#if PLATFORM_HAS_BSD_SOCKETS", "",
			"#include \"Sockets.h\"", "void F();", "#endif", ""];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		Assert.AreEqual(6, IWYUMode.GetAddWrittenLine(lines, blocks, parents, 14, 0));
		Assert.AreEqual(12, IWYUMode.GetAddWrittenLine(lines, blocks, parents, 12, 0));
	}

	[TestMethod]
	public void TestAddBoundingANeedIsWrittenAtItsIncludeOrderSlot()
	{
		// D3D12PipelineState.h: an add required in the code is slotted into the include order of the group above its line, so it bounds a need it
		// precedes there and a spelled include below that slot does not excuse that need in this run, as it does not once the add is spelled
		string[] lines = ["#pragma once", "", "#include \"Async/AsyncWork.h\"", "#include \"D3D12DiskCache.h\"", "#include \"D3D12ShaderUtils.h\"", "#include \"D3D12Shaders.h\"",
			"#include \"D3D12Stats.h\"", "", "class FD3D12VertexShader;", ""];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		Assert.AreEqual(5, IWYUMode.GetAddWrittenLine(lines, blocks, parents, 10, 0, -1, "#include \"D3D12RHICommon.h\""));
		Assert.AreEqual(8, IWYUMode.GetAddWrittenLine(lines, blocks, parents, 10, 0));
	}

	[TestMethod]
	public void TestAddBoundingANeedIsSlottedPastUnwrittenPredecessors()
	{
		// D3D12PipelineState.h: D3D12RHICommon.h, added for RHIResources.h's entry state, follows RHIResources.h and WindowsSystemIncludes.h and
		// D3D12DiskCache.h; RHIResources.h is not written when it is excused and WindowsSystemIncludes.h is excused later, so the add is slotted
		// after D3D12DiskCache.h and bounds RHIResources.h above D3D12Shaders.h, as it does once the add is spelled
		string[] lines = ["#pragma once", "", "#include \"Async/AsyncWork.h\"", "#include \"D3D12DiskCache.h\"", "#include \"D3D12ShaderUtils.h\"", "#include \"D3D12Shaders.h\"",
			"#include \"D3D12Stats.h\"", "", "class FD3D12VertexShader;", ""];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		string[] predecessors = ["RHIResources.h", "Windows/WindowsSystemIncludes.h", "D3D12DiskCache.h"];
		Dictionary<string, int> spelledLines = new() { ["Async/AsyncWork.h"] = 3, ["D3D12DiskCache.h"] = 4, ["D3D12ShaderUtils.h"] = 5, ["D3D12Shaders.h"] = 6, ["D3D12Stats.h"] = 7 };
		HashSet<string> kept = [];
		HashSet<string> undecided = ["RHIResources.h", "Windows/WindowsSystemIncludes.h", "D3D12DiskCache.h"];
		// The undecided WindowsSystemIncludes.h is assumed kept, so the needs are decided again once it is not
		HashSet<string>? assumedKept = null;
		Assert.AreEqual(Int32.MaxValue, IWYUMode.GetPredecessorSlotFloor(predecessors, spelledLines, "RHIResources.h", kept, undecided, null, ref assumedKept));
		CollectionAssert.AreEquivalent(new[] { "Windows/WindowsSystemIncludes.h" }, assumedKept?.ToArray());
		HashSet<string>? notKept = null;
		Assert.IsTrue(IWYUMode.AddBeforesNotKept(assumedKept, kept, ref notKept));
		assumedKept = null;
		int predecessorFloor = IWYUMode.GetPredecessorSlotFloor(predecessors, spelledLines, "RHIResources.h", kept, undecided, notKept, ref assumedKept);
		Assert.AreEqual(3, predecessorFloor);
		Assert.IsNull(assumedKept);
		Assert.AreEqual(5, IWYUMode.GetAddWrittenLine(lines, blocks, parents, 10, 0, -1, "#include \"D3D12RHICommon.h\"", false, predecessorFloor));
		// A kept add before it leaves it unslotted, below D3D12Shaders.h
		kept.Add("Windows/WindowsSystemIncludes.h");
		predecessorFloor = IWYUMode.GetPredecessorSlotFloor(predecessors, spelledLines, "RHIResources.h", kept, undecided, notKept, ref assumedKept);
		Assert.AreEqual(Int32.MaxValue, predecessorFloor);
		Assert.AreEqual(8, IWYUMode.GetAddWrittenLine(lines, blocks, parents, 10, 0, -1, "#include \"D3D12RHICommon.h\"", false, predecessorFloor));
	}

	[TestMethod]
	public void TestAddBoundingANeedStaysAboveTheUnspelledNeedsItPrecedes()
	{
		// D3D12Texture.h: an add required in the code that precedes an unspelled need a spelled include at line 8 enters is written above that
		// include, so it bounds a need it precedes there and a spelled include at line 9 does not excuse that need in this run
		IWYUIncludeEntry add = new() { Full = "D3D12RHICommon.h", Printable = "D3D12RHICommon.h", RequiredBeforeLine = 30, Before = ["d3d12.h"] };
		Dictionary<string, int> spelled = new() { ["D3D12Util.h"] = 8, ["D3D12Resources.h"] = 9 };
		string? EntererOf(string need) => need == "d3d12.h" ? "D3D12Util.h" : null;
		int EntererLineOf(string need) => need == "d3d12.h" ? 8 : 0;
		Assert.AreEqual(8, IWYUMode.GetBoundingAddRequiredBeforeLine(add, null, spelled, null, null, EntererOf, EntererLineOf, 0));
		Assert.AreEqual(5, IWYUMode.GetBoundingAddRequiredBeforeLine(add, null, spelled, null, null, EntererOf, EntererLineOf, 5));
	}

	[TestMethod]
	public void TestNeedPlacedAboveAnUndecidedAddThatIsNotKeptIsDecidedAgain()
	{
		// CoronadoToolsEditorModule.cpp: MovieSceneChannelData.h was held above MovieSceneChannelTraits.h while that add was undecided, which a
		// spelled include then excused; the rerun on the written file sees no such add, so the needs are decided again without it
		HashSet<string>? notKept = null;
		Assert.IsFalse(IWYUMode.AddBeforesNotKept(null, new HashSet<string>(), ref notKept));
		Assert.IsFalse(IWYUMode.AddBeforesNotKept(new HashSet<string> { "Result.h" }, new HashSet<string> { "Result.h" }, ref notKept));
		Assert.IsNull(notKept);
		Assert.IsTrue(IWYUMode.AddBeforesNotKept(new HashSet<string> { "Result.h", "MovieSceneChannelTraits.h" }, new HashSet<string> { "Result.h" }, ref notKept));
		CollectionAssert.AreEqual(new[] { "MovieSceneChannelTraits.h" }, notKept!.ToArray());
		Assert.IsFalse(IWYUMode.AddBeforesNotKept(new HashSet<string> { "MovieSceneChannelTraits.h" }, new HashSet<string>(), ref notKept));
	}

	[TestMethod]
	public void TestForwardDeclarationsNeverSplitADeclarationHeadFromItsBrace()
	{
		List<string> lines = ["#pragma once", "#include \"Internationalization/Text.h\"", "namespace PreloadText", "{", "}"];
		IWYUMode.InsertForwardDeclarations(lines, 1, -1, ["class FError;"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "#include \"Internationalization/Text.h\"", "", "class FError;", "", "namespace PreloadText", "{", "}" }, lines);

		lines = ["#pragma once", "#include \"Internationalization/Text.h\"", "", "namespace PreloadText", "{", "}"];
		IWYUMode.InsertForwardDeclarations(lines, 1, -1, ["class FError;"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "#include \"Internationalization/Text.h\"", "", "class FError;", "", "namespace PreloadText", "{", "}" }, lines);
	}

	// ProxyLODThreadedWrappers.h: the last include sits in THIRD_PARTY_INCLUDES_START/END, so the forward declarations go below its END
	[TestMethod]
	public void TestForwardDeclarationsGoBelowTheWrapperRegionHoldingTheLastInclude()
	{
		List<string> lines = ["#pragma once", "#include \"CoreMinimal.h\"", "THIRD_PARTY_INCLUDES_START", "PRAGMA_DISABLE_DEPRECATION_WARNINGS", "#include <tbb/task_group.h>",
			"PRAGMA_ENABLE_DEPRECATION_WARNINGS", "THIRD_PARTY_INCLUDES_END", "", "namespace ProxyLOD", "{", "}"];
		IWYUMode.InsertForwardDeclarations(lines, 4, -1, ["class FMeshDescription;"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "#include \"CoreMinimal.h\"", "THIRD_PARTY_INCLUDES_START", "PRAGMA_DISABLE_DEPRECATION_WARNINGS", "#include <tbb/task_group.h>",
			"PRAGMA_ENABLE_DEPRECATION_WARNINGS", "THIRD_PARTY_INCLUDES_END", "", "class FMeshDescription;", "", "namespace ProxyLOD", "{", "}" }, lines);

		lines = ["#include \"A.h\"", "#include \"Windows/AllowWindowsPlatformTypes.h\"", "#include <windows.h>", "#include \"Windows/HideWindowsPlatformTypes.h\"", "void F();"];
		IWYUMode.InsertForwardDeclarations(lines, 2, -1, ["class FB;"]);
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "#include \"Windows/AllowWindowsPlatformTypes.h\"", "#include <windows.h>", "#include \"Windows/HideWindowsPlatformTypes.h\"", "", "class FB;", "", "void F();" }, lines);

		// A region closing after code holds the use too, so the declarations stay right below the include
		lines = ["PRAGMA_DISABLE_DEPRECATION_WARNINGS", "#include \"A.h\"", "void F();", "PRAGMA_ENABLE_DEPRECATION_WARNINGS"];
		IWYUMode.InsertForwardDeclarations(lines, 1, -1, ["class FB;"]);
		CollectionAssert.AreEqual(new[] { "PRAGMA_DISABLE_DEPRECATION_WARNINGS", "#include \"A.h\"", "", "class FB;", "", "void F();", "PRAGMA_ENABLE_DEPRECATION_WARNINGS" }, lines);
	}

	[TestMethod]
	public void TestForwardDeclarationComesAfterTheForwardDeclarationOfATypeItNames()
	{
		// RigLogicLibTest rltests/joints/Helpers.h: the template's parameter type is declared by a forward declaration sorted after it
		string passthrough = "namespace rl4 { struct PassthroughAdapter; }";
		string quaternions = "namespace rl4 { template <typename TAngle, tdm::rot_seq Order> struct QuaternionsToEulerAngles; }";
		string rotSeq = "namespace tdm { enum class rot_seq : int; }";
		List<string> lines = ["#pragma once", "#include \"riglogic/riglogic/Configuration.h\"", "template<class TRotationAdapter>", "struct RotationOutputTypeSelector;"];
		IWYUMode.InsertForwardDeclarations(lines, 1, -1, new SortedSet<string>(StringComparer.Ordinal) { passthrough, quaternions, rotSeq });
		// The two-line template declaration is the run, one entry sorting by its first line, so the adds go in front of it with no blank line
		CollectionAssert.AreEqual(new[] { "#pragma once", "#include \"riglogic/riglogic/Configuration.h\"", passthrough, rotSeq, quaternions, "template<class TRotationAdapter>", "struct RotationOutputTypeSelector;" }, lines);

		(string[]? declared, List<string[]> named) = IWYUMode.ParseForwardDeclaration(quaternions);
		CollectionAssert.AreEqual(new[] { "rl4", "QuaternionsToEulerAngles" }, declared!);
		Assert.IsTrue(named.Exists(name => name.SequenceEqual(["tdm", "rot_seq"])));
		CollectionAssert.AreEqual(new[] { "tdm", "rot_seq" }, IWYUMode.ParseForwardDeclaration(rotSeq).Declared!);

		// A class named by a template default moves too, and the given order breaks ties
		string allocator = "namespace UE::Core { class FDefaultAllocator; }";
		string array = "namespace UE { template <typename T, typename Allocator = Core::FDefaultAllocator> class TArray; }";
		CollectionAssert.AreEqual(new[] { "class FError;", allocator, array }, IWYUMode.OrderForwardDeclarationsByUse(["class FError;", array, allocator]));
		CollectionAssert.AreEqual(new[] { "UE", "TArray" }, IWYUMode.ParseForwardDeclaration(array).Declared!);

		// Without a use the order is unchanged
		string[] unrelated = ["namespace tdm { struct FQuat; }", "class FError;", "enum class EMode : uint8;", "namespace UE::Net { class FNetRefHandle; }", "template <typename T> class TFoo;", "EOS_ENUM_FORWARD_DECL(EOS_EApplicationStatus);"];
		CollectionAssert.AreEqual(unrelated, IWYUMode.OrderForwardDeclarationsByUse(unrelated));
	}

	[TestMethod]
	public void TestForwardDeclarationJoinsTheExistingRunWithoutReSortingIt()
	{
		// OptimusEditor.h: the run is not sorted; the add goes in front of the first line sorting after it, here none, so at its end, and no
		// blank line is added
		string[] head = ["// Copyright Epic Games, Inc. All Rights Reserved.", "", "#pragma once", "", "#include \"IOptimusEditor.h\"", "", "#include \"Misc/NotifyHook.h\"", "", ""];
		string[] run = ["class IEditableSkeleton;", "class FUICommandList;", "class USkeletalMesh;", "enum class EOptimusGlobalNotifyType;", "struct FGraphAppearanceInfo;",
			"struct FOptimusCompilerDiagnostic;", "enum class EOptimusGraphNotifyType;", "class FSlateRect;"];
		string[] tail = ["", "", "class FOptimusEditor :", "\tpublic IOptimusEditor", "{", "};"];
		List<string> lines = [.. head, .. run, .. tail];
		IWYUMode.InsertForwardDeclarations(lines, 6, -1, ["struct FPropertyAndParent;"]);
		string[] expected = [.. head, .. run, "struct FPropertyAndParent;", .. tail];
		CollectionAssert.AreEqual(expected, lines);

		// MovieSceneTransformTrail.h: the largest run, not the namespace one-liner or the single line above it, and in front of the first line
		// sorting after the add
		lines =
		[
			"#pragma once", "", "#include \"Components/SceneComponent.h\"", "#include \"Trail.h\"", "",
			"namespace UE { namespace SequencerAnimTools { class FMotionTraiMovieScenelKeyTool; } }", "",
			"class IMovieScenePlayer;", "",
			"class ISequencer;", "class UMovieScene3DTransformTrack;", "class UMovieScene3DTransformSection;", "class UMovieSceneTrack;", "class USceneComponent;", "",
			"namespace UE", "{", "}",
		];
		IWYUMode.InsertForwardDeclarations(lines, 3, -1, ["class UMovieSceneSignedObject;"]);
		CollectionAssert.AreEqual(new[]
		{
			"#pragma once", "", "#include \"Components/SceneComponent.h\"", "#include \"Trail.h\"", "",
			"namespace UE { namespace SequencerAnimTools { class FMotionTraiMovieScenelKeyTool; } }", "",
			"class IMovieScenePlayer;", "",
			"class ISequencer;", "class UMovieScene3DTransformTrack;", "class UMovieScene3DTransformSection;", "class UMovieSceneSignedObject;", "class UMovieSceneTrack;", "class USceneComponent;", "",
			"namespace UE", "{", "}",
		}, lines);
	}

	[TestMethod]
	public void TestForwardDeclarationJoinsTheRunAboveCodeInAConditionalBlock()
	{
		// AnimCompositeBase.h: the first code sits in #if WITH_EDITOR, and the file scope run above it holds that block, so the add joins the run
		// instead of forming its own block above it
		string[] head = ["#pragma once", "", "#include \"Animation/AnimSequenceBase.h\"", "#include \"AnimCompositeBase.generated.h\"", ""];
		string[] run = ["class UAnimCompositeBase;", "class UAnimSequence;", "struct FCompactPose;"];
		string[] tail = ["", "#if WITH_EDITOR", "namespace UE { namespace Anim", "{", "\textern TAutoConsoleVariable<bool> CVarOutputMontageFrameRateWarning;", "}}", "#endif // WITH_EDITOR", "",
			"USTRUCT()", "struct FRootMotionExtractionStep {};"];
		List<string> lines = [.. head, .. run, .. tail];
		IWYUMode.InsertForwardDeclarations(lines, 3, -1, ["template <class T> class TAutoConsoleVariable;"]);
		string[] expected = [.. head, .. run, "template <class T> class TAutoConsoleVariable;", .. tail];
		CollectionAssert.AreEqual(expected, lines);

		// UnrealImGui.h: of the equal one-line runs above the namespace whose code sits in #if WITH_EDITOR, the add joins the first with a line
		// sorting after it, in front of that line; one sorting after every line joins the largest run at its end
		head = ["#pragma once", "", "#include \"imgui.h\"", "", "#if WITH_EDITOR", "#include \"Delegates/Delegate.h\"", "#endif", ""];
		tail = ["", "namespace UEImGui", "{", "#if WITH_EDITOR", "\tIMGUI_API void UnregisterEditorImGuiMenu(FUtf8StringView WindowName);", "#endif // WITH_EDITOR",
			"\tIMGUI_API bool DrawWindow(FUtf8StringView WindowName, TFunction<void()> DrawFunc);", "}"];
		lines = [.. head, "class FWorkspaceItem;", "", "enum class EImGuiFont : uint8;", .. tail];
		IWYUMode.InsertForwardDeclarations(lines, 5, -1, ["class FText;", "template <typename FuncType> class TFunction;"]);
		expected = [.. head, "class FText;", "class FWorkspaceItem;", "template <typename FuncType> class TFunction;", "", "enum class EImGuiFont : uint8;", .. tail];
		CollectionAssert.AreEqual(expected, lines);

		// Code outside the block of a run never takes it: the run sits in #if WITH_EDITOR, the code below its #endif
		lines = ["#pragma once", "#include \"A.h\"", "#if WITH_EDITOR", "class FEditorOnly;", "#endif", "class FUser {};"];
		IWYUMode.InsertForwardDeclarations(lines, 1, -1, ["class FB;"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "#include \"A.h\"", "", "class FB;", "", "#if WITH_EDITOR", "class FEditorOnly;", "#endif", "class FUser {};" }, lines);
	}

	[TestMethod]
	public void TestForwardDeclarationJoinsTheRunAboveAConditionalBlockOfForwardDeclarations()
	{
		// EnvQuery.h: the anchor is the #endif of a block holding only a forward declaration; the run above that block, after the last include,
		// is still the file's run, so the add joins it instead of forming its own block below the #endif
		string[] head = ["#pragma once", "", "#include \"UObject/ObjectMacros.h\"", "#include \"Engine/DataAsset.h\"", "#include \"EnvQuery.generated.h\"", ""];
		string[] run = ["class UEdGraph;", "class UEnvQueryOption;"];
		string[] tail = ["", "#if WITH_EDITORONLY_DATA", "class UEdGraph;", "#endif // WITH_EDITORONLY_DATA", "", "UCLASS(BlueprintType, MinimalAPI)", "class UEnvQuery : public UDataAsset", "{", "};"];
		List<string> lines = [.. head, .. run, .. tail];
		IWYUMode.InsertForwardDeclarations(lines, head.Length + run.Length + 3, -1, ["struct FAIDynamicParam;"]);
		string[] expected = [.. head, .. run, "struct FAIDynamicParam;", .. tail];
		CollectionAssert.AreEqual(expected, lines);

		// ImGuiInputHandler.h: the adds join the largest of the runs above the block, each in front of the first line sorting after it
		head = ["#pragma once", "", "#include <UObject/Object.h>", "", "#include \"ImGuiInputHandler.generated.h\"", "", "#define UE_API IMGUI_API", "", "", "class FImGuiModuleManager;",
			"class UGameViewportClient;", ""];
		tail = ["", "#if WITH_EDITOR", "class FUICommandInfo;", "#endif // WITH_EDITOR", "", "", "UCLASS()", "class UImGuiInputHandler : public UObject", "{", "};"];
		lines = [.. head, "struct FAnalogInputEvent;", "struct FCharacterEvent;", "struct FKeyEvent;", .. tail];
		IWYUMode.InsertForwardDeclarations(lines, head.Length + 3 + 3, -1, ["class FReply;", "struct FInputEvent;", "struct FPointerEvent;"]);
		expected = [.. head, "class FReply;", "struct FAnalogInputEvent;", "struct FCharacterEvent;", "struct FInputEvent;", "struct FKeyEvent;", "struct FPointerEvent;", .. tail];
		CollectionAssert.AreEqual(expected, lines);

		// TexturePagePool.h: a union declaration is a line of the run
		head = ["#pragma once", "", "#include \"VirtualTextureShared.h\"", "#include \"Containers/HashTable.h\"", ""];
		run = ["union FVirtualTextureLocalTile;", "class FVirtualTexturePhysicalSpace;", "union FVirtualTextureProducerHandle;", "class FVirtualTextureSpace;"];
		tail = ["", "class FTexturePagePool", "{", "};"];
		lines = [.. head, .. run, .. tail];
		IWYUMode.InsertForwardDeclarations(lines, 3, -1, ["enum class EVTInvalidatePriority : uint8;"]);
		expected = [.. head, "enum class EVTInvalidatePriority : uint8;", .. run, .. tail];
		CollectionAssert.AreEqual(expected, lines);
	}

	[TestMethod]
	public void TestForwardDeclarationSortsIntoARunOfOneLineNamespacesHoldingSeveralDeclarations()
	{
		// AttributeCurve.h: a one-line namespace holding two declarations is a line of the run, so the add goes in front of the first line sorting
		// after it, not into its own block above the run
		const string Add = "namespace UE { namespace Anim { template <typename InAllocator> struct TWrappedAttribute; } }";
		const string Several = "namespace UE { namespace Anim { class IAttributeBlendOperator; struct Attributes; } }";
		const string Other = "namespace UE::UAF { class FDecompressionTools; }";
		List<string> lines = ["#pragma once", "", "#include \"AttributeCurve.generated.h\"", "", Several, Other, "", "USTRUCT()", "struct FAttributeKey {};"];
		IWYUMode.InsertForwardDeclarations(lines, 2, -1, [Add]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "", "#include \"AttributeCurve.generated.h\"", "", Several, Add, Other, "", "USTRUCT()", "struct FAttributeKey {};" }, lines);

		// Its line is one entry of the run, never a template head with the line below it
		CollectionAssert.AreEqual(new[] { Several, Other }, IWYUMode.GetForwardDeclarationEntries([Several, Other], 0, 1).Select(entry => entry.Whole).ToArray());
	}

	[TestMethod]
	public void TestForwardDeclarationsSortByTheWholeLineKeywordIncluded()
	{
		// class < enum < namespace < struct < template, case breaking ties; the run's own template line is part of it
		Assert.IsTrue(IWYUMode.CompareForwardDeclarationLines("class FZ;", "enum class EA : uint8;") < 0);
		Assert.IsTrue(IWYUMode.CompareForwardDeclarationLines("enum class EZ : uint8;", "namespace UE { class FA; }") < 0);
		Assert.IsTrue(IWYUMode.CompareForwardDeclarationLines("namespace UE { class FZ; }", "struct FA;") < 0);
		Assert.IsTrue(IWYUMode.CompareForwardDeclarationLines("struct FZ;", "template <typename T> class TA;") < 0);
		Assert.IsTrue(IWYUMode.CompareForwardDeclarationLines("class Fa;", "class FB;") < 0);
		Assert.IsTrue(IWYUMode.IsForwardDeclarationRunLine("template <typename T> class TArrayView;"));
		Assert.IsTrue(IWYUMode.IsForwardDeclarationRunLine("template<typename T, int32 N = 4> struct TFixed; // sized"));
		Assert.IsTrue(IWYUMode.IsForwardDeclarationRunLine("namespace UE { template <typename T> class TPtr; }"));
		Assert.IsTrue(IWYUMode.IsForwardDeclarationRunLine("enum class EB : uint8;"));
		Assert.IsTrue(IWYUMode.IsForwardDeclarationRunLine("namespace UE::Net { enum EMode : uint32; }"));
		Assert.IsFalse(IWYUMode.IsForwardDeclarationRunLine("enum class EB : uint8 { A };"));
		Assert.IsFalse(IWYUMode.IsForwardDeclarationRunLine("template<class TRotationAdapter>"));
		Assert.IsFalse(IWYUMode.IsForwardDeclarationRunLine("template <typename T> void F(T);"));
		Assert.IsFalse(IWYUMode.IsForwardDeclarationRunLine("template <typename T> class TFoo {};"));

		string[] head = ["#pragma once", "", "#include \"CoreMinimal.h\"", ""];
		string[] tail = ["", "class FUser", "{", "};"];
		List<string> lines = [.. head, "class FB;", "enum class EB : uint8;", "namespace UE { class FB; }", "struct FB;", "template <typename T> class TB;", .. tail];
		IWYUMode.InsertForwardDeclarations(lines, 2, -1, ["template <typename T> class TA;", "struct FA;", "namespace UE { class FA; }", "enum class EA : uint8;", "class FA;", "template <typename T> class TC;"]);
		string[] expected =
		[
			.. head,
			"class FA;", "class FB;", "enum class EA : uint8;", "enum class EB : uint8;", "namespace UE { class FA; }", "namespace UE { class FB; }", "struct FA;", "struct FB;",
			"template <typename T> class TA;", "template <typename T> class TB;", "template <typename T> class TC;",
			.. tail,
		];
		CollectionAssert.AreEqual(expected, lines);

		// A template add into a run without a template line goes after struct
		lines = [.. head, "class FB;", "struct FB;", .. tail];
		IWYUMode.InsertForwardDeclarations(lines, 2, -1, ["template <typename T> class TView;"]);
		expected = [.. head, "class FB;", "struct FB;", "template <typename T> class TView;", .. tail];
		CollectionAssert.AreEqual(expected, lines);
	}

	[TestMethod]
	public void TestForwardDeclarationSortsAfterTheNamespaceDeclarationsBelowTheRun()
	{
		// DataflowEdNode.h: the namespace one-liners below the run are its entries, so a struct goes below them, and the next struct below that one
		string[] head = ["#pragma once", "", "#include \"EdGraph/EdGraphNode.h\"", ""];
		string[] tail = ["", "class UDataflowEdNode {};"];
		string dataflow = "namespace UE::Dataflow { class FGraph; class FRenderingParameters; }";
		string facades = "namespace GeometryCollection::Facades { class FRenderingFacade; }";
		string pin = "namespace UE { namespace Dataflow { struct FPin; } }";
		List<string> lines = [.. head, "class FArchive;", "class UObject;", dataflow, facades, .. tail];
		IWYUMode.InsertForwardDeclarations(lines, 2, -1, ["struct FDataflowOutput;", "struct FDataflowInput;", pin]);
		CollectionAssert.AreEqual((string[])[.. head, "class FArchive;", "class UObject;", pin, dataflow, facades, "struct FDataflowInput;", "struct FDataflowOutput;", .. tail], lines);

		// ToolSceneQueriesUtil.h: a namespace line with no member is one too
		string geometry = "namespace UE { namespace Geometry { } }";
		lines = ["#pragma once", "", "#include \"ToolContextInterfaces.h\"", "", "class UInteractiveTool;", geometry, "", "class USceneSnappingManager;", "", "bool F();"];
		IWYUMode.InsertForwardDeclarations(lines, 2, -1, ["struct FHitResult;"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "", "#include \"ToolContextInterfaces.h\"", "", "class UInteractiveTool;", geometry, "struct FHitResult;", "", "class USceneSnappingManager;", "", "bool F();" }, lines);

		// PhysicsReplication.h: in a namespace block a nested block of forward declarations is an entry, the add goes below its closing brace
		lines = ["#pragma once", "", "#include \"Chaos/PhysicsObject.h\"", "", "namespace Chaos", "{", "\tclass FRewindData;", "\tclass FPBDRigidsSolver;", "\tnamespace Private", "\t{", "\t\tclass FPBDIsland;", "\t}", "}", "", "class FPhysicsReplication {};"];
		IWYUMode.InsertForwardDeclarations(lines, 2, -1, ["namespace Chaos { struct FParticleID; }"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "", "#include \"Chaos/PhysicsObject.h\"", "", "namespace Chaos", "{", "\tclass FRewindData;", "\tclass FPBDRigidsSolver;", "\tnamespace Private", "\t{", "\t\tclass FPBDIsland;", "\t}", "\tstruct FParticleID;", "}", "", "class FPhysicsReplication {};" }, lines);

		// One sorting before the namespace line stays in front of it
		lines = [.. head, "class FArchive;", dataflow, .. tail];
		IWYUMode.InsertForwardDeclarations(lines, 2, -1, ["class FName;"]);
		CollectionAssert.AreEqual((string[])[.. head, "class FArchive;", "class FName;", dataflow, .. tail], lines);

		Assert.IsTrue(IWYUMode.IsOneLineForwardDeclarationNamespace(dataflow));
		Assert.IsTrue(IWYUMode.IsOneLineForwardDeclarationNamespace(geometry));
		Assert.IsFalse(IWYUMode.IsOneLineForwardDeclarationNamespace("namespace UE { void F(); }"));
		Assert.IsFalse(IWYUMode.IsOneLineForwardDeclarationNamespace("namespace { class FX; }"));
	}

	[TestMethod]
	public void TestTemplateParameterNameIsNoUseOfAForwardDeclaredType()
	{
		// SceneView.h: TMap's parameter Type names no ETranslucentSortPolicy::Type, so the two keep their sorted order
		string sortPolicy = "namespace ETranslucentSortPolicy { enum Type : int; }";
		string map = "namespace DynamicRenderScaling { template <typename Type> class TMap; }";
		Assert.IsFalse(IWYUMode.ParseForwardDeclaration(map).Named.Exists(name => name.SequenceEqual(["Type"])));
		CollectionAssert.AreEqual(new[] { map, sortPolicy }, IWYUMode.OrderForwardDeclarationsByUse([map, sortPolicy]));
		string[] head = ["#pragma once", "", "#include \"ShowFlags.h\"", ""];
		string[] tail = ["", "class FSceneView {};"];
		List<string> lines = [.. head, "class ISpatialUpscaler;", "struct FMinimalViewInfo;", .. tail];
		IWYUMode.InsertForwardDeclarations(lines, 2, -1, [sortPolicy, map]);
		CollectionAssert.AreEqual((string[])[.. head, "class ISpatialUpscaler;", map, sortPolicy, "struct FMinimalViewInfo;", .. tail], lines);

		// A parameter's type and default still are uses
		List<string[]> named = IWYUMode.ParseForwardDeclaration("namespace UE { template <typename T, typename Allocator = Core::FDefaultAllocator, tdm::rot_seq Order> class TArray; }").Named;
		Assert.IsTrue(named.Exists(name => name.SequenceEqual(["Core", "FDefaultAllocator"])));
		Assert.IsTrue(named.Exists(name => name.SequenceEqual(["tdm", "rot_seq"])));
		Assert.IsFalse(named.Exists(name => name.Length == 1 && name[0] is "T" or "Allocator" or "Order"));
	}

	[TestMethod]
	public void TestForwardDeclarationRunChoice()
	{
		// Without a run the declarations form their own block after the includes, with a single blank line above and below
		List<string> lines = ["#pragma once", "#include \"A.h\"", "", "class FUser", "{", "};"];
		IWYUMode.InsertForwardDeclarations(lines, 1, -1, ["struct FB;", "class FA;"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "#include \"A.h\"", "", "class FA;", "struct FB;", "", "class FUser", "{", "};" }, lines);

		// Directives and comments between the includes and the run are passed over; comments and directives end a run
		lines = ["#pragma once", "#include \"A.h\"", "", "#define UE_API A_API", "// Types", "class FC;", "// More", "class FX;", "class FY;", "", "class UE_API FUser", "{", "};"];
		IWYUMode.InsertForwardDeclarations(lines, 1, -1, ["class FZ;"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "#include \"A.h\"", "", "#define UE_API A_API", "// Types", "class FC;", "// More", "class FX;", "class FY;", "class FZ;", "", "class UE_API FUser", "{", "};" }, lines);

		// A run in a conditional block the code is not in is not joined
		lines = ["#pragma once", "#include \"A.h\"", "", "#if WITH_EDITOR", "class FEditorOnly;", "class FEditorOnly2;", "#endif", "", "class FUser", "{", "};"];
		IWYUMode.InsertForwardDeclarations(lines, 1, -1, ["class FA;"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "#include \"A.h\"", "", "class FA;", "", "#if WITH_EDITOR", "class FEditorOnly;", "class FEditorOnly2;", "#endif", "", "class FUser", "{", "};" }, lines);

		// A declaration naming a type another line of the run declares stays below that line
		lines = ["#pragma once", "#include \"A.h\"", "", "namespace UE { class FA; }", "namespace tdm { enum class rot_seq : int; }", "", "void F();"];
		IWYUMode.InsertForwardDeclarations(lines, 1, -1, ["namespace rl4 { template <typename TAngle, tdm::rot_seq Order> struct QuaternionsToEulerAngles; }"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "#include \"A.h\"", "", "namespace UE { class FA; }", "namespace tdm { enum class rot_seq : int; }",
			"namespace rl4 { template <typename TAngle, tdm::rot_seq Order> struct QuaternionsToEulerAngles; }", "", "void F();" }, lines);
	}

	[TestMethod]
	public void TestForwardDeclarationJoinsTheRunInsideTheMatchingNamespaceBlock()
	{
		Assert.AreEqual(("UE::Net", "class FX;"), IWYUMode.SplitNamespacedForwardDeclaration("namespace UE::Net { class FX; }"));
		Assert.AreEqual(("UE::Net", "template <typename T> class TX;"), IWYUMode.SplitNamespacedForwardDeclaration("namespace UE { namespace Net { template <typename T> class TX; } }"));
		Assert.IsNull(IWYUMode.SplitNamespacedForwardDeclaration("class FX;"));
		Assert.IsNull(IWYUMode.SplitNamespacedForwardDeclaration("namespace UE { namespace Geometry { } }"));

		// Without its namespaces, sorted into the block's run with the run's indent; no top-level block, no blank line. Both spellings of the path match.
		string[] head = ["#pragma once", "", "#include \"CoreMinimal.h\"", "", "class FA;", ""];
		string[] tail = ["", "class FUser", "{", "};"];
		List<string> lines = [.. head, "namespace UE::Net", "{", "\tclass FNetA;", "\tclass FNetC;", "}", .. tail];
		IWYUMode.InsertForwardDeclarations(lines, 2, -1, ["namespace UE::Net { class FNetB; }", "namespace UE { namespace Net { class FNetD; } }"]);
		string[] expected = [.. head, "namespace UE::Net", "{", "\tclass FNetA;", "\tclass FNetB;", "\tclass FNetC;", "\tclass FNetD;", "}", .. tail];
		CollectionAssert.AreEqual(expected, lines);

		// Nested blocks and a brace on the opening line; a namespace without a block of its own joins the file-scope run
		lines = [.. head, "namespace UE {", "namespace Net", "{", "class FNetC;", "} // namespace Net", "} // namespace UE", .. tail];
		IWYUMode.InsertForwardDeclarations(lines, 2, -1, ["namespace UE::Net { class FNetB; }", "namespace Other { class FB; }"]);
		expected = ["#pragma once", "", "#include \"CoreMinimal.h\"", "", "class FA;", "namespace Other { class FB; }", "",
			"namespace UE {", "namespace Net", "{", "class FNetB;", "class FNetC;", "} // namespace Net", "} // namespace UE", .. tail];
		CollectionAssert.AreEqual(expected, lines);

		// A block of another path is not joined, and a file-scope run below a block of declarations is still found
		lines = ["#pragma once", "#include \"A.h\"", "", "namespace UE::Core", "{", "\tclass FCoreA;", "}", "", "class FA;", "class FC;", .. tail];
		IWYUMode.InsertForwardDeclarations(lines, 1, -1, ["namespace UE::Net { class FNetB; }", "class FB;"]);
		expected = ["#pragma once", "#include \"A.h\"", "", "namespace UE::Core", "{", "\tclass FCoreA;", "}", "", "class FA;", "class FB;", "class FC;", "namespace UE::Net { class FNetB; }", .. tail];
		CollectionAssert.AreEqual(expected, lines);

		List<(int Start, int End, string Path)> runs = IWYUMode.GetForwardDeclarationRuns(lines, IWYUMode.GetConditionalBlocks(lines), 1, out int codeBlock);
		CollectionAssert.AreEqual(new[] { (5, 5, "UE::Core"), (8, 11, "") }, runs);
		Assert.AreEqual(0, codeBlock);
	}

	[TestMethod]
	public void TestTemplateDeclarationOnTwoLinesIsOneRunEntry()
	{
		// The template line and its class line are one entry sorting by the template line; nothing goes between them
		string[] head = ["#pragma once", "#include \"A.h\"", ""];
		string[] tail = ["", "void F();"];
		List<string> lines = [.. head, "class FA;", "template<typename T>", "class TB;", .. tail];
		List<(int Start, string First, string Whole)> entries = IWYUMode.GetForwardDeclarationEntries(lines, 3, 5);
		CollectionAssert.AreEqual(new[] { (3, "class FA;", "class FA;"), (4, "template<typename T>", "template<typename T> class TB;") }, entries);
		CollectionAssert.AreEqual(new[] { (3, 5, "") }, IWYUMode.GetForwardDeclarationRuns(lines, IWYUMode.GetConditionalBlocks(lines), 1, out _));

		IWYUMode.InsertForwardDeclarations(lines, 1, -1, ["struct FC;", "class FB;", "template<typename T> class TZ;"]);
		string[] expected = [.. head, "class FA;", "class FB;", "struct FC;", "template<typename T>", "class TB;", "template<typename T> class TZ;", .. tail];
		CollectionAssert.AreEqual(expected, lines);

		// A template line above anything but a lone class or struct line is code, so no run is there
		lines = [.. head, "template<typename T>", "void G(T);", .. tail];
		IWYUMode.InsertForwardDeclarations(lines, 1, -1, ["class FB;"]);
		expected = [.. head, "class FB;", "", "template<typename T>", "void G(T);", .. tail];
		CollectionAssert.AreEqual(expected, lines);
	}

	[TestMethod]
	public void TestRemovedIncludeNeverLeavesADoubleBlankLine()
	{
		// The writer's rule: a blank line is not written below a blank one unless the file had them together
		static List<string> Write(string[] existing, params int[] removed)
		{
			List<string> written = [];
			for (int index = 0; index < existing.Length; ++index)
			{
				if (!removed.Contains(index) && !IWYUMode.IsBlankLineDoubledByRemoval(existing, index, written))
				{
					written.Add(existing[index]);
				}
			}
			return written;
		}
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "", "void F();" }, Write(["#include \"A.h\"", "", "#include \"B.h\"", "", "void F();"], 2));
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "", "void F();" }, Write(["#include \"A.h\"", "", "#include \"B.h\"", "#include \"C.h\"", "", "void F();"], 2, 3));
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "", "void F();" }, Write(["#include \"A.h\"", "#include \"B.h\"", "", "void F();"], 1));
		// A double blank line the file has stays
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "", "", "void F();" }, Write(["#include \"A.h\"", "", "", "#include \"B.h\"", "void F();"], 3));
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "", "", "void F();" }, Write(["#include \"A.h\"", "", "", "void F();"]));
	}

	[TestMethod]
	public void TestSourceFileAddsTheProviderIncludeInPlaceOfAForwardDeclaration()
	{
		// SAnimMontageSectionsPanel.cpp: class STrack; has one provider, Persona/Private/STrack.h
		IWYUInfo cpp = Info("Persona/Private/SAnimMontageSectionsPanel.cpp");
		Dictionary<string, string> spellings = new()
		{
			["d:/p/Persona/Private/STrack.h"] = "STrack.h",
			["d:/p/GeometryCore/Public/BoxTypes.h"] = "BoxTypes.h",
			["d:/p/GeometryCore/Public/VectorTypes.h"] = "VectorTypes.h",
		};
		string? SpellingOf(string provider) => spellings.GetValueOrDefault(provider);
		IWYUForwardEntry classUse = new() { Printable = "class STrack;", Present = false, Providers = ["d:/p/Persona/Private/STrack.h"] };
		Assert.AreEqual(("d:/p/Persona/Private/STrack.h", "\"STrack.h\""), IWYUMode.GetForwardProviderInclude(cpp, classUse, SpellingOf, out string? reason));
		Assert.IsNull(reason);

		// DataflowEditorUtil.cpp: using namespace UE::Geometry; gets the first provider's include, never namespace UE { namespace Geometry { } }
		IWYUInfo dataflow = Info("DataflowEditor/Private/DataflowEditorUtil.cpp");
		IWYUForwardEntry namespaceUse = new() { Printable = "namespace UE { namespace Geometry { } }", Present = false,
			Providers = ["d:/p/GeometryCore/Public/BoxTypes.h", "d:/p/GeometryCore/Public/VectorTypes.h"], UseLine = 16 };
		Assert.AreEqual(("d:/p/GeometryCore/Public/BoxTypes.h", "\"BoxTypes.h\""), IWYUMode.GetForwardProviderInclude(dataflow, namespaceUse, SpellingOf, out reason));

		// A provider without a spelling (a source file, a file of no module) or the file itself is passed over
		IWYUForwardEntry passedOver = new() { Printable = "class STrack;", Present = false, Providers = [cpp.File, "d:/p/Other/Private/Unspelled.h", "d:/p/Persona/Private/STrack.h"] };
		Assert.AreEqual("d:/p/Persona/Private/STrack.h", IWYUMode.GetForwardProviderInclude(cpp, passedOver, SpellingOf, out _)?.Full);

		// No provider: nothing is added, with the reason the log reports
		IWYUForwardEntry noProvider = new() { Printable = "enum class EItemDropZone : int;", Present = false, Providers = [] };
		Assert.IsNull(IWYUMode.GetForwardProviderInclude(cpp, noProvider, SpellingOf, out reason));
		Assert.AreEqual("the .wio row has no includable provider", reason);

		// Every use conditional: nothing is added; one unconditional use is enough
		IWYUForwardEntry conditional = new() { Printable = "class STrack;", Present = false, Providers = ["d:/p/Persona/Private/STrack.h"], ConditionChains = [[1]] };
		Assert.IsNull(IWYUMode.GetForwardProviderInclude(cpp, conditional, SpellingOf, out reason));
		Assert.AreEqual("every use is conditional", reason);
		conditional.ConditionChains = [[1], []];
		Assert.IsNotNull(IWYUMode.GetForwardProviderInclude(cpp, conditional, SpellingOf, out _));
	}

	private sealed class CapturingLogger : ILogger
	{
		public List<(LogLevel Level, string Message)> Entries { get; } = [];
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			=> Entries.Add((logLevel, formatter(state, exception)));
	}

	[TestMethod]
	public void TestSourceFileFunctionForwardUseWithAProviderGetsTheProviderIncludeAndNoExternLine()
	{
		// PostProcessAA.cpp: extern bool IsPostProcessingWithAlphaChannelSupported(); is declared by PostProcess/PostProcessing.h
		IWYUInfo cpp = Info("Renderer/Private/PostProcess/PostProcessAA.cpp");
		IWYUForwardEntry functionUse = new() { Printable = "extern bool IsPostProcessingWithAlphaChannelSupported();", Present = false,
			Providers = ["d:/p/Renderer/Private/PostProcess/PostProcessing.h"], UseLine = 107 };
		SortedSet<string> cleanedupIncludes = ["\"PostProcess/PostProcessAA.h\""];
		Dictionary<string, string> cleanedupIncludePaths = new() { ["\"PostProcess/PostProcessAA.h\""] = "d:/p/Renderer/Private/PostProcess/PostProcessAA.h" };
		HashSet<string> keptIncludePaths = ["d:/p/Renderer/Private/PostProcess/PostProcessAA.h"];
		CapturingLogger logger = new();
		Assert.IsTrue(IWYUMode.AddForwardProviderInclude(cpp, functionUse, provider => provider == "d:/p/Renderer/Private/PostProcess/PostProcessing.h" ? "PostProcess/PostProcessing.h" : null,
			cleanedupIncludes, cleanedupIncludePaths, keptIncludePaths, logger));
		CollectionAssert.AreEqual(new[] { "\"PostProcess/PostProcessAA.h\"", "\"PostProcess/PostProcessing.h\"" }, cleanedupIncludes.ToArray());
		Assert.AreEqual("d:/p/Renderer/Private/PostProcess/PostProcessing.h", cleanedupIncludePaths["\"PostProcess/PostProcessing.h\""]);
		Assert.IsTrue(keptIncludePaths.Contains("d:/p/Renderer/Private/PostProcess/PostProcessing.h"));
		Assert.IsFalse(cleanedupIncludes.Any(include => include.Contains("extern", StringComparison.Ordinal)));
		Assert.AreEqual(0, logger.Entries.Count);
	}

	[TestMethod]
	public void TestSourceFileFunctionForwardUseWithNoProviderIsWarnedWithItsFileLineAndDeclaration()
	{
		// EditorProviderRegistration.cpp: the .wio row of extern void RegisterUnrealEdEditorProviders(); has no provider
		IWYUInfo cpp = Info("UnrealEd/Private/EditorProviderRegistration.cpp");
		IWYUForwardEntry functionUse = new() { Printable = "extern void RegisterUnrealEdEditorProviders();", Present = false, Providers = [], UseLine = 11 };
		SortedSet<string> cleanedupIncludes = ["\"EditorProviderRegistration.h\""];
		Dictionary<string, string> cleanedupIncludePaths = new() { ["\"EditorProviderRegistration.h\""] = "d:/p/UnrealEd/Private/EditorProviderRegistration.h" };
		HashSet<string> keptIncludePaths = ["d:/p/UnrealEd/Private/EditorProviderRegistration.h"];
		CapturingLogger logger = new();
		Assert.IsFalse(IWYUMode.AddForwardProviderInclude(cpp, functionUse, _ => "Unused.h", cleanedupIncludes, cleanedupIncludePaths, keptIncludePaths, logger));
		CollectionAssert.AreEqual(new[] { "\"EditorProviderRegistration.h\"" }, cleanedupIncludes.ToArray());
		Assert.AreEqual(1, logger.Entries.Count);
		Assert.AreEqual(LogLevel.Warning, logger.Entries[0].Level);
		StringAssert.Contains(logger.Entries[0].Message, "d:/p/UnrealEd/Private/EditorProviderRegistration.cpp", StringComparison.Ordinal);
		StringAssert.Contains(logger.Entries[0].Message, "line 11", StringComparison.Ordinal);
		StringAssert.Contains(logger.Entries[0].Message, "extern void RegisterUnrealEdEditorProviders();", StringComparison.Ordinal);
		StringAssert.Contains(logger.Entries[0].Message, "the .wio row has no includable provider", StringComparison.Ordinal);

		// Without a logger (a planning pass before the final one) nothing is warned, so each row is counted once
		Assert.IsFalse(IWYUMode.AddForwardProviderInclude(cpp, functionUse, _ => "Unused.h", cleanedupIncludes, cleanedupIncludePaths, keptIncludePaths, null));
	}

	[TestMethod]
	public void TestMemberlessNamespaceDeclarationIsNeverWrittenItsProviderIncludeIs()
	{
		// SSkeletonWidget.h: "using namespace EditorAnimUtils;" needs the namespace, a body-less namespace declaration is never written, the
		// provider's include is
		Assert.IsTrue(IWYUMode.IsMemberlessNamespaceDeclaration("namespace EditorAnimUtils { }"));
		Assert.IsTrue(IWYUMode.IsMemberlessNamespaceDeclaration("namespace UE { namespace Geometry { } }"));
		Assert.IsTrue(IWYUMode.IsMemberlessNamespaceDeclaration("namespace UE::Geometry {}"));
		Assert.IsFalse(IWYUMode.IsMemberlessNamespaceDeclaration("namespace AssetViewUtils { class FX; }"));
		Assert.IsFalse(IWYUMode.IsMemberlessNamespaceDeclaration("namespace { }"));
		Assert.IsFalse(IWYUMode.IsMemberlessNamespaceDeclaration("class FX;"));

		IWYUInfo header = Info("UnrealEd/Public/SSkeletonWidget.h");
		IWYUForwardEntry namespaceUse = new() { Printable = "namespace EditorAnimUtils { }", Present = false, Providers = ["d:/p/UnrealEd/Public/EditorAnimUtils.h"], UseLine = 29 };
		SortedSet<string> cleanedupIncludes = ["\"Widgets/SCompoundWidget.h\""];
		Dictionary<string, string> cleanedupIncludePaths = new() { ["\"Widgets/SCompoundWidget.h\""] = "d:/p/SlateCore/Public/Widgets/SCompoundWidget.h" };
		HashSet<string> keptIncludePaths = ["d:/p/SlateCore/Public/Widgets/SCompoundWidget.h"];
		CapturingLogger logger = new();
		Assert.IsTrue(IWYUMode.AddForwardProviderInclude(header, namespaceUse, provider => provider == "d:/p/UnrealEd/Public/EditorAnimUtils.h" ? "EditorAnimUtils.h" : null,
			cleanedupIncludes, cleanedupIncludePaths, keptIncludePaths, logger));
		CollectionAssert.AreEqual(new[] { "\"EditorAnimUtils.h\"", "\"Widgets/SCompoundWidget.h\"" }, cleanedupIncludes.ToArray());
		Assert.AreEqual(0, logger.Entries.Count);

		// Without a provider it is warned, and nothing is written for it
		namespaceUse.Providers = [];
		Assert.IsFalse(IWYUMode.AddForwardProviderInclude(header, namespaceUse, _ => null, cleanedupIncludes, cleanedupIncludePaths, keptIncludePaths, logger));
		Assert.AreEqual(1, logger.Entries.Count);
		StringAssert.Contains(logger.Entries[0].Message, "namespace EditorAnimUtils { }", StringComparison.Ordinal);
	}

	[TestMethod]
	public void TestHeaderUnderNoIncludePathOfItsModuleIsNoModuleHeader()
	{
		// SpeechGraphics declares Public, Private and the SDK's include directory; its Frameworks/SG_Com.framework/Headers/SG_Com.h, a C
		// header the build compiles only as a header unit of the module directory, has no spelling and so is never rewritten
		string source = "D:/Plugins/SpeechGraphics/Source";
		string[] includePaths = [source + "/Public", source + "\\Private", source + "/ThirdParty/SpeechGraphicsSDK/include"];
		Assert.AreEqual("SpeechGraphicsCoreFeature.h", IWYUMode.GetIncludeSpelling(source + "/Public/SpeechGraphicsCoreFeature.h", includePaths));
		Assert.AreEqual("SpeechGraphicsModule.h", IWYUMode.GetIncludeSpelling(source + "/Private/SpeechGraphicsModule.h", includePaths));
		Assert.AreEqual("SG/SG_Com.h", IWYUMode.GetIncludeSpelling(source + "/ThirdParty/SpeechGraphicsSDK/include/SG/SG_Com.h", includePaths));
		Assert.IsNull(IWYUMode.GetIncludeSpelling(source + "/Frameworks/SG_Com.framework/Headers/SG_Com.h", includePaths));
		Assert.IsNull(IWYUMode.GetIncludeSpelling(source + "/PublicExtra/Other.h", includePaths));

		// TextureGraphEngine declares its module directory itself, so 2D/Tex.h is a module header
		Assert.AreEqual("2D/Tex.h", IWYUMode.GetIncludeSpelling("D:/Plugins/TextureGraph/Source/TextureGraphEngine/2D/Tex.h", ["D:/Plugins/TextureGraph/Source/TextureGraphEngine"]));
	}

	[TestMethod]
	public void TestRewriteNeverMakesTwoBlankLinesAdjacent()
	{
		// K2_AnimationAttributeNodes.h: a file ending in a blank line gets the deprecated scope right below it, no second blank line
		List<string> lines = ["#pragma once", "", "class F {};", ""];
		int scope = IWYUMode.AppendDeprecatedIncludeScope(lines, "#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0");
		CollectionAssert.AreEqual(new[] { "#pragma once", "", "class F {};", "", "#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0", "#endif" }, lines);
		Assert.AreEqual(5, scope);
		lines = ["#pragma once", "", "class F {};"];
		IWYUMode.AppendDeprecatedIncludeScope(lines, "#if X");
		CollectionAssert.AreEqual(new[] { "#pragma once", "", "class F {};", "", "#if X", "#endif" }, lines);

		// BlueprintGraphDefinitions.h: the removed includes move into the deprecated scope in the order the file had them, never re-sorted, and a
		// line an existing scope already holds is not written twice
		lines = ["#pragma once", ""];
		IWYUMode.MoveIntoDeprecatedIncludeScope(lines, ["#include \"CoreMinimal.h\"", "#include \"GraphEditAction.h\"", "#include \"Layout/SlateRect.h\"", "#include \"EdGraphSchema_K2.h\""], "#if X");
		CollectionAssert.AreEqual(new[] { "#pragma once", "", "#if X", "#include \"CoreMinimal.h\"", "#include \"GraphEditAction.h\"", "#include \"Layout/SlateRect.h\"", "#include \"EdGraphSchema_K2.h\"", "#endif" }, lines);
		lines = ["#pragma once", "", "class F {};", "", "#if X", "#include \"B.h\"", "#endif"];
		IWYUMode.MoveIntoDeprecatedIncludeScope(lines, ["#include \"C.h\"", "#include \"B.h\"", "#include \"A.h\""], "#if X");
		CollectionAssert.AreEqual(new[] { "#pragma once", "", "class F {};", "", "#if X", "#include \"C.h\"", "#include \"A.h\"", "#include \"B.h\"", "#endif" }, lines);
		lines = ["#pragma once"];
		IWYUMode.MoveIntoDeprecatedIncludeScope(lines, [], "#if X");
		CollectionAssert.AreEqual(new[] { "#pragma once" }, lines);

		// StringTableEditor.h: the own block of forward declarations takes the single blank line below the include as its blank line above
		lines = ["#pragma once", "", "#include \"A.h\"", "", "class FUser {};"];
		IWYUMode.InsertForwardDeclarations(lines, 2, -1, ["class FB;"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "", "#include \"A.h\"", "", "class FB;", "", "class FUser {};" }, lines);

		// DocumentationSettings.h, ResavePackagesCommandlet.h: the file's pair of blank lines below the include is split, one above the block and
		// one below it, so no two blank lines stand together
		lines = ["#pragma once", "", "#include \"DocumentationSettings.generated.h\"", "", "", "USTRUCT()", "struct FDocumentationSettings {};"];
		IWYUMode.InsertForwardDeclarations(lines, 2, -1, ["struct FDocumentationRedirect;"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "", "#include \"DocumentationSettings.generated.h\"", "", "struct FDocumentationRedirect;", "", "USTRUCT()", "struct FDocumentationSettings {};" }, lines);
		lines = ["#pragma once", "", "#include \"A.h\"", "", "", "class FUser {};"];
		string[] before = [.. lines];
		IWYUMode.InsertForwardDeclarations(lines, 2, -1, ["enum ELightingBuildQuality : int;"]);
		IWYUMode.RemoveCreatedBlankLinePairs(before, lines);
		CollectionAssert.AreEqual(new[] { "#pragma once", "", "#include \"A.h\"", "", "enum ELightingBuildQuality : int;", "", "class FUser {};" }, lines);

		// SPoseWatchManager.h: a removed include leaves the blank lines around it adjacent, one of them goes; a pair the old text has stays
		string[] old = ["#pragma once", "", "#include \"A.h\"", "", "#include \"B.h\"", "", "", "class F {};"];
		List<string> written = ["#pragma once", "", "", "#include \"B.h\"", "", "", "class F {};"];
		IWYUMode.RemoveCreatedBlankLinePairs(old, written);
		CollectionAssert.AreEqual(new[] { "#pragma once", "", "#include \"B.h\"", "", "", "class F {};" }, written);

		// PhysicsAssetEditor.cpp: a whole group removed above the file's pair of blank lines joins its blank line above to them; the pair had
		// other lines around it, so one blank line stays. JsonSchemaGeneratorTests.cpp: an added group between the pair's lines splits it
		old = ["#include \"A.h\"", "", "#include \"B.h\"", "", "", "#include \"C.h\""];
		written = ["#include \"A.h\"", "", "", "#include \"C.h\""];
		IWYUMode.RemoveCreatedBlankLinePairs(old, written);
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "", "#include \"C.h\"" }, written);
		old = ["#include <type_traits>", "", "", "// Expected values."];
		written = ["#include <type_traits>", "", "#if WITH_DEV_AUTOMATION_TESTS", "#include \"Misc/AutomationTest.h\"", "#endif", "", "", "// Expected values."];
		IWYUMode.RemoveCreatedBlankLinePairs(old, written);
		CollectionAssert.AreEqual(new[] { "#include <type_traits>", "", "#if WITH_DEV_AUTOMATION_TESTS", "#include \"Misc/AutomationTest.h\"", "#endif", "", "// Expected values." }, written);
	}

	[TestMethod]
	public void TestRequiredIncludeTakesTheSlotOfTheIncludeAboveItsUse()
	{
		string[] lines =
		[
			"#pragma once",
			"#include \"CoreMinimal.h\"",
			"#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING",
			"#include \"HAL/IConsoleManager.h\"",
			"#endif",
		];
		Assert.AreEqual(1, IWYUMode.GetRequiredIncludeAnchor(lines, 3));
	}

	[TestMethod]
	public void TestRequiredAddForAUseAboveTheMatchingHeaderSlotsAboveTheUse()
	{
		// AstMatcher.cpp: CoreTypes.h is required before the macro at line 4, which is above the matching header at line 6
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"CoreMinimal.h\"",
			"PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS",
			"",
			"#include \"AstMatcher.h\"",
			"#include \"uLang/Common/Common.h\"",
			"void F();",
		];
		Assert.AreEqual(2, IWYUMode.GetRequiredAddAnchor(lines, 4, 5));
		Assert.AreEqual(5, IWYUMode.GetRequiredAddAnchor(lines, 7, 5));
		Assert.AreEqual(6, IWYUMode.GetRequiredAddAnchor(lines, 8, 5));
	}

	[TestMethod]
	public void TestRequiredAddBoundByTheMatchingHeaderGoesBelowItWhenItIsTheFirstInclude()
	{
		// ProxyLODMeshAttrTransfer.cpp: RenderMath.h is required before the matching header, which defines what RenderMath.h undefines
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"ProxyLODMeshAttrTransfer.h\"",
			"#include \"ProxyLODMeshTypes.h\"",
			"#include \"ProxyLODBarycentricUtilities.h\"",
			"",
			"void F();",
		];
		Assert.AreEqual(2, IWYUMode.GetRequiredAddAnchor(lines, 3, 2));
		Assert.AreEqual(2, IWYUMode.GetRequiredAddAnchor(lines, 4, 2));
	}

	[TestMethod]
	public void TestRequiredIncludeNeverGoesInsideAWrapperRegionClosedAboveItsUse()
	{
		string[] lines =
		[
			"#include \"D3D12NvidiaExtensions.h\"",
			"#include \"Async/ParallelFor.h\"",
			"#if NV_AFTERMATH",
			"#if PLATFORM_WINDOWS",
			"#include \"Windows/AllowWindowsPlatformTypes.h\"",
			"#endif",
			"THIRD_PARTY_INCLUDES_START",
			"#include \"GFSDK_Aftermath.h\"",
			"#include \"GFSDK_Aftermath_GpuCrashDumpDecoding.h\"",
			"THIRD_PARTY_INCLUDES_END",
			"#if PLATFORM_WINDOWS",
			"#include \"Windows/HideWindowsPlatformTypes.h\"",
			"#endif",
			"void Use();",
			"#endif",
		];
		Assert.AreEqual(1, IWYUMode.GetRequiredIncludeAnchor(lines, 14));
		// A use inside the region is required there
		Assert.AreEqual(7, IWYUMode.GetRequiredIncludeAnchor(lines, 9));
	}

	[TestMethod]
	public void TestHeaderEnteredAsCAndCppIsNotRewrittenAndNoAddGoesInsideABody()
	{
		// The compile action's language argument, the last one deciding
		Assert.AreEqual(CompileLanguages.C, IWYUMode.GetCompileLanguage(["/W4", "/TC", "/W0"]));
		Assert.AreEqual(CompileLanguages.Cpp, IWYUMode.GetCompileLanguage(["/TC", "/TP"]));
		Assert.AreEqual(CompileLanguages.Cpp, IWYUMode.GetCompileLanguage(["-x c++"]));
		Assert.AreEqual(CompileLanguages.C, IWYUMode.GetCompileLanguage(["-x c"]));
		Assert.AreEqual(CompileLanguages.None, IWYUMode.GetCompileLanguage(["/W4"]));

		// A C unit enters X.h and Y.h, a C++ header check only X.h: X.h, planned from one language's record, is not rewritten
		static void ReadC(string path, Action<WhyIncludeLibrary.WioFile> onFile, Action<WhyIncludeLibrary.WioInclude> onInclude, Action<string>? onReason, Action<WhyIncludeLibrary.WioForward> onForward, Action<string> onMissing,
			Action<string, string> onEdge, Action<WhyIncludeLibrary.WioNeed>? onNeed, Action<WhyIncludeLibrary.WioEntryUndefined>? onEntryUndefined, Action<string, int>? onRequiredBeforeBy)
		{
			onFile(new("d:/p/X.c", 0, 0, 0, 0, false));
			onEdge("d:/p/X.c", "d:/p/X.h");
			onEdge("d:/p/X.h", "d:/p/Y.h");
		}
		static void ReadCpp(string path, Action<WhyIncludeLibrary.WioFile> onFile, Action<WhyIncludeLibrary.WioInclude> onInclude, Action<string>? onReason, Action<WhyIncludeLibrary.WioForward> onForward, Action<string> onMissing,
			Action<string, string> onEdge, Action<WhyIncludeLibrary.WioNeed>? onNeed, Action<WhyIncludeLibrary.WioEntryUndefined>? onEntryUndefined, Action<string, int>? onRequiredBeforeBy)
		{
			onFile(new("d:/p/X.h", 0, 0, 0, 0, false));
			onFile(new("d:/p/X.h.cpp", 0, 0, 0, 0, false));
			onEdge("d:/p/X.h.cpp", "d:/p/X.h");
		}
		ConcurrentDictionary<string, StrongBox<int>> languages = new(StringComparer.Ordinal);
		IWYUFile.FromWio("X.c.wio", false, new(), new(), ReadC, languages, CompileLanguages.C);
		IWYUFile.FromWio("X.h.cpp.wio", false, new(), new(), ReadCpp, languages, CompileLanguages.Cpp);
		Assert.IsTrue(IWYUMode.IsEnteredInMoreThanOneLanguage(new IWYUInfo { File = "d:/p/X.h", EnteringLanguages = (CompileLanguages)languages["d:/p/X.h"].Value }));
		Assert.IsFalse(IWYUMode.IsEnteredInMoreThanOneLanguage(new IWYUInfo { File = "d:/p/Y.h", EnteringLanguages = (CompileLanguages)languages["d:/p/Y.h"].Value }));

		// A C header's text sits inside extern "C" (xxhash.h): the include above a use inside a function body is in the include scope
		string[] externC =
		[
			"#if defined(__cplusplus)",
			"extern \"C\" {",
			"#endif",
			"#include <stdlib.h>",
			"static void* Copy(void* d, const void* s, size_t n)",
			"{",
			"    return memcpy(d, s, n);",
			"}",
		];
		Assert.AreEqual(3, IWYUMode.GetRequiredIncludeAnchor(externC, 7));
		// With no include above it, the add goes after the last directive outside the body, never at the line above the use
		string[] noIncludeAbove =
		[
			"#define COPY_SIZE 16",
			"void Copy(void* d, const void* s)",
			"{",
			"    memcpy(d, s, COPY_SIZE);",
			"}",
			"#include <stdlib.h>",
		];
		Assert.AreEqual(0, IWYUMode.GetRequiredIncludeAnchor(noIncludeAbove, 4));
	}

	[TestMethod]
	public void TestRequiredIncludeSkipsIncludesInBlocksClosedBeforeItsUse()
	{
		string[] lines =
		[
			"#pragma once",
			"#include \"A.h\"",
			"#if WITH_EDITOR",
			"#include \"B.h\"",
			"#elif WITH_SERVER_CODE",
			"#include \"C.h\"",
			"#endif",
			"#if !UE_BUILD_SHIPPING",
			"#include \"D.h\"",
			"#endif",
		];
		Assert.AreEqual(1, IWYUMode.GetRequiredIncludeAnchor(lines, 8));
	}

	[TestMethod]
	public void TestRequiredIncludeStaysInTheBlockEnclosingItsUse()
	{
		string[] lines =
		[
			"#pragma once",
			"#if WITH_EDITOR",
			"#include \"A.h\"",
			"#  if !UE_BUILD_SHIPPING",
			"#include \"B.h\"",
			"#  endif",
			"#endif",
		];
		Assert.AreEqual(2, IWYUMode.GetRequiredIncludeAnchor(lines, 4));
	}

	[TestMethod]
	public void TestRequiredIncludeWithNoIncludeAboveItsUseFallsBackToPragmaOnceThenTheLineAbove()
	{
		string[] header =
		[
			"// Copyright",
			"#pragma once",
			"",
			"#if !UE_BUILD_SHIPPING",
			"#include \"A.h\"",
			"#endif",
		];
		Assert.AreEqual(1, IWYUMode.GetRequiredIncludeAnchor(header, 4));

		string[] cpp =
		[
			"// Copyright",
			"",
			"#if !UE_BUILD_SHIPPING",
			"#include \"A.h\"",
			"#endif",
		];
		Assert.AreEqual(1, IWYUMode.GetRequiredIncludeAnchor(cpp, 3));
		Assert.AreEqual(-1, IWYUMode.GetRequiredIncludeAnchor(cpp, 1));
	}

	[TestMethod]
	public void TestRequiredIncludeUsedBelowTheGeneratedHeaderGoesAboveIt()
	{
		string[] header =
		[
			"#pragma once",
			"#include \"A.h\"",
			"#include <type_traits>",
			"",
			"#include \"Foo.generated.h\"",
			"",
			"UCLASS()",
		];
		Assert.AreEqual(2, IWYUMode.GetRequiredIncludeAnchor(header, 7));

		string[] onlyGenerated =
		[
			"#pragma once",
			"",
			"#include \"Foo.generated.h\"",
			"",
			"UCLASS()",
		];
		Assert.AreEqual(0, IWYUMode.GetRequiredIncludeAnchor(onlyGenerated, 5));
	}

	[TestMethod]
	public void TestIncludeInsideBracesIsNeverAnAnchor()
	{
		string[] cpp =
		[
			"#include \"EvoMockData.h\"",
			"#include \"A.h\"",
			"const TArray<FData>& GetData()",
			"{",
			"	static const TArray<FData> Data = { // '{' \"}\"",
			"#include \"Data.generated.inl\"",
			"	};",
			"	return Data;",
			"}",
			"int32 Mask = 0x00'FF;",
		];
		CollectionAssert.AreEqual(new[] { 0, 0, 0, 0, 1, 2, 2, 1, 1, 0 }, IWYUMode.GetBraceDepths(cpp));
		Assert.AreEqual(1, IWYUMode.GetRequiredIncludeAnchor(cpp, 9));
	}

	[TestMethod]
	public void TestIncludeRequiredAboveALineIsExcusedOnlyByOnePlacedAboveIt()
	{
		IWYUIncludeEntry anywhere = new() { Printable = "HAL/IConsoleManager.h" };
		IWYUIncludeEntry requiredAt3 = new() { Printable = "Misc/AssertionMacros.h", RequiredBeforeLine = 3 };
		IWYUIncludeEntry requiredAt2 = new() { Printable = "CoreTypes.h", RequiredBeforeLine = 2 };
		IWYUIncludeEntry requiredAt5 = new() { Printable = "Misc/Build.h", RequiredBeforeLine = 5 };

		const int NoCode = int.MaxValue;
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(anywhere, 0, requiredAt3, NoCode));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(anywhere, 2, requiredAt3, NoCode));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(anywhere, 4, requiredAt3, NoCode));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(requiredAt2, 0, requiredAt3, NoCode));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(requiredAt3, 0, requiredAt3, NoCode));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(requiredAt5, 0, requiredAt3, NoCode));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(requiredAt5, 1, requiredAt3, NoCode));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(requiredAt3, 0, anywhere, NoCode));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(requiredAt2, 6, requiredAt3, NoCode));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(requiredAt2, 6, requiredAt3, 4));
	}

	[TestMethod]
	public void TestAddRequiredAtTheMatchingHeaderExcusesNothingRequiredThere()
	{
		// D3D12DescriptorCache.cpp: D3D12Device.h and D3D12CommandList.h are both required before the matching header at 6; the add Device.h is
		// written below it, so it cannot excuse CommandList.h, or the next run judges it at its spelled line and adds CommandList.h after all
		const int MatchingHeaderLine = 6;
		const int FirstCodeLine = 17;
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(6, 0, 6, FirstCodeLine, MatchingHeaderLine));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(3, 0, 6, FirstCodeLine, MatchingHeaderLine));
		Assert.IsFalse(IWYUMode.IsAddWrittenAboveRequiredLine(0, false, 6, MatchingHeaderLine));

		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(6, 0, 8, FirstCodeLine, MatchingHeaderLine));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(6, 3, 6, FirstCodeLine, MatchingHeaderLine));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(6, 0, 6, FirstCodeLine));
	}

	[TestMethod]
	public void TestExcuserKeepsTheRequiredLineOfTheIncludeItExcused()
	{
		// World.h (spelled 4, needed by 76) excuses IConsoleManager.h (needed by 10), so BuildingActor.h spelled at 27 can no longer excuse World.h
		const int FirstCodeLine = 9;
		int worldLine = IWYUMode.GetExcuserRequiredBeforeLine(76, 10);
		Assert.AreEqual(10, worldLine);
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(0, 27, 76, FirstCodeLine));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(0, 27, worldLine, FirstCodeLine));

		Assert.AreEqual(10, IWYUMode.GetExcuserRequiredBeforeLine(0, 10));
		Assert.AreEqual(10, IWYUMode.GetExcuserRequiredBeforeLine(10, 76));
		Assert.AreEqual(10, IWYUMode.GetExcuserRequiredBeforeLine(10, 0));
		Assert.AreEqual(0, IWYUMode.GetExcuserRequiredBeforeLine(0, 0));
	}

	[TestMethod]
	public void TestAddedExcuserNeededFurtherDownIsWrittenAboveTheIncludeItExcuses()
	{
		// The add needed by 77 excuses the add needed by 8 by taking line 8, so it goes after Text.h and a second run removes nothing
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"FortCompeteTournamentsFilter.h\"",
			"",
			"#include \"Containers/List.h\"",
			"#include \"Internationalization/Text.h\"",
			"",
			"static TAutoConsoleVariable<bool> CVarFilter(TEXT(\"Compete.Filter\"), true, TEXT(\"\"));",
		];
		const int FirstCodeLine = 8;
		int matchingHeaderLine = IWYUMode.GetMatchingHeaderLine(new Dictionary<string, int> { ["D:/Compete/Public/FortCompeteTournamentsFilter.h"] = 3, ["D:/Core/Public/Containers/List.h"] = 5 }, "FortCompeteTournamentsFilter.h");
		Assert.AreEqual(3, matchingHeaderLine);
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(77, 0, 8, FirstCodeLine));
		Assert.IsTrue(IWYUMode.IsAddWrittenAboveRequiredLine(0, false, 8, matchingHeaderLine));
		int excuserLine = IWYUMode.GetExcuserRequiredBeforeLine(77, 8);
		Assert.AreEqual(5, IWYUMode.GetRequiredIncludeAnchor(lines, excuserLine));

		Assert.IsFalse(IWYUMode.IsAddWrittenAboveRequiredLine(5, false, 8, matchingHeaderLine));
		Assert.IsFalse(IWYUMode.IsAddWrittenAboveRequiredLine(0, true, 8, matchingHeaderLine));
		Assert.IsFalse(IWYUMode.IsAddWrittenAboveRequiredLine(0, false, 0, matchingHeaderLine));
		Assert.IsFalse(IWYUMode.IsAddWrittenAboveRequiredLine(0, false, 3, matchingHeaderLine));
		// An add kept for its own need excuses the spelled Engine/World.h, which the next run would otherwise drop as transitively included
		Assert.IsTrue(IWYUMode.IsAddWrittenAboveRequiredLine(0, false, 8, matchingHeaderLine));
	}

	[TestMethod]
	public void TestConditionalAddExcusesFromItsAnchor()
	{
		// Both adds go to a new #if !UE_BUILD_SHIPPING group after the first include block, so the first excuses the second as once spelled
		Assert.IsTrue(IWYUMode.IsConditionalAddWrittenAboveRequiredLine(IWYUMode.AfterIncludeBlockAnchor, 20, 72, 4));
		// The add goes into the #if !UE_BUILD_SHIPPING branch after its last include at line 14, above the spelled IConsoleManager.h at 16
		Assert.IsTrue(IWYUMode.IsConditionalAddWrittenAboveRequiredLine(13, 20, 16, 3));
		Assert.IsTrue(IWYUMode.IsConditionalAddWrittenAboveRequiredLine(13, 20, 15, 3));
		Assert.IsFalse(IWYUMode.IsConditionalAddWrittenAboveRequiredLine(13, 20, 14, 3));
		Assert.IsFalse(IWYUMode.IsConditionalAddWrittenAboveRequiredLine(13, 20, 0, 3));
		Assert.IsFalse(IWYUMode.IsConditionalAddWrittenAboveRequiredLine(IWYUMode.AfterIncludeBlockAnchor, 20, 20, 4));
		// One anchored above the matching header is written after it
		Assert.IsFalse(IWYUMode.IsConditionalAddWrittenAboveRequiredLine(1, 20, 4, 4));
	}

	[TestMethod]
	public void TestConditionalAddDoesNotExcuseANeedBoundedByAnAddAtItsAnchor()
	{
		// SocketsBSD.h: the add bounding the need and the conditional add excusing it are both written after <atomic>, the conditional one in its
		// new #if block below the other, so it does not excuse the need in this run, as it does not once both are spelled
		string[] lines = ["#pragma once", "", "#include \"HAL/PlatformTime.h\"", "#include \"BSDSockets/SocketSubsystemBSDPrivate.h\"", "", "#include <atomic>", "", "class FInternetAddr;", "",
			"#if PLATFORM_HAS_BSD_SOCKETS", "", "#include \"Sockets.h\"", "void F();", "#endif", ""];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		// The add has to follow SocketSubsystemBSDPrivate.h, so it is not slotted into the group above <atomic>
		IWYUIncludeEntry wrapper = new() { Full = "Windows/WindowsHWrapper.h" };
		IWYUIncludeEntry bsd = new() { Full = "BSDSockets/SocketSubsystemBSDPrivate.h", Before = ["WinSock2.h"] };
		Dictionary<string, string> kept = new() { ["\"Windows/WindowsHWrapper.h\""] = wrapper.Full, ["\"BSDSockets/SocketSubsystemBSDPrivate.h\""] = bsd.Full };
		Dictionary<string, List<string>>? predecessors = IWYUMode.GetKeptPredecessors([wrapper, bsd], kept, include => include == wrapper ? ["WinSock2.h"] : null);
		CollectionAssert.AreEqual(new[] { "\"BSDSockets/SocketSubsystemBSDPrivate.h\"" }, predecessors?.GetValueOrDefault("\"Windows/WindowsHWrapper.h\""));
		Dictionary<string, int> spelledLines = new() { [bsd.Full] = 4 };
		HashSet<string>? assumedKept = null;
		int predecessorFloor = IWYUMode.GetPredecessorSlotFloor([bsd.Full], spelledLines, "WinSock2.h", new HashSet<string> { bsd.Full }, new HashSet<string>(), null, ref assumedKept);
		Assert.AreEqual(3, predecessorFloor);
		Assert.AreEqual(-1, IWYUMode.GetPredecessorSlotFloor([bsd.Full], spelledLines, "WinSock2.h", new HashSet<string>(), new HashSet<string>(), null, ref assumedKept));
		Assert.AreEqual(Int32.MaxValue, IWYUMode.GetPredecessorSlotFloor([wrapper.Full], spelledLines, "WinSock2.h", new HashSet<string> { wrapper.Full }, new HashSet<string>(), null, ref assumedKept));
		Assert.IsNull(assumedKept);
		Assert.AreEqual(5, IWYUMode.GetAddWrittenLine(lines, blocks, parents, 15, 0, -1, "#include \"Windows/WindowsHWrapper.h\""));
		int writtenLine = IWYUMode.GetAddWrittenLine(lines, blocks, parents, 15, 0, -1, "#include \"Windows/WindowsHWrapper.h\"", false, predecessorFloor);
		Assert.AreEqual(7, writtenLine);
		int anchor = IWYUMode.GetRequiredAddAnchor(lines, writtenLine, -1);
		Assert.AreEqual(5, anchor);
		Assert.IsTrue(IWYUMode.IsConditionalAddWrittenAboveRequiredLine(anchor, 0, writtenLine, 0));
		List<(string Add, int WrittenLine)> boundingAdds = [("Windows/WindowsHWrapper.h", writtenLine)];
		Assert.IsTrue(IWYUMode.IsBoundedAtConditionalAddAnchor(anchor, writtenLine, boundingAdds, _ => false));
		// A conditional bounding add, or one written below the anchor, leaves the excuse to the placement
		Assert.IsFalse(IWYUMode.IsBoundedAtConditionalAddAnchor(anchor, writtenLine, boundingAdds, add => add == "Windows/WindowsHWrapper.h"));
		Assert.IsFalse(IWYUMode.IsBoundedAtConditionalAddAnchor(anchor, writtenLine + 1, [("Windows/WindowsHWrapper.h", writtenLine + 1)], _ => false));
	}

	[TestMethod]
	public void TestFirstCodeLineSkipsCommentsAndDirectives()
	{
		string[] header =
		[
			"// Copyright",
			"#pragma once",
			"",
			"#include \"Base.h\"",
			"/* a block",
			"   class NotCode; */ /* more */",
			"#if WITH_TEST",
			"template<typename T> class TFoo",
			"{",
			"};",
			"#include \"Foo.inl\"",
			"#endif",
		];
		Assert.AreEqual(8, IWYUMode.GetFirstCodeLine(header));
		Assert.AreEqual(int.MaxValue, IWYUMode.GetFirstCodeLine(header[..7]));
		Assert.AreEqual(2, IWYUMode.GetFirstCodeLine(["/* x */", "/* y */ int32 Bar;"]));
		Assert.AreEqual(3, IWYUMode.GetFirstCodeLine(["#include \"A.h\"", "class FBar;", "int32 Bar;"]));
		Assert.AreEqual(int.MaxValue, IWYUMode.GetFirstCodeLine(["#include \"A.h\"", "namespace EMouseCursor { enum Type : int; }", "struct FSlateWidgetStyle;", "#if X", "#include \"B.h\"", "#endif"]));

		// EOSShared.h: a multi-line #define body is part of its directive, so the forward declarations go after the includes below it
		string[] eosShared = ["#pragma once", "#define CHECK(A) \\", "\tstruct FMsg { \\", "\t}; \\", "\tenum class EMsg { Value }", "#include \"eos_base.h\"", "void Foo();"];
		Assert.AreEqual(7, IWYUMode.GetFirstCodeLine(eosShared));
		CollectionAssert.AreEqual(new[] { 0, 0, 0, 0, 0, 0, 0 }, IWYUMode.GetBraceDepths(eosShared));
	}

	[TestMethod]
	public void TestLoneForwardDeclarations()
	{
		Assert.IsTrue(IWYUMode.IsLoneForwardDeclaration("class FBar;"));
		Assert.IsTrue(IWYUMode.IsLoneForwardDeclaration("struct F;"));
		Assert.IsTrue(IWYUMode.IsLoneForwardDeclaration("union FVirtualTextureLocalTile;"));
		Assert.IsTrue(IWYUMode.IsLoneForwardDeclaration("namespace A { class B; }"));
		Assert.IsTrue(IWYUMode.IsLoneForwardDeclaration("class FBar; // c"));
		Assert.IsFalse(IWYUMode.IsLoneForwardDeclaration("enum class E : uint8;"));
		Assert.IsFalse(IWYUMode.IsLoneForwardDeclaration("enum EObjectFlags : uint32;"));
		Assert.IsTrue(IWYUMode.IsLoneForwardDeclaration("enum class E : int;"));
		Assert.IsTrue(IWYUMode.IsLoneForwardDeclaration("enum struct E;"));
		Assert.IsTrue(IWYUMode.IsLoneForwardDeclaration("namespace EMouseCursor { enum Type : int; }"));
		Assert.IsTrue(IWYUMode.IsLoneForwardDeclaration("enum E : unsigned int;"));
		Assert.IsFalse(IWYUMode.IsLoneForwardDeclaration("enum E;"));
		Assert.IsFalse(IWYUMode.IsLoneForwardDeclaration("enum class E : uint8 { A };"));
		Assert.IsFalse(IWYUMode.IsLoneForwardDeclaration("enum E : int { A };"));
		Assert.IsFalse(IWYUMode.IsLoneForwardDeclaration("class FBar {"));
		Assert.IsFalse(IWYUMode.IsLoneForwardDeclaration("friend class X;"));
		Assert.IsFalse(IWYUMode.IsLoneForwardDeclaration("class ENGINE_API FBar;"));
	}

	[TestMethod]
	public void TestNeedStaysAboveTheSpelledNeedsItPrecedes()
	{
		Dictionary<string, int> spelled = new() { ["/B.h"] = 5, ["/C.h"] = 3, ["/X.h"] = 7 };
		IWYUIncludeEntry need = new() { Full = "/X.h", Before = ["/B.h", "/D.h"] };
		Assert.AreEqual(5, IWYUMode.GetRequiredBeforeLine(need, null, spelled));
		need.Before = ["/B.h", "/C.h"];
		Assert.AreEqual(3, IWYUMode.GetRequiredBeforeLine(need, null, spelled));
		need.RequiredBeforeLine = 2;
		Assert.AreEqual(2, IWYUMode.GetRequiredBeforeLine(need, null, spelled));
		need.RequiredBeforeLine = 0;
		need.Before = ["/D.h", "/X.h"];
		Assert.AreEqual(0, IWYUMode.GetRequiredBeforeLine(need, null, spelled));
		Assert.AreEqual(4, IWYUMode.GetRequiredBeforeLine(need, new Dictionary<string, int> { ["/X.h"] = 4 }, spelled));
		Assert.AreEqual(0, IWYUMode.GetRequiredBeforeLine(new IWYUIncludeEntry { Full = "/Y.h" }, null, spelled));
	}

	[TestMethod]
	public void TestFirstMacroDefinitionLineMatchesTheWholeName()
	{
		string[] lines = ["#include \"A.h\"", "// #define FOO 0", "#define FOOBAR 1", "  #  define\tFOO(X) X", "#define FOO 2", "#define BAR"];
		Assert.AreEqual(4, IWYUMode.GetFirstMacroDefinitionLine(lines, "FOO"));
		Assert.AreEqual(3, IWYUMode.GetFirstMacroDefinitionLine(lines, "FOOBAR"));
		Assert.AreEqual(6, IWYUMode.GetFirstMacroDefinitionLine(lines, "BAR"));
		Assert.AreEqual(0, IWYUMode.GetFirstMacroDefinitionLine(lines, "FO"));
		Assert.AreEqual(0, IWYUMode.GetFirstMacroDefinitionLine(["#defineFOO 1", "#undef FOO"], "FOO"));
	}

	[TestMethod]
	public void TestNeedStaysAboveWhatDefinesTheNamesItSpellsUndefined()
	{
		// Need.h spells FOO, which the file itself defines at line 3; Late.h spells BAR, which the file's Defines.h defines
		string[] lines = ["#include \"Defines.h\"", "#include \"Other.h\"", "#define FOO 1", "#include \"Need.h\""];
		IWYUInfo cpp = Info("A.cpp");
		IWYUIncludeEntry defines = new() { Full = "d:/p/Defines.h", Printable = "Defines.h" };
		IWYUIncludeEntry other = new() { Full = "d:/p/Other.h", Printable = "Other.h" };
		IWYUIncludeEntry spelledNeed = new() { Full = "d:/p/Need.h", Printable = "Need.h" };
		cpp.IncludesSeenInFile = [defines, other, spelledNeed];
		IWYUIncludeEntry need = new() { Full = "d:/p/Need.h", Printable = "Need.h", EntryUndefinedSpellings = [("FOO", cpp.File, false), ("OTHER", other.Full, true)] };
		IWYUIncludeEntry late = new() { Full = "d:/p/Late.h", Printable = "Late.h", EntryUndefinedSpellings = [("BAR", defines.Full, false), ("LATE", "d:/p/Late.h", false), ("WINAPI", "d:/sdk/winnt.h", false)] };
		// Reach.h includes Defines.h itself, so what that defines for it is its own closure's ordering
		IWYUIncludeEntry reach = new() { Full = "d:/p/Reach.h", Printable = "Reach.h", EntryUndefinedSpellings = [("BAR", defines.Full, false)], Resolved = new IWYUInfo { File = "d:/p/Reach.h", SeenTransitiveIncludes = [defines.Full] } };
		IWYUIncludeEntry plain = new() { Full = "d:/p/Plain.h", Printable = "Plain.h" };
		cpp.Includes = [need, late, reach, plain];

		Dictionary<string, (int DefinitionLine, string[] Definers)>? bounds = IWYUMode.GetEntryStateBounds(cpp, lines);
		Assert.IsNotNull(bounds);
		CollectionAssert.AreEquivalent(new[] { need.Full, late.Full }, bounds.Keys.ToArray());
		Assert.AreEqual(3, bounds[need.Full].DefinitionLine);
		Assert.AreEqual(0, bounds[need.Full].Definers.Length);
		Assert.AreEqual(0, bounds[late.Full].DefinitionLine);
		CollectionAssert.AreEqual(new[] { defines.Full }, bounds[late.Full].Definers);

		Dictionary<string, int> spelled = new() { [defines.Full] = 1, [other.Full] = 2, [spelledNeed.Full] = 4 };
		Assert.AreEqual(3, IWYUMode.GetRequiredBeforeLine(need, null, spelled, null, bounds));
		Assert.AreEqual(0, IWYUMode.GetRequiredBeforeLine(need, null, spelled));
		Assert.AreEqual(1, IWYUMode.GetRequiredBeforeLine(late, null, spelled, null, bounds));
		Assert.AreEqual(2, IWYUMode.GetRequiredBeforeLine(late, null, spelled, new Dictionary<string, int> { [defines.Full] = 2 }, bounds));
		Assert.AreEqual(0, IWYUMode.GetRequiredBeforeLine(reach, null, spelled, null, bounds));
		Assert.AreEqual(0, IWYUMode.GetRequiredBeforeLine(plain, null, spelled, null, bounds));
		need.RequiredBeforeLine = 2;
		Assert.AreEqual(2, IWYUMode.GetRequiredBeforeLine(need, null, spelled, null, bounds));

		cpp.Includes = [reach, plain];
		Assert.IsNull(IWYUMode.GetEntryStateBounds(cpp, lines));
	}

	[TestMethod]
	public void TestDefinerThatEntersTheNeedStillExcusesIt()
	{
		// Carrier.h enters Need.h before its own #define UE_API, which Need.h spells undefined; Defines.h defines UE_API without entering Late.h
		string[] lines = ["#include \"Carrier.h\"", "#include \"Defines.h\"", "", "void F();"];
		IWYUInfo cpp = Info("A.cpp");
		IWYUIncludeEntry carrier = new() { Full = "d:/p/Carrier.h", Printable = "Carrier.h", UnrecordedSeenClosure = (["d:/p/Need.h"], []) };
		IWYUIncludeEntry defines = new() { Full = "d:/p/Defines.h", Printable = "Defines.h", UnrecordedSeenClosure = ([], []) };
		cpp.IncludesSeenInFile = [carrier, defines];
		IWYUIncludeEntry need = new() { Full = "d:/p/Need.h", Printable = "Need.h", EntryUndefinedSpellings = [("UE_API", carrier.Full, false)] };
		IWYUIncludeEntry late = new() { Full = "d:/p/Late.h", Printable = "Late.h", EntryUndefinedSpellings = [("UE_API", defines.Full, false)] };
		cpp.Includes = [carrier, need, late];
		Dictionary<string, int> spelled = new() { [carrier.Full] = 1, [defines.Full] = 2 };
		const int FirstCodeLine = 4;

		Dictionary<string, (int DefinitionLine, string[] Definers)>? bounds = IWYUMode.GetEntryStateBounds(cpp, lines);
		Assert.IsNotNull(bounds);
		CollectionAssert.AreEquivalent(new[] { late.Full }, bounds.Keys.ToArray());
		Assert.AreEqual(0, IWYUMode.GetRequiredBeforeLine(need, null, spelled, null, bounds));
		Assert.AreSame(carrier, IWYUMode.FindClosureExcuser(need, [carrier], spelled, false, null,
			excuser => IWYUMode.IsPlacedAboveRequiredLine(0, spelled[excuser.Full], IWYUMode.GetRequiredBeforeLine(need, null, spelled, null, bounds), FirstCodeLine)));

		// Late.h, reached by nothing, is added above Defines.h, which defines UE_API without entering it
		CollectionAssert.AreEqual(new[] { defines.Full }, bounds[late.Full].Definers);
		Assert.AreEqual(2, IWYUMode.GetRequiredBeforeLine(late, null, spelled, null, bounds));

		// Written, Carrier.h no longer enters Need.h, so the add stays above it
		HashSet<string>? StrippedClosureOf(IWYUIncludeEntry include) => include.Full == carrier.Full ? [] : IWYUMode.SeenClosureOf(include, false);
		Dictionary<string, (int DefinitionLine, string[] Definers)>? written = IWYUMode.GetEntryStateBounds(cpp, lines, StrippedClosureOf);
		Assert.IsNotNull(written);
		CollectionAssert.AreEqual(new[] { carrier.Full }, written[need.Full].Definers);
		Assert.AreEqual(1, IWYUMode.GetRequiredBeforeLine(need, null, spelled, null, written));
		Assert.IsNull(IWYUMode.FindClosureExcuser(need, [carrier], spelled, false, StrippedClosureOf,
			excuser => IWYUMode.IsPlacedAboveRequiredLine(0, spelled[excuser.Full], IWYUMode.GetRequiredBeforeLine(need, null, spelled, null, written), FirstCodeLine)));

		// An undefiner that enters the need still floors it, since the need was entered inside it after its #undef
		need.EntryUndefinedSpellings = [("UE_API", carrier.Full, true)];
		Dictionary<string, (int UndefinitionLine, string[] Undefiners)>? floors = IWYUMode.GetEntryStateFloors(cpp, lines);
		Assert.IsNotNull(floors);
		CollectionAssert.AreEqual(new[] { carrier.Full }, floors[need.Full].Undefiners);
	}

	[TestMethod]
	public void TestSpelledNeedStaysBelowAnIncludeDefiningANameItSpells()
	{
		// Casts.h defines dynamic_cast, which both Spelled.h, written below it, and the added Added.h spell undefined; the file defines FOO at line 4
		string[] lines = ["#include \"Casts.h\"", "#include \"Spelled.h\"", "", "#define FOO 1", "#include \"Late.h\"", "void F();"];
		IWYUInfo cpp = Info("A.cpp");
		IWYUIncludeEntry casts = new() { Full = "d:/p/Casts.h", Printable = "Casts.h", UnrecordedSeenClosure = ([], []) };
		IWYUIncludeEntry spelledSeen = new() { Full = "d:/p/Spelled.h", Printable = "Spelled.h", UnrecordedSeenClosure = ([], []) };
		IWYUIncludeEntry lateSeen = new() { Full = "d:/p/Late.h", Printable = "Late.h", UnrecordedSeenClosure = ([], []) };
		cpp.IncludesSeenInFile = [casts, spelledSeen, lateSeen];
		IWYUIncludeEntry spelled = new() { Full = spelledSeen.Full, Printable = "Spelled.h", EntryUndefinedSpellings = [("dynamic_cast", casts.Full, false)] };
		IWYUIncludeEntry added = new() { Full = "d:/p/Added.h", Printable = "Added.h", EntryUndefinedSpellings = [("dynamic_cast", casts.Full, false)] };
		IWYUIncludeEntry late = new() { Full = lateSeen.Full, Printable = "Late.h", EntryUndefinedSpellings = [("dynamic_cast", casts.Full, false), ("FOO", cpp.File, false)] };
		cpp.Includes = [casts, spelled, added, late];
		Dictionary<string, int> spelledLines = new() { [casts.Full] = 1, [spelledSeen.Full] = 2, [lateSeen.Full] = 5 };

		Dictionary<string, (int DefinitionLine, string[] Definers)>? bounds = IWYUMode.GetEntryStateBounds(cpp, lines);
		Assert.IsNotNull(bounds);
		CollectionAssert.AreEquivalent(new[] { added.Full, late.Full }, bounds.Keys.ToArray());
		Assert.AreEqual(0, IWYUMode.GetRequiredBeforeLine(spelled, null, spelledLines, null, bounds));
		Assert.AreEqual(1, IWYUMode.GetRequiredBeforeLine(added, null, spelledLines, null, bounds));
		// Its own #define still bounds a spelled need, which moves above line 4
		Assert.AreEqual(0, bounds[late.Full].Definers.Length);
		Assert.AreEqual(4, IWYUMode.GetRequiredBeforeLine(late, null, spelledLines, null, bounds));
	}

	[TestMethod]
	public void TestNeedFirstEnteredBelowItsDefinerStaysExcusedByItsEnterer()
	{
		// FortAthenaMutator_Cobalt.cpp: AbilitySystemComponent.h defines checkf, which FortPlayerController.h spells undefined, and FortPlayerControllerAthena.h, written below it, first enters it
		string[] lines = ["#include \"Other.h\"", "#include \"Defines.h\"", "#include \"Carrier.h\"", "", "void F();"];
		IWYUInfo cpp = Info("A.cpp");
		IWYUIncludeEntry other = new() { Full = "d:/p/Other.h", Printable = "Other.h", UnrecordedSeenClosure = ([], []) };
		IWYUIncludeEntry defines = new() { Full = "d:/p/Defines.h", Printable = "Defines.h", UnrecordedSeenClosure = ([], []) };
		IWYUIncludeEntry carrier = new() { Full = "d:/p/Carrier.h", Printable = "Carrier.h", UnrecordedSeenClosure = (["d:/p/Need.h"], []) };
		cpp.IncludesSeenInFile = [other, defines, carrier];
		IWYUIncludeEntry need = new() { Full = "d:/p/Need.h", Printable = "Need.h", EntryUndefinedSpellings = [("checkf", defines.Full, false)] };
		cpp.Includes = [defines, carrier, need];
		Dictionary<string, int> spelled = new() { [other.Full] = 1, [defines.Full] = 2, [carrier.Full] = 3 };
		const int FirstCodeLine = 5;

		Dictionary<string, (int DefinitionLine, string[] Definers)>? bounds = IWYUMode.GetEntryStateBounds(cpp, lines);
		Assert.IsNotNull(bounds);
		Assert.AreEqual(2, IWYUMode.GetRequiredBeforeLine(need, null, spelled, null, bounds));
		Assert.AreEqual(carrier.Full, IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need.Full));
		// Carrier.h still enters it below Defines.h, so only an add of it is bounded
		Dictionary<string, (int DefinitionLine, string[] Definers)> retained = bounds.ToDictionary(pair => pair.Key, pair => (pair.Value.DefinitionLine, Array.Empty<string>()));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(0, spelled[carrier.Full], IWYUMode.GetRequiredBeforeLine(need, null, spelled, null, retained), FirstCodeLine));

		// CoronadoAnthemManager.h: the seen Coronado.coronado_anthem_info.gen.h carries no closure of its own, the need for it does
		cpp.IncludesSeenInFile = [other, defines, new IWYUIncludeEntry { Full = carrier.Full, Printable = carrier.Printable }];
		Assert.AreEqual(carrier.Full, IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need.Full));

		// Entered first above Defines.h, it would enter below it once Other.h goes, so Carrier.h retains nothing
		other.UnrecordedSeenClosure = (["d:/p/Need.h"], []);
		Assert.AreEqual(other.Full, IWYUMode.GetFirstAsWrittenEnterer(cpp, spelled, need.Full));
	}

	[TestMethod]
	public void TestNeedStaysAboveAnAddedIncludeDefiningANameItSpells()
	{
		// D3D12RayTracing.h: the added D3D12RHICommon.h defines InterlockedAnd, which RHIResources.h, entered by the spelled D3D12RHIPrivate.h, spells undefined;
		// the next run bounds RHIResources.h by it once spelled, so the writing run adds it above, with RefCounting.h, written before RHIResources.h, above that
		string[] lines = ["#include \"Private.h\"", "", "void F();"];
		IWYUInfo h = Info("A.h");
		IWYUIncludeEntry privateSeen = new() { Full = "d:/p/Private.h", Printable = "Private.h", UnrecordedSeenClosure = (["d:/p/Need.h"], []) };
		h.IncludesSeenInFile = [privateSeen];
		IWYUIncludeEntry defines = new() { Full = "d:/p/Defines.h", Printable = "Defines.h", UnrecordedSeenClosure = ([], []) };
		IWYUIncludeEntry need = new() { Full = "d:/p/Need.h", Printable = "Need.h", EntryUndefinedSpellings = [("InterlockedAnd", defines.Full, false)] };
		IWYUIncludeEntry follower = new() { Full = "d:/p/Follower.h", Printable = "Follower.h", Before = [need.Full] };
		h.Includes = [new IWYUIncludeEntry { Full = privateSeen.Full, Printable = privateSeen.Printable }, defines, need, follower];

		Assert.IsNull(IWYUMode.GetEntryStateBounds(h, lines));
		Dictionary<string, string[]>? added = IWYUMode.GetAddedEntryStateDefiners(h);
		Assert.IsNotNull(added);
		CollectionAssert.AreEqual(new[] { defines.Full }, added[need.Full]);
		Dictionary<string, string> kept = new() { ["\"Defines.h\""] = defines.Full, ["\"Need.h\""] = need.Full, ["\"Follower.h\""] = follower.Full };
		Assert.IsNull(IWYUMode.GetKeptPredecessors(h.Includes, kept)?.GetValueOrDefault("\"Defines.h\""));
		Dictionary<string, List<string>>? predecessors = IWYUMode.GetKeptPredecessors(h.Includes, kept, null, null, added);
		Assert.IsNotNull(predecessors);
		CollectionAssert.AreEqual(new[] { "\"Need.h\"" }, predecessors["\"Defines.h\""]);
		CollectionAssert.AreEqual(new[] { "\"Follower.h\"" }, predecessors["\"Need.h\""]);

		// A definer entering the need bounds nothing, unless it no longer does once written
		defines.UnrecordedSeenClosure = ([need.Full], []);
		Assert.IsNull(IWYUMode.GetAddedEntryStateDefiners(h));
		Assert.IsNotNull(IWYUMode.GetAddedEntryStateDefiners(h, include => [])?.GetValueOrDefault(need.Full));
		defines.UnrecordedSeenClosure = ([], []);

		// Spelled, the definer bounds the need through GetEntryStateBounds instead
		lines = ["#include \"Defines.h\"", "#include \"Private.h\"", "", "void F();"];
		h.IncludesSeenInFile = [defines, privateSeen];
		Assert.IsNull(IWYUMode.GetAddedEntryStateDefiners(h));
		Assert.AreEqual(1, IWYUMode.GetRequiredBeforeLine(need, null, new Dictionary<string, int> { [defines.Full] = 1, [privateSeen.Full] = 2 }, null, IWYUMode.GetEntryStateBounds(h, lines)));
	}

	[TestMethod]
	public void TestAddSlotsBelowTheSpelledIncludeItHasToFollow()
	{
		// DisplaceMeshTool.cpp: Engine/World.h has to precede the added Components/BaseDynamicMeshComponent.h, whose sorted slot is above it
		string[] lines = ["#include \"DisplaceMeshTool.h\"", "", "#include \"AssetUtils/Texture2DUtil.h\"", "#include \"Curves/CurveFloat.h\"", "#include \"Engine/World.h\"", "#include \"ToolSetupUtil.h\"", "", "void F();"];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		const string Add = "#include \"Components/BaseDynamicMeshComponent.h\"";
		Assert.AreEqual(4, IWYUMode.GetNormalGroupAddLine(lines, blocks, parents, blocks[7], true, 0, 7, Add));
		Assert.AreEqual(6, IWYUMode.GetNormalGroupAddLine(lines, blocks, parents, blocks[7], true, 0, 7, Add, 4));
		Assert.AreEqual(4, IWYUMode.GetNormalGroupAddLine(lines, blocks, parents, blocks[7], true, 0, 7, Add, 2));
	}

	[TestMethod]
	public void TestNeedStaysBelowTheFileOwnUndefOfTheNamesItSpells()
	{
		// Need.h spells FOO and BAR, which the file itself #undefs at lines 3 and 5; Carrier.h enters Need.h, so it stays below them as well
		string[] lines = ["#include \"Defines.h\"", "#define FOO 1", "#undef FOO", "// #undef BAR", "  #  undef\tBAR", "#undef BARBAZ", "#include \"Other.h\""];
		IWYUInfo cpp = Info("A.cpp");
		IWYUIncludeEntry need = new() { Full = "d:/p/Need.h", Printable = "Need.h", EntryUndefinedSpellings = [("FOO", cpp.File, true), ("BAR", cpp.File, true), ("BAZ", cpp.File, false)] };
		IWYUIncludeEntry carrier = new() { Full = "d:/p/Carrier.h", Printable = "Carrier.h" };
		// The file #undefs QUX nowhere, so nothing floors Plain.h
		IWYUIncludeEntry plain = new() { Full = "d:/p/Plain.h", Printable = "Plain.h", EntryUndefinedSpellings = [("QUX", cpp.File, true)] };
		cpp.Includes = [need, carrier, plain];

		Dictionary<string, (int UndefinitionLine, string[] Undefiners)>? floors = IWYUMode.GetEntryStateFloors(cpp, lines);
		Assert.IsNotNull(floors);
		CollectionAssert.AreEquivalent(new[] { need.Full }, floors.Keys.ToArray());
		Assert.AreEqual(5, floors[need.Full].UndefinitionLine);
		Assert.AreEqual(0, floors[need.Full].Undefiners.Length);
		// An undefiner row bounds nothing above, and the file never #defines BAZ
		Assert.IsNull(IWYUMode.GetEntryStateBounds(cpp, lines));

		Dictionary<string, string> kept = new() { ["\"Need.h\""] = need.Full, ["\"Carrier.h\""] = carrier.Full, ["\"Plain.h\""] = plain.Full };
		Dictionary<string, HashSet<string>> closures = new() { [carrier.Full] = [need.Full] };
		Dictionary<string, int>? undefinitionFloors = IWYUMode.GetUndefinitionFloors(cpp.Includes, kept, include => closures.GetValueOrDefault(include.Full), floors);
		Assert.IsNotNull(undefinitionFloors);
		Assert.AreEqual(2, undefinitionFloors.Count);
		Assert.AreEqual(5, undefinitionFloors["\"Need.h\""]);
		Assert.AreEqual(5, undefinitionFloors["\"Carrier.h\""]);
		CollectionAssert.AreEqual(new[] { "\"Need.h\"" }, IWYUMode.GetUndefinitionFloors(cpp.Includes, kept, null, floors)!.Keys.ToArray());
		// The file's own #undef is a line, not an include to follow
		Assert.IsNull(IWYUMode.GetKeptPredecessors(cpp.Includes, kept, include => closures.GetValueOrDefault(include.Full), floors));
		kept.Remove("\"Need.h\"");
		kept.Remove("\"Carrier.h\"");
		Assert.IsNull(IWYUMode.GetUndefinitionFloors(cpp.Includes, kept, include => closures.GetValueOrDefault(include.Full), floors));
	}

	[TestMethod]
	public void TestNeedStaysBelowTheLastLineOfOwnTextItRead()
	{
		// Need.h read the file's own text through line 12 on one row and line 7 on another; Carrier.h enters Need.h, Plain.h read none of it
		IWYUIncludeEntry need = new() { Full = "d:/p/Need.h", Printable = "Need.h", AfterLine = 7 };
		IWYUIncludeEntry needAgain = new() { Full = need.Full, Printable = need.Printable, AfterLine = 12 };
		IWYUIncludeEntry carrier = new() { Full = "d:/p/Carrier.h", Printable = "Carrier.h" };
		IWYUIncludeEntry plain = new() { Full = "d:/p/Plain.h", Printable = "Plain.h" };
		IWYUIncludeEntry[] needs = [need, needAgain, carrier, plain];
		Dictionary<string, string> kept = new() { ["\"Need.h\""] = need.Full, ["\"Carrier.h\""] = carrier.Full, ["\"Plain.h\""] = plain.Full };
		Dictionary<string, HashSet<string>> closures = new() { [carrier.Full] = [need.Full] };

		Dictionary<string, int>? floors = IWYUMode.GetAfterLineFloors(needs, kept, include => closures.GetValueOrDefault(include.Full));
		Assert.IsNotNull(floors);
		CollectionAssert.AreEquivalent(new[] { "\"Need.h\"", "\"Carrier.h\"" }, floors.Keys.ToArray());
		Assert.AreEqual(12, floors["\"Need.h\""]);
		Assert.AreEqual(12, floors["\"Carrier.h\""]);
		CollectionAssert.AreEqual(new[] { "\"Need.h\"" }, IWYUMode.GetAfterLineFloors(needs, kept, null)!.Keys.ToArray());
		Assert.IsNull(IWYUMode.GetAfterLineFloors([carrier, plain], kept, include => closures.GetValueOrDefault(include.Full)));
	}

	[TestMethod]
	public void TestBoundedAddSlotsBelowItsAfterLine()
	{
		string[] lines = ["#include \"A.h\"", "#include \"B.h\"", "", "struct FLocal", "{", "\tint X;", "};", "", "#if WITH_EDITOR", "#include \"Ed.h\"", "#endif", "", "void F();"];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = blocks[12];
		bool InCode(int block) => block == codeBlock;
		// Below line 7, the "};" ending FLocal: right after it
		Assert.AreEqual(6, IWYUMode.GetAfterLineSlotAnchor(lines, blocks, 6, lines.Length - 1, InCode));
		// Below line 5, inside FLocal's braces: past them
		Assert.AreEqual(6, IWYUMode.GetAfterLineSlotAnchor(lines, blocks, 4, lines.Length - 1, InCode));
		// Below the #if line: past the WITH_EDITOR block the add does not go in
		Assert.AreEqual(10, IWYUMode.GetAfterLineSlotAnchor(lines, blocks, 8, lines.Length - 1, InCode));
		// An add used in the WITH_EDITOR block can go inside it
		Assert.AreEqual(8, IWYUMode.GetAfterLineSlotAnchor(lines, blocks, 8, lines.Length - 1, block => IWYUMode.IsSameOrNestedBlock(blocks[9], block, parents)));
	}

	[TestMethod]
	public void TestBoundedMoveSlotsBetweenItsAfterLineAndItsUse()
	{
		// The include is spelled at line 1 but its text read FLocal through line 7, and void F() at line 13 uses it: it moves between the two
		string[] lines = ["#include \"Need.h\"", "#include \"B.h\"", "", "struct FLocal", "{", "\tint X;", "};", "", "#if WITH_EDITOR", "#include \"Ed.h\"", "#endif", "", "void F();"];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		const int UseIndex = 12;
		bool FitsUse(int block) => IWYUMode.IsSameOrNestedBlock(blocks[UseIndex], block, parents);
		Assert.AreEqual(6, IWYUMode.GetAfterLineSlotAnchor(lines, blocks, 6, UseIndex - 1, FitsUse));
		Assert.AreEqual(10, IWYUMode.GetAfterLineSlotAnchor(lines, blocks, 8, UseIndex - 1, FitsUse));
		// Read through line 12 but used at line 11: no slot satisfies both bounds
		Assert.AreEqual(-1, IWYUMode.GetAfterLineSlotAnchor(lines, blocks, 11, 10, FitsUse));
		// Read through line 6, inside FLocal, but used at line 7, its closing brace: no slot at file scope lies between
		Assert.AreEqual(-1, IWYUMode.GetAfterLineSlotAnchor(lines, blocks, 5, 5, FitsUse));
	}

	[TestMethod]
	public void TestBoundedAddNeverSlotsBelowTheGeneratedInclude()
	{
		string[] lines = ["#pragma once", "#include \"A.h\"", "struct FLocal;", "#include \"Local.generated.h\"", "", "UCLASS()", "class UThing : public UObject", "{", "};"];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> _);
		Assert.AreEqual(2, IWYUMode.GetAfterLineSlotAnchor(lines, blocks, 2, lines.Length - 1, _ => true));
		Assert.AreEqual(-1, IWYUMode.GetAfterLineSlotAnchor(lines, blocks, 3, lines.Length - 1, _ => true));
		// A line continuation never takes an add after it
		string[] continued = ["#include \"A.h\"", "#define LOCAL(X) \\", "\tX", "", "void F();"];
		int[] continuedBlocks = IWYUMode.GetConditionalBlocks(continued, out List<int> _);
		Assert.AreEqual(2, IWYUMode.GetAfterLineSlotAnchor(continued, continuedBlocks, 1, continued.Length - 1, _ => true));
	}

	[TestMethod]
	public void TestNeedStaysBelowTheSpelledIncludeThatUndefinesTheNamesItSpells()
	{
		// Need.h spells FOO, which the file's Undefines.h #undefs; Carrier.h enters Need.h, and Reach.h enters Undefines.h itself
		string[] lines = ["#include \"Undefines.h\"", "#include \"Other.h\""];
		IWYUInfo cpp = Info("A.cpp");
		IWYUIncludeEntry undefines = new() { Full = "d:/p/Undefines.h", Printable = "Undefines.h" };
		cpp.IncludesSeenInFile = [undefines];
		IWYUIncludeEntry need = new() { Full = "d:/p/Need.h", Printable = "Need.h", EntryUndefinedSpellings = [("FOO", undefines.Full, true), ("SELF", "d:/p/Need.h", true), ("WINAPI", "d:/sdk/winnt.h", true)] };
		IWYUIncludeEntry reach = new() { Full = "d:/p/Reach.h", Printable = "Reach.h", EntryUndefinedSpellings = [("FOO", undefines.Full, true)], Resolved = new IWYUInfo { File = "d:/p/Reach.h", SeenTransitiveIncludes = [undefines.Full] } };
		IWYUIncludeEntry carrier = new() { Full = "d:/p/Carrier.h", Printable = "Carrier.h" };
		IWYUIncludeEntry keptUndefines = new() { Full = undefines.Full, Printable = undefines.Printable };
		cpp.Includes = [need, reach, carrier, keptUndefines];

		Dictionary<string, (int UndefinitionLine, string[] Undefiners)>? floors = IWYUMode.GetEntryStateFloors(cpp, lines);
		Assert.IsNotNull(floors);
		CollectionAssert.AreEquivalent(new[] { need.Full }, floors.Keys.ToArray());
		Assert.AreEqual(0, floors[need.Full].UndefinitionLine);
		CollectionAssert.AreEqual(new[] { undefines.Full }, floors[need.Full].Undefiners);
		Assert.IsNull(IWYUMode.GetEntryStateBounds(cpp, lines));

		Dictionary<string, string> kept = new() { ["\"Need.h\""] = need.Full, ["\"Reach.h\""] = reach.Full, ["\"Carrier.h\""] = carrier.Full, ["\"Undefines.h\""] = undefines.Full };
		Dictionary<string, HashSet<string>> closures = new() { [carrier.Full] = [need.Full] };
		Dictionary<string, List<string>>? predecessors = IWYUMode.GetKeptPredecessors(cpp.Includes, kept, include => closures.GetValueOrDefault(include.Full), floors);
		Assert.IsNotNull(predecessors);
		CollectionAssert.AreEquivalent(new[] { "\"Need.h\"", "\"Carrier.h\"" }, predecessors.Keys.ToArray());
		CollectionAssert.AreEqual(new[] { "\"Undefines.h\"" }, predecessors["\"Need.h\""]);
		CollectionAssert.AreEqual(new[] { "\"Undefines.h\"" }, predecessors["\"Carrier.h\""]);
		Assert.IsNull(IWYUMode.GetUndefinitionFloors(cpp.Includes, kept, include => closures.GetValueOrDefault(include.Full), floors));

		// Written anew, both follow Undefines.h, which goes above the line a need written anew is required above
		IEnumerable<string> PredecessorLinesOf(string line) => predecessors.TryGetValue(line.Substring("#include ".Length), out List<string>? found) ? found.Select(quoted => "#include " + quoted) : [];
		List<string> written = IWYUMode.OrderAfterPredecessors(new SortedSet<string> { "#include \"Carrier.h\"", "#include \"Need.h\"", "#include \"Undefines.h\"" }, PredecessorLinesOf);
		CollectionAssert.AreEqual(new[] { "#include \"Undefines.h\"", "#include \"Carrier.h\"", "#include \"Need.h\"" }, written);
		Dictionary<string, int> required = new() { ["\"Need.h\""] = 2 };
		IWYUMode.PropagateRequiredBeforeLines(required, predecessors, _ => 0);
		Assert.AreEqual(2, required["\"Undefines.h\""]);

		// An undefiner that is not kept is no include to follow
		kept.Remove("\"Undefines.h\"");
		Assert.IsNull(IWYUMode.GetKeptPredecessors(cpp.Includes, kept, include => closures.GetValueOrDefault(include.Full), floors));
	}

	[TestMethod]
	public void TestEntryUndefinedRowsReachTheIncludeTheyFollow()
	{
		static void Read(string path, Action<WhyIncludeLibrary.WioFile> onFile, Action<WhyIncludeLibrary.WioInclude> onInclude, Action<string>? onReason, Action<WhyIncludeLibrary.WioForward> onForward, Action<string> onMissing,
			Action<string, string> onEdge, Action<WhyIncludeLibrary.WioNeed>? onNeed, Action<WhyIncludeLibrary.WioEntryUndefined>? onEntryUndefined, Action<string, int>? onRequiredBeforeBy)
		{
			onFile(new("d:/p/A.h", 1, 0, 1, 0, false));
			onInclude(new(0, "d:/p/Kept.h", "Kept.h", false, false));
			onEntryUndefined!(new("FOO", "d:/p/A.h", false));
			onEntryUndefined(new("BAR", "d:/p/Undefines.h", true));
			onReason!("use FOO");
			onInclude(new(1, "d:/p/Undefines.h", "Undefines.h", false, false));
			onNeed!(new("d:/p/Kept.h", "Kept.h", false, 0, [], []));
			onFile(new("d:/p/A.cpp", 1, 0, 1, 0, false));
			onInclude(new(0, "d:/p/Plain.h", "Plain.h", false, false));
			onInclude(new(1, "d:/p/Seen.h", "Seen.h", false, false));
			onEntryUndefined(new("BAZ", "", true));
			onNeed(new("d:/p/Seen.h", "Seen.h", false, 0, [], []));
		}
		IWYUFile file = IWYUFile.FromWio("A.wio", true, new(), new(), Read);
		Assert.AreEqual(2, file.Files.Count);
		IWYUInfo header = file.Files[0];
		Assert.AreEqual(1, header.Includes.Count);
		CollectionAssert.AreEqual(new[] { ("FOO", "d:/p/A.h", false), ("BAR", "d:/p/Undefines.h", true) }, header.Includes[0].EntryUndefinedSpellings);
		CollectionAssert.AreEqual(new[] { "use FOO" }, header.Includes[0].Reasons.ToArray());
		Assert.AreEqual(0, header.IncludesSeenInFile[0].EntryUndefinedSpellings.Length);
		// A need that is no kept include takes the rows of the seen include of the same file
		IWYUInfo cpp = file.Files[1];
		CollectionAssert.AreEqual(new[] { "d:/p/Seen.h" }, cpp.Includes.Select(include => include.Full).ToArray());
		CollectionAssert.AreEqual(new[] { ("BAZ", "", true) }, cpp.Includes[0].EntryUndefinedSpellings);
		CollectionAssert.AreEqual(new[] { ("BAZ", "", true) }, cpp.IncludesSeenInFile[0].EntryUndefinedSpellings);
	}

	[TestMethod]
	public void TestForwardUseLineReachesTheForwardEntry()
	{
		static void Read(string path, Action<WhyIncludeLibrary.WioFile> onFile, Action<WhyIncludeLibrary.WioInclude> onInclude, Action<string>? onReason, Action<WhyIncludeLibrary.WioForward> onForward, Action<string> onMissing,
			Action<string, string> onEdge, Action<WhyIncludeLibrary.WioNeed>? onNeed, Action<WhyIncludeLibrary.WioEntryUndefined>? onEntryUndefined, Action<string, int>? onRequiredBeforeBy)
		{
			onFile(new("d:/p/A.cpp", 0, 2, 0, 0, false));
			onForward(new("class UEditorEngine;", false, ["d:/p/Engine.h"], null, 17));
			onForward(new("class UEngine;", false, ["d:/p/Engine.h"]));
		}
		IWYUFile file = IWYUFile.FromWio("A.wio", false, new(), new(), Read);
		List<IWYUForwardEntry> forwards = file.Files.Single().ForwardDeclarations;
		Assert.AreEqual(17, forwards[0].UseLine);
		Assert.AreEqual(0, forwards[1].UseLine);
	}

	[TestMethod]
	public void TestCommonConditionPrefix()
	{
		CollectionAssert.AreEqual(Array.Empty<int>(),WhyIncludeLibrary.GetCommonConditionPrefix(null));
		CollectionAssert.AreEqual(Array.Empty<int>(),WhyIncludeLibrary.GetCommonConditionPrefix([]));
		CollectionAssert.AreEqual(new[] { 3, 9 }, WhyIncludeLibrary.GetCommonConditionPrefix([[3, 9]]));
		CollectionAssert.AreEqual(new[] { 3 }, WhyIncludeLibrary.GetCommonConditionPrefix([[3, 9], [3, 20]]));
		CollectionAssert.AreEqual(new[] { 3 }, WhyIncludeLibrary.GetCommonConditionPrefix([[3, 9], [3]]));
		CollectionAssert.AreEqual(Array.Empty<int>(),WhyIncludeLibrary.GetCommonConditionPrefix([[3, 9], [12]]));
		CollectionAssert.AreEqual(Array.Empty<int>(),WhyIncludeLibrary.GetCommonConditionPrefix([[3, 9], []]));
	}

	// Round 1 writes a forward declaration above the #if WITH_EDITOR includes; round 2 must keep them above the code
	private static readonly string[] s_junoGenerateTile =
	[
		"#include \"JunoGenerateTileCommandlet.h\"",
		"#include \"Engine/Engine.h\"",
		"",
		"#include UE_INLINE_GENERATED_CPP_BY_NAME(JunoGenerateTileCommandlet)",
		"",
		"#if WITH_EDITOR",
		"",
		"#include \"Editor.h\"",
		"#include \"Selection.h\"",
		"",
		"DEFINE_LOG_CATEGORY_STATIC(LogJuno, Log, All);",
		"void Run() {}",
		"#endif",
		"",
		"UJunoGenerateTileCommandlet::UJunoGenerateTileCommandlet() {}",
	];

	[TestMethod]
	public void TestForwardDeclarationsAboveNestedIncludesKeepThemExcusing()
	{
		const string Carrier = "#include \"Selection.h\"";
		int anchor = ForwardDeclarationAnchor(s_junoGenerateTile);
		Assert.AreEqual(3, anchor);
		List<string> rewritten = [.. s_junoGenerateTile];
		IWYUMode.InsertForwardDeclarations(rewritten, System.Math.Max(2, anchor), -1, ["class FSlateRenderer;"]);
		string[] secondPass = [.. rewritten];
		Assert.AreEqual(IWYUMode.GetFirstCodeLine(s_junoGenerateTile) + rewritten.Count - s_junoGenerateTile.Length, IWYUMode.GetFirstCodeLine(secondPass));
		Assert.AreEqual(IWYUMode.GetCodeEnclosingBlock(s_junoGenerateTile, IWYUMode.GetConditionalBlocks(s_junoGenerateTile, out List<int> firstParents), firstParents), IWYUMode.GetCodeEnclosingBlock(secondPass, IWYUMode.GetConditionalBlocks(secondPass, out List<int> parents), parents));
		int carrierLine = rewritten.IndexOf(Carrier) + 1;
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(0, carrierLine, 0, IWYUMode.GetIncludeBlockCodeLine(secondPass, secondPass, IWYUMode.GetFirstCodeLine(secondPass))));
	}

	[TestMethod]
	public void TestBlockCommentLinesAreNoDirectives()
	{
		string[] header =
		[
			"#include \"Base.h\"",
			"/**",
			"#include \"Example.h\"",
			"",
			"#if WITH_TEST",
			" */",
			"#include \"Real.h\" /* trailing",
			"   still comment */ #define NOT_SEEN",
			"const char* Text = \"/*\";",
			"#include \"AfterString.h\" // /*",
			"#include \"Last.h\"",
		];
		string[] masked = IWYUMode.MaskBlockCommentLines(header);
		CollectionAssert.AreEqual(new[]
		{
			"#include \"Base.h\"",
			"/**",
			"//#include \"Example.h\"",
			"",
			"//#if WITH_TEST",
			"// */",
			"#include \"Real.h\" /* trailing",
			"//   still comment */ #define NOT_SEEN",
			"const char* Text = \"/*\";",
			"#include \"AfterString.h\" // /*",
			"#include \"Last.h\"",
		}, masked);
		Assert.AreEqual(0, IWYUMode.GetRequiredIncludeAnchor(masked, 7));
	}

	[TestMethod]
	public void TestMatchingHeaderIgnoresPathAndCase()
	{
		Assert.IsTrue(IWYUMode.IsMatchingHeader("\"Core/ActorComponents/BabyCorgiStowComponent.h\"", "BabyCorgiStowComponent.h"));
		Assert.IsTrue(IWYUMode.IsMatchingHeader("\"foomodule.h\"", "FooModule.h"));
		Assert.IsFalse(IWYUMode.IsMatchingHeader("\"Templates/Function.h\"", "BabyCorgiStowComponent.h"));
		Assert.IsFalse(IWYUMode.IsMatchingHeader("\"Other/XFooModule.h\"", "FooModule.h"));
		Assert.IsFalse(IWYUMode.IsMatchingHeader("\"FooModule.h\"", ""));
	}

	[TestMethod]
	public void UnspelledMatchingHeaderReachedThroughAKeptIncludeIsNotAdded()
	{
		// The cpp spells only its .inl, which includes the matching header: the header is a need the file does not spell
		IWYUInfo header = new() { File = "E:/Mod/Public/Manager.h", HasNeeds = true };
		IWYUInfo inl = new() { File = "E:/Mod/Public/Manager.inl" };
		inl.IncludesSeenInFile.Add(new IWYUIncludeEntry { Full = header.File, Printable = "Manager.h", Resolved = header });
		inl.Includes.Add(inl.IncludesSeenInFile[0]);
		IWYUMode.CalculateTransitive(inl, inl, inl.SeenTransitiveIncludes, inl.SeenTransitiveForwardDeclarations, true, true);
		IWYUIncludeEntry headerNeed = new() { Full = header.File, Printable = "Manager.h", Resolved = header };
		IWYUIncludeEntry inlNeed = new() { Full = inl.File, Printable = "Manager.inl", Resolved = inl };
		Dictionary<string, int> spelledLines = new() { [inl.File] = 3 };

		Assert.IsFalse(IWYUMode.IsKeptMatchingHeader(true, "Manager.h", "Manager.h", header.File, spelledLines));
		Assert.AreSame(inlNeed, IWYUMode.FindClosureExcuser(headerNeed, [inlNeed, headerNeed], spelledLines, false, null, _ => true));

		// Spelled, the matching header stays whatever else reaches it
		spelledLines[header.File] = 4;
		Assert.IsTrue(IWYUMode.IsKeptMatchingHeader(true, "Manager.h", "Manager.h", header.File, spelledLines));
		Assert.IsFalse(IWYUMode.IsKeptMatchingHeader(false, "", "Manager.h", header.File, spelledLines));
	}

	[TestMethod]
	public void TestSpelledIncludeLinesKeyByFullPath()
	{
		string[] cpp =
		[
			"#include \"Foo.h\"",
			"#if WITH_EDITOR",
			"  #  include <Bar.h>",
			"#endif",
			"#include UE_INLINE_GENERATED_CPP_BY_NAME(Foo)",
			"#include \"Foo.h\"",
			"#include \"Unseen.h\"",
		];
		IWYUIncludeEntry[] seen =
		[
			new() { Printable = "Foo.h", Full = "D:/Mod/Public/Foo.h" },
			new() { Printable = "Bar.h", Full = "D:/Sys/Bar.h", System = true },
		];
		Dictionary<string, int> lines = IWYUMode.GetSpelledIncludeLines(cpp, seen);
		Assert.AreEqual(2, lines.Count);
		Assert.AreEqual(1, lines["D:/Mod/Public/Foo.h"]);
		Assert.AreEqual(3, lines["D:/Sys/Bar.h"]);
	}

	[TestMethod]
	public void TestSeenIncludeWithAStatedLineIsNeverTheUnseenSpellingAboveIt()
	{
		string[] cpp =
		[
			"#if !WITH_EDITOR",
			"#include \"Foo.h\"",
			"#else",
			"#include \"Foo.h\"",
			"#endif",
		];
		IWYUIncludeEntry[] seen = [new() { Printable = "Foo.h", Full = "D:/Mod/Public/Foo.h", Line = 4 }];
		Dictionary<string, int> lines = IWYUMode.GetSpelledIncludeLines(cpp, seen);
		Assert.AreEqual(4, lines["D:/Mod/Public/Foo.h"]);
	}

	[TestMethod]
	public void TestNeedsReplaceTheKeptIncludes()
	{
		IWYUInfo info = Info("D:/Mod/Public/A.h");
		info.Includes.Add(new() { Printable = "Carrier.h", Full = "D:/Mod/Public/Carrier.h", Reasons = ["carrier"] });
		info.Includes.Add(new() { Printable = "P.h", Full = "D:/Mod/Public/P.h", Reasons = ["use P"] });
		info.Includes.Add(new() { Printable = "Body.inl", Full = "D:/Mod/Public/Body.inl", InsideDecl = true });
		IWYUFile.UseNeeds(info, [new() { Printable = "P.h", Full = "D:/Mod/Public/P.h" }, new() { Printable = "Q.h", Full = "D:/Mod/Public/Q.h", Facades = ["D:/Mod/Public/P.h"] }]);
		Assert.IsTrue(info.HasNeeds);
		CollectionAssert.AreEqual(new[] { "D:/Mod/Public/P.h", "D:/Mod/Public/Q.h", "D:/Mod/Public/Body.inl" }, info.Includes.Select(include => include.Full).ToArray());
		CollectionAssert.AreEqual(new[] { "use P" }, info.Includes[0].Reasons.ToArray());
		CollectionAssert.AreEqual(new[] { "D:/Mod/Public/P.h" }, info.Includes[1].Facades);
		Assert.IsNull(info.KeptAsWritten);
	}

	[TestMethod]
	public void TestNeedTakesTheKeptIncludesSpelling()
	{
		IWYUInfo info = Info("D:/Mod/Private/A.cpp");
		info.Includes.Add(new() { Printable = "Sub/A.h", Full = "D:/Mod/Public/Sub/A.h", System = true });
		IWYUFile.UseNeeds(info, [new() { Printable = "Sub/A.h", Full = "D:/Mod/Public/Sub/A.h" }, new() { Printable = "B.h", Full = "D:/Mod/Public/B.h" }]);
		Assert.IsTrue(info.Includes[0].System);
		Assert.IsFalse(info.Includes[1].System);
	}

	[TestMethod]
	public void TestNeedTakesTheKeptIncludesEarlierRequiredLine()
	{
		// AstMatcher.cpp: Misc/AssertionMacros.h is kept for the macro at line 4 while its need's own first use is at line 62
		IWYUInfo info = Info("D:/Mod/Private/AstMatcher.cpp");
		info.Includes.Add(new() { Printable = "Misc/AssertionMacros.h", Full = "D:/Mod/Public/Misc/AssertionMacros.h", RequiredBeforeLine = 4, RequiredBeforeBy = [("D:/Mod/Public/HAL/Platform.h", 4)] });
		info.Includes.Add(new() { Printable = "CoreTypes.h", Full = "D:/Mod/Public/CoreTypes.h", RequiredBeforeLine = 9 });
		IWYUFile.UseNeeds(info, [new() { Printable = "Misc/AssertionMacros.h", Full = "D:/Mod/Public/Misc/AssertionMacros.h", RequiredBeforeLine = 62 },
			new() { Printable = "CoreTypes.h", Full = "D:/Mod/Public/CoreTypes.h", RequiredBeforeLine = 4 }]);
		Assert.AreEqual(4, info.Includes[0].RequiredBeforeLine);
		Assert.AreEqual(4, info.Includes[1].RequiredBeforeLine);
	}

	[TestMethod]
	public void TestNeedKeepsItsOwnLineWhenTheFileIncludesTheEarlierUsesProvider()
	{
		// ImGuiImplementation.cpp: Containers/Array.h is kept for HAL/Platform.h's use at line 24, and the file includes HAL/Platform.h itself before that use
		static IWYUInfo Imgui()
		{
			IWYUInfo info = Info("D:/Mod/Private/ImGuiImplementation.cpp");
			info.Includes.Add(new() { Printable = "Containers/Array.h", Full = "D:/Mod/Public/Containers/Array.h", RequiredBeforeLine = 24, RequiredBeforeBy = [("D:/Mod/Public/HAL/Platform.h", 24)] });
			return info;
		}
		IWYUInfo info = Imgui();
		IWYUFile.UseNeeds(info, [new() { Printable = "Containers/Array.h", Full = "D:/Mod/Public/Containers/Array.h", RequiredBeforeLine = 29 },
			new() { Printable = "HAL/Platform.h", Full = "D:/Mod/Public/HAL/Platform.h", RequiredBeforeLine = 24 }]);
		Assert.AreEqual(29, info.Includes.Single(include => include.Full == "D:/Mod/Public/Containers/Array.h").RequiredBeforeLine);
		Assert.AreEqual(24, info.Includes.Single(include => include.Full == "D:/Mod/Public/HAL/Platform.h").RequiredBeforeLine);

		// Without its own include of HAL/Platform.h, Containers/Array.h still has to come before line 24
		info = Imgui();
		IWYUFile.UseNeeds(info, [new() { Printable = "Containers/Array.h", Full = "D:/Mod/Public/Containers/Array.h", RequiredBeforeLine = 29 }]);
		Assert.AreEqual(24, info.Includes.Single().RequiredBeforeLine);
	}

	[TestMethod]
	public void TestSpelledKeepNoNeedNamesIsKeptAsWritten()
	{
		// StrongObjectPtr.h: keep StrongObjectPtrTemplates.h at line 8 as the mapped implementation, with no need naming it
		IWYUInfo info = Info("D:/Mod/Public/UObject/StrongObjectPtr.h");
		info.Includes.Add(new() { Printable = "UObject/StrongObjectPtrTemplates.h", Full = "D:/Mod/Public/UObject/StrongObjectPtrTemplates.h", Line = 8, Reasons = ["public mapping implementation"] });
		info.Includes.Add(new() { Printable = "Carrier.h", Full = "D:/Mod/Public/Carrier.h", Reasons = ["carrier"] });
		IWYUFile.UseNeeds(info, [new() { Printable = "Templates/EnableIf.h", Full = "D:/Mod/Public/Templates/EnableIf.h" }]);
		CollectionAssert.AreEqual(new[] { "D:/Mod/Public/Templates/EnableIf.h", "D:/Mod/Public/UObject/StrongObjectPtrTemplates.h" }, info.Includes.Select(include => include.Full).ToArray());
		CollectionAssert.AreEqual(new[] { "D:/Mod/Public/UObject/StrongObjectPtrTemplates.h" }, info.KeptAsWritten!.ToArray());
	}

	[TestMethod]
	public void TestNeedTheCoveringAddDeliversDoesNotPrecedeIt()
	{
		// VSymBlock.cpp: the record adds Eigen/SparseCholesky covering SparseCore, and Core is written before SparseCore. UseNeeds orders Core before the
		// add in SparseCore's place, but the add's own closure enters Core ahead of SparseCore, so the add does not bound Core
		const string Core = "D:/TP/Eigen/Core";
		const string SparseCore = "D:/TP/Eigen/SparseCore";
		const string SparseCholesky = "D:/TP/Eigen/SparseCholesky";
		const string Other = "D:/Mod/Public/Other.h";
		IWYUInfo info = Info("D:/Mod/Private/VSymBlock.cpp");
		info.Includes.Add(new() { Printable = "Eigen/SparseCholesky", Full = SparseCholesky, System = true, CoverageProviders = [SparseCore] });
		IWYUFile.UseNeeds(info, [new() { Printable = "Eigen/Core", Full = Core, System = true, RequiredBeforeLine = 30, Before = [SparseCore] },
			new() { Printable = "Other.h", Full = Other, Before = [SparseCore] }]);
		IWYUIncludeEntry core = info.Includes.Single(include => include.Full == Core);
		IWYUIncludeEntry other = info.Includes.Single(include => include.Full == Other);
		CollectionAssert.AreEqual(new[] { SparseCholesky }, core.Before);
		CollectionAssert.AreEqual(new[] { SparseCholesky }, core.CoveringBefore);
		info.Includes.Single(include => include.Full == SparseCholesky).UnrecordedSeenClosure = ([Core, SparseCore], []);
		IWYUMode.DropCoveringBeforesDelivered(info);
		Assert.AreEqual(0, core.Before.Length);
		// Other.h, which the add's closure does not enter, still precedes it
		CollectionAssert.AreEqual(new[] { SparseCholesky }, other.Before);

		// A need the record orders before the add itself keeps that order even when the add delivers it
		info = Info("D:/Mod/Private/VSymBlock.cpp");
		info.Includes.Add(new() { Printable = "Eigen/SparseCholesky", Full = SparseCholesky, System = true, CoverageProviders = [SparseCore] });
		IWYUFile.UseNeeds(info, [new() { Printable = "Eigen/Core", Full = Core, System = true, Before = [SparseCore, SparseCholesky] }]);
		core = info.Includes.Single(include => include.Full == Core);
		Assert.AreEqual(0, core.CoveringBefore.Length);
		info.Includes.Single(include => include.Full == SparseCholesky).UnrecordedSeenClosure = ([Core, SparseCore], []);
		IWYUMode.DropCoveringBeforesDelivered(info);
		CollectionAssert.AreEqual(new[] { SparseCholesky }, core.Before);
	}

	[TestMethod]
	public void TestKeptIncludeCoveringNeedsSuppliesThem()
	{
		// WindowsOpenGLFunctions.h: the record adds Windows/WindowsOpenGLThirdParty.h for the demands on glcorearb.h and glext.h, which no need names
		IWYUInfo info = Info("D:/Mod/Public/Windows/WindowsOpenGLFunctions.h");
		info.Includes.Add(new() { Printable = "Windows/WindowsOpenGLThirdParty.h", Full = "D:/Mod/Public/Windows/WindowsOpenGLThirdParty.h", CoverageProviders = ["D:/GL/glcorearb.h", "D:/GL/glext.h"] });
		info.Includes.Add(new() { Printable = "Carrier.h", Full = "D:/Mod/Public/Carrier.h" });
		IWYUFile.UseNeeds(info, [new() { Printable = "HAL/PlatformCrt.h", Full = "D:/Mod/Public/HAL/PlatformCrt.h", Before = ["D:/GL/glext.h"] },
			new() { Printable = "GL/glcorearb.h", Full = "D:/GL/glcorearb.h", System = true, RequiredBeforeLine = 40 },
			new() { Printable = "GL/glext.h", Full = "D:/GL/glext.h", System = true, RequiredBeforeLine = 30, AfterLine = 5 }]);
		CollectionAssert.AreEqual(new[] { "D:/Mod/Public/HAL/PlatformCrt.h", "D:/Mod/Public/Windows/WindowsOpenGLThirdParty.h" }, info.Includes.Select(include => include.Full).ToArray());
		CollectionAssert.AreEqual(new[] { "D:/Mod/Public/Windows/WindowsOpenGLThirdParty.h" }, info.Includes[0].Before);
		Assert.AreEqual(30, info.Includes[1].RequiredBeforeLine);
		Assert.AreEqual(5, info.Includes[1].AfterLine);
		Assert.IsNull(info.KeptAsWritten);

		// A provider the file includes itself stays as written, and the add still supplies the other
		info = Info("D:/Mod/Public/Windows/WindowsOpenGLFunctions.h");
		info.Includes.Add(new() { Printable = "Windows/WindowsOpenGLThirdParty.h", Full = "D:/Mod/Public/Windows/WindowsOpenGLThirdParty.h", CoverageProviders = ["D:/GL/glcorearb.h", "D:/GL/glext.h"] });
		info.Includes.Add(new() { Printable = "GL/glext.h", Full = "D:/GL/glext.h", System = true, Line = 12 });
		IWYUFile.UseNeeds(info, [new() { Printable = "GL/glcorearb.h", Full = "D:/GL/glcorearb.h", System = true }, new() { Printable = "GL/glext.h", Full = "D:/GL/glext.h", System = true }]);
		CollectionAssert.AreEquivalent(new[] { "D:/GL/glext.h", "D:/Mod/Public/Windows/WindowsOpenGLThirdParty.h" }, info.Includes.Select(include => include.Full).ToArray());

		// ImGuiImplementation.cpp: the record adds both UnrealImGui.h, covering imgui.h, and imgui.h itself for the use at line 28; imgui.h is written
		// and UnrealImGui.h, covering nothing else and needed by nothing, is not
		info = Info("D:/Mod/Private/ImGuiImplementation.cpp");
		info.Includes.Add(new() { Printable = "UnrealImGui.h", Full = "D:/Mod/Public/UnrealImGui.h", CoverageProviders = ["D:/ImGui/imgui.h"] });
		info.Includes.Add(new() { Printable = "imgui.h", Full = "D:/ImGui/imgui.h", RequiredBeforeLine = 28 });
		IWYUFile.UseNeeds(info, [new() { Printable = "imgui.h", Full = "D:/ImGui/imgui.h", RequiredBeforeLine = 28 }]);
		CollectionAssert.AreEqual(new[] { "D:/ImGui/imgui.h" }, info.Includes.Select(include => include.Full).ToArray());
		Assert.AreEqual(28, info.Includes[0].RequiredBeforeLine);

		// CEFTextInputMethodContext.h: CoreFwd.h is added for uses inside "#if WITH_CEF3 && !PLATFORM_LINUX" (line 7) and covers HAL/Platform.h, which
		// that #if itself needs unconditionally; the add takes the need's unconditional placement
		info = Info("D:/Mod/Private/CEF/CEFTextInputMethodContext.h");
		info.Includes.Add(new() { Printable = "CoreFwd.h", Full = "D:/Core/CoreFwd.h", RequiredBeforeLine = 7, ConditionLines = [7], CoverageProviders = ["D:/Core/HAL/Platform.h"] });
		IWYUFile.UseNeeds(info, [new() { Printable = "HAL/Platform.h", Full = "D:/Core/HAL/Platform.h", RequiredBeforeLine = 7 },
			new() { Printable = "Inner.h", Full = "D:/Core/Inner.h", RequiredBeforeLine = 19, ConditionLines = [7] }]);
		CollectionAssert.AreEquivalent(new[] { "D:/Core/CoreFwd.h", "D:/Core/Inner.h" }, info.Includes.Select(include => include.Full).ToArray());
		IWYUIncludeEntry coreFwd = info.Includes.Single(include => include.Full == "D:/Core/CoreFwd.h");
		Assert.AreEqual(0, coreFwd.ConditionLines.Length);
		Assert.AreEqual(0, coreFwd.ConditionChains.Length);

		// Covering a need under another branch keeps only the common outer condition and both branches
		info = Info("D:/Mod/Private/CEF/CEFTextInputMethodContext.h");
		info.Includes.Add(new() { Printable = "CoreFwd.h", Full = "D:/Core/CoreFwd.h", ConditionLines = [5, 7], CoverageProviders = ["D:/Core/HAL/Platform.h"] });
		IWYUFile.UseNeeds(info, [new() { Printable = "HAL/Platform.h", Full = "D:/Core/HAL/Platform.h", ConditionLines = [5, 20] }]);
		CollectionAssert.AreEqual(new[] { 5 }, info.Includes[0].ConditionLines);
		Assert.AreEqual(2, info.Includes[0].ConditionChains.Length);
	}

	[TestMethod]
	public void TestIncludeThroughADefineKeptAsWrittenIsNeverAddedSpelledOut()
	{
		// PlatformCryptoContextIncludes.h: line 5 is #include PLATFORM_ENCRYPTION_CONTEXT_HEADER, which the record sees and keeps as EncryptionContextOpenSSL.h
		IWYUInfo info = Info("D:/Mod/Public/PlatformCryptoContextIncludes.h");
		info.Includes.Add(new() { Printable = "EncryptionContextOpenSSL.h", Full = "D:/Mod/Public/EncryptionContextOpenSSL.h", Line = 5, Reasons = ["exported include"] });
		info.IncludesSeenInFile.Add(new() { Printable = "EncryptionContextOpenSSL.h", Full = "D:/Mod/Public/EncryptionContextOpenSSL.h", Line = 5 });
		IWYUFile.UseNeeds(info, []);
		CollectionAssert.AreEqual(new[] { "D:/Mod/Public/EncryptionContextOpenSSL.h" }, info.KeptAsWritten!.ToArray());

		Dictionary<string, string> addPaths = new() { ["\"EncryptionContextOpenSSL.h\""] = "D:/Mod/Public/EncryptionContextOpenSSL.h", ["\"Other.h\""] = "D:/Mod/Public/Other.h" };
		SortedSet<string> includesToAdd = [.. addPaths.Keys];
		IWYUMode.RemoveAddsSeenOnLine(includesToAdd, addPaths, info.IncludesSeenInFile, 4);
		CollectionAssert.AreEqual(addPaths.Keys.Order(StringComparer.Ordinal).ToArray(), includesToAdd.ToArray());
		IWYUMode.RemoveAddsSeenOnLine(includesToAdd, addPaths, info.IncludesSeenInFile, 5);
		CollectionAssert.AreEqual(new[] { "\"Other.h\"" }, includesToAdd.ToArray());
	}

	[TestMethod]
	public void TestPolicyKeptWrappersStayBesideTheNeedTheyCarry()
	{
		// ZenServerHttp.cpp: [policy] keeps of the opener at line 9 and the closer at line 21; the need the opener carries is no reason to drop either
		IWYUInfo info = Info("D:/Mod/Private/Server.cpp");
		info.Includes.Add(new() { Printable = "Open/AllowTypes.h", Full = "D:/Mod/Public/Open/AllowTypes.h", Line = 9, Reasons = ["[policy]"] });
		info.Includes.Add(new() { Printable = "Open/HideTypes.h", Full = "D:/Mod/Public/Open/HideTypes.h", Line = 21, Reasons = ["[policy]"] });
		IWYUFile.UseNeeds(info, [new() { Printable = "Inner/AllowTypes.h", Full = "D:/Mod/Public/Inner/AllowTypes.h", RequiredBeforeLine = 17 }, new() { Printable = "Open/AllowTypes.h", Full = "D:/Mod/Public/Open/AllowTypes.h" }]);
		CollectionAssert.AreEqual(new[] { "D:/Mod/Public/Inner/AllowTypes.h", "D:/Mod/Public/Open/AllowTypes.h", "D:/Mod/Public/Open/HideTypes.h" }, info.Includes.Select(include => include.Full).ToArray());
		CollectionAssert.AreEqual(new[] { "[policy]" }, info.Includes[1].Reasons.ToArray());
		CollectionAssert.AreEqual(new[] { "D:/Mod/Public/Open/HideTypes.h" }, info.KeptAsWritten!.ToArray());
	}

	[TestMethod]
	public void TestNeedThroughAKeptSpellingAboveItsUseIsDelivered()
	{
		// CurlHttpClient.cpp: the opener needed at line 38 is entered by the kept opener spelled at line 36, so it is not inserted
		IWYUInfo cpp = Info("CurlHttpClient.cpp");
		IWYUInfo outer = Info("Open/AllowTypes.h");
		IWYUInfo inner = Info("Inner/AllowTypes.h");
		cpp.Includes.Add(new() { Printable = "Open/AllowTypes.h", Full = outer.File, Line = 36, Reasons = ["[policy]"] });
		IWYUIncludeEntry seenOuter = Sees(cpp, outer, "Open/AllowTypes.h");
		seenOuter.Line = 36;
		outer.SeenTransitiveIncludes = [inner.File];
		IWYUFile.UseNeeds(cpp, [new() { Printable = "Inner/AllowTypes.h", Full = inner.File, RequiredBeforeLine = 38 }]);
		Assert.IsTrue(cpp.KeptAsWritten!.Contains(outer.File));
		Assert.IsTrue(IWYUMode.IsDeliveredByKeptSpelling(cpp.IncludesSeenInFile, inner.File, 38, _ => false));
		Assert.IsFalse(IWYUMode.IsDeliveredByKeptSpelling(cpp.IncludesSeenInFile, inner.File, 38, index => index == 35));
	}

	[TestMethod]
	public void TestRewrittenHeaderNoLongerSuppliesTheIncludesItRemoves()
	{
		IWYUInfo layer = Info("CustomizableUIPreviewLayer.h");
		IWYUInfo types = Info("CustomizablePropertyTypes.h");
		IWYUInfo variant = Info("TVariant.h");
		Sees(layer, types, "CustomizablePropertyTypes.h");
		layer.Includes.Add(new() { Full = types.File, Printable = "CustomizablePropertyTypes.h", Resolved = types });
		Sees(types, variant, "Misc/TVariant.h");
		types.Projected = true;

		HashSet<string> seen = [];
		IWYUMode.CalculateTransitive(layer, layer, seen, [], true, true);
		CollectionAssert.Contains(seen.ToArray(), types.File);
		CollectionAssert.DoesNotContain(seen.ToArray(), variant.File);
		IWYUMode.CalculateTransitive(types, types, types.SeenTransitiveIncludes, types.SeenTransitiveForwardDeclarations, true, true);
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(layer, variant.File, false));
		Assert.IsFalse(Carry(layer, variant.File, false).Kept);

		types.RecommendedIncludePaths.Add(variant.File);
		seen.Clear();
		IWYUMode.CalculateTransitive(layer, layer, seen, [], true, true);
		CollectionAssert.Contains(seen.ToArray(), variant.File);
		types.SeenTransitiveIncludes.Clear();
		IWYUMode.CalculateTransitive(types, types, types.SeenTransitiveIncludes, types.SeenTransitiveForwardDeclarations, true, true);
		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(layer, variant.File, false));
		Assert.IsTrue(Carry(layer, variant.File, false).Kept);
	}

	[TestMethod]
	public void TestSeenCarrierSuppliesWhatItsRewriteAdds()
	{
		IWYUInfo consumer = Info("Consumer.h");
		IWYUInfo carrier = Info("Carrier.h");
		IWYUInfo utils = Info("VerseInteropUtils.h");
		Sees(consumer, carrier, "Carrier.h");
		IWYUIncludeEntry added = new() { Full = utils.File, Printable = "VerseInteropUtils.h", Resolved = utils };
		carrier.Includes.Add(added);
		carrier.RecommendedIncludePaths.Add(added.Full);

		Assert.IsFalse(Carry(consumer, utils.File, false).Kept);
		carrier.Projected = true;
		(SortedSet<string> includes, _, bool kept) = Carry(consumer, utils.File, false);
		Assert.IsTrue(kept);
		CollectionAssert.AreEqual(new[] { "\"Carrier.h\"" }, includes.ToArray());
	}

	[TestMethod]
	public void TestRewrittenHeaderSuppliesTheForwardDeclarationsItAdds()
	{
		IWYUInfo consumer = Info("Consumer.h");
		IWYUInfo carrier = Info("Carrier.h");
		Sees(consumer, carrier, "Carrier.h");
		carrier.ForwardDeclarations.Add(new() { Printable = "class UWidget;", Present = false, Providers = [] });

		HashSet<string> forwards = [];
		IWYUMode.CalculateTransitive(carrier, carrier, [], forwards, true, true);
		Assert.AreEqual(0, forwards.Count);
		Assert.IsFalse(Carry(consumer, "class UWidget;", true).Kept);

		carrier.Projected = true;
		IWYUMode.CalculateTransitive(carrier, carrier, [], forwards, true, true);
		CollectionAssert.Contains(forwards.ToArray(), "class UWidget;");
		Assert.IsTrue(Carry(consumer, "class UWidget;", true).Kept);
	}

	private static readonly string[] s_hiredGuardModule =
	[
		"// Copyright Epic Games, Inc. All Rights Reserved.",
		"",
		"#include \"HiredGuardCommandsModule.h\"",
		"#include \"Modules/ModuleManager.h\"",
		"#include \"Characters.fort_character.gen.h\"",
		"#include \"HiredGuardCommands.HiredGuardCommands.gen.ipp\"",
		"",
		"#define LOCTEXT_NAMESPACE \"FCompanionAIModule\"",
	];

	[TestMethod]
	public void TestGeneratedSourceIncludeLine()
	{
		Dictionary<string, int> spelled = new() { ["d:/p/HiredGuardCommands.HiredGuardCommands.gen.ipp"] = 6 };
		Assert.AreEqual(6, IWYUMode.GetGeneratedSourceIncludeLine(s_hiredGuardModule, spelled, "d:/p/HiredGuardCommands.HiredGuardCommands.gen.ipp"));
		Assert.AreEqual(0, IWYUMode.GetGeneratedSourceIncludeLine(s_hiredGuardModule, spelled, "d:/p/Other.gen.ipp"));

		string[] cpp =
		[
			"#include \"Foo.h\"",
			"#include \"Bar.h\"",
			"  #  include UE_INLINE_GENERATED_CPP_BY_NAME( Foo )",
		];
		Assert.AreEqual(3, IWYUMode.GetGeneratedSourceIncludeLine(cpp, new Dictionary<string, int>(), "d:/p/Foo.gen.cpp"));
		Assert.AreEqual(0, IWYUMode.GetGeneratedSourceIncludeLine(cpp, new Dictionary<string, int>(), "d:/p/FooBar.gen.cpp"));
	}

	[TestMethod]
	public void TestIncludeTheGeneratedSourceNeedsGoesAboveIt()
	{
		IWYUInfo cpp = Info("HiredGuardCommandsModule.cpp");
		IWYUInfo header = Info("HiredGuardCommandsModule.h");
		IWYUInfo moduleManager = Info("ModuleManager.h");
		IWYUInfo statics = Info("VerseInteropStatics.h");
		string ipp = "d:/p/HiredGuardCommands.HiredGuardCommands.gen.ipp";
		cpp.Includes.Add(new() { Full = header.File, Printable = "HiredGuardCommandsModule.h", Resolved = header });
		cpp.Includes.Add(new() { Full = statics.File, Printable = "VerseInteropStatics.h", Resolved = statics });
		cpp.Includes.Add(new() { Full = moduleManager.File, Printable = "Modules/ModuleManager.h", Resolved = moduleManager });
		cpp.Includes.Add(new() { Full = ipp, Printable = "HiredGuardCommands.HiredGuardCommands.gen.ipp" });
		Dictionary<string, int> spelled = new() { [header.File] = 3, [moduleManager.File] = 4, [ipp] = 6 };

		Assert.IsNull(IWYUMode.GetGeneratedSourceRequiredLines(cpp, s_hiredGuardModule, spelled));

		cpp.GeneratedSourceNeeds = new() { [statics.File] = ipp };
		Dictionary<string, int>? required = IWYUMode.GetGeneratedSourceRequiredLines(cpp, s_hiredGuardModule, spelled);
		Assert.IsNotNull(required);
		Assert.AreEqual(1, required.Count);
		Assert.AreEqual(6, required[statics.File]);
		Assert.AreEqual(3, IWYUMode.GetRequiredIncludeAnchor(s_hiredGuardModule, required[statics.File]));

		moduleManager.SeenTransitiveIncludes.Add(statics.File);
		required = IWYUMode.GetGeneratedSourceRequiredLines(cpp, s_hiredGuardModule, spelled);
		Assert.IsNotNull(required);
		Assert.AreEqual(1, required.Count);
		Assert.AreEqual(6, required[moduleManager.File]);
	}

	private static readonly string[] s_pyUtils =
	[
		"// Copyright Epic Games, Inc. All Rights Reserved.",
		"",
		"#include \"FNPyUtils.h\"",
		"",
		"#if !UE_BUILD_SHIPPING",
		"",
		"#include \"Components/ActorComponent.h\"",
		"#include \"Engine/Engine.h\"",
		"",
		"UWorld* UFNPyUtils::FindGameWorld()",
		"{",
		"	return GEngine ? GEngine->GetCurrentPlayWorld() : nullptr;",
		"}",
		"",
		"#endif",
	];

	[TestMethod]
	public void TestIncludeInTheBlockHoldingAllCodeExcusesAnAddedInclude()
	{
		int[] blocks = IWYUMode.GetConditionalBlocks(s_pyUtils, out List<int> parents);
		CollectionAssert.AreEqual(new[] { 0, 0 }, parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(s_pyUtils, blocks, parents);
		Assert.AreEqual(1, codeBlock);
		Assert.AreEqual(1, blocks[7]);
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(blocks[7], 0, false, codeBlock, parents));
		Assert.IsTrue(IWYUMode.IsSameOrNestedBlock(codeBlock, blocks[7], parents));

		string[] codeAfter = [.. s_pyUtils, "void Foo() {}"];
		blocks = IWYUMode.GetConditionalBlocks(codeAfter, out parents);
		codeBlock = IWYUMode.GetCodeEnclosingBlock(codeAfter, blocks, parents);
		Assert.AreEqual(0, codeBlock);
		Assert.IsFalse(IWYUMode.ExcusesFromBlock(blocks[7], 0, false, codeBlock, parents));
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(0, blocks[7], true, codeBlock, parents));
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(blocks[7], blocks[6], true, codeBlock, parents));

		string[] nested = [.. s_pyUtils[..14], "#if WITH_EDITOR", "void Bar() {}", "#endif", "#endif"];
		blocks = IWYUMode.GetConditionalBlocks(nested, out parents);
		CollectionAssert.AreEqual(new[] { 0, 0, 1 }, parents);
		Assert.AreEqual(2, blocks[15]);
		codeBlock = IWYUMode.GetCodeEnclosingBlock(nested, blocks, parents);
		Assert.AreEqual(1, codeBlock);
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(blocks[7], 0, false, codeBlock, parents));
		Assert.IsFalse(IWYUMode.ExcusesFromBlock(2, 0, false, codeBlock, parents));

		string[] commentsOnly = ["// c", "#if X", "/* a", "b */", "#endif"];
		blocks = IWYUMode.GetConditionalBlocks(commentsOnly, out parents);
		Assert.AreEqual(0, IWYUMode.GetCodeEnclosingBlock(commentsOnly, blocks, parents));
	}

	private static readonly string[] s_analyticsStats =
	[
		"// Copyright Epic Games, Inc. All Rights Reserved.",
		"",
		"#pragma once",
		"",
		"#include \"Containers/UnrealString.h\"",
		"#include \"Misc/Build.h\"",
		"",
		"#define ENABLE_ANALYTICS_AUTO_SCOPE (UE_SERVER && ENABLE_STATNAMEDEVENTS && PLATFORM_USES_ANSI_STRING_FOR_EXTERNAL_PROFILING)",
		"",
		"#if GAME_ANALYTICS_PERF_TRACKING_ENABLED",
		"",
		"#include \"Containers/Ticker.h\"",
		"#include \"Misc/OutputDeviceFile.h\"",
		"",
		"struct FGameAnalyticsPerfTracker : FTSTickerObjectBase",
		"{",
		"};",
		"",
		"#endif",
	];

	[TestMethod]
	public void TestIncludeOutsideEveryConditionalIsNotExcusedByTheBlockHoldingAllCode()
	{
		int[] blocks = IWYUMode.GetConditionalBlocks(s_analyticsStats, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(s_analyticsStats, blocks, parents);
		Assert.AreEqual(1, codeBlock);
		int topLevel = blocks[4];
		int ticker = blocks[11];
		Assert.AreEqual(0, topLevel);
		Assert.AreEqual(1, ticker);
		Assert.IsFalse(IWYUMode.ExcusesFromBlock(ticker, topLevel, true, codeBlock, parents));
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(topLevel, ticker, true, codeBlock, parents));
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(topLevel, topLevel, true, codeBlock, parents));
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(ticker, topLevel, false, codeBlock, parents));

		string[] nested = [.. s_analyticsStats[..13], "#if WITH_EDITOR", "struct FInner {};", "#endif", "#endif"];
		blocks = IWYUMode.GetConditionalBlocks(nested, out parents);
		codeBlock = IWYUMode.GetCodeEnclosingBlock(nested, blocks, parents);
		Assert.AreEqual(2, codeBlock);
		Assert.IsFalse(IWYUMode.ExcusesFromBlock(2, blocks[11], true, codeBlock, parents));
		Assert.IsFalse(IWYUMode.ExcusesFromBlock(2, 0, true, codeBlock, parents));
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(blocks[11], 0, false, codeBlock, parents));
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(0, blocks[11], true, codeBlock, parents));
	}

	private static readonly string[] s_delilahShop =
	[
		"// Copyright Epic Games, Inc. All Rights Reserved.",
		"",
		"#pragma once",
		"",
		"#include \"Containers/Set.h\"",
		"#include \"Containers/Ticker.h\"",
		"#include \"Delegates/Delegate.h\"",
		"#include \"Internationalization/Text.h\"",
		"#include \"McpQueryResult.h\"",
		"#include \"Misc/DateTime.h\"",
		"#include \"Misc/Optional.h\"",
		"#include \"Templates/SharedPointer.h\"",
		"#include \"UObject/WeakObjectPtrTemplates.h\"",
		"",
		"#if !UE_BUILD_SHIPPING",
		"#include \"McpProfileMockContainer.h\"",
		"#endif",
		"",
		"#include \"FortDelilahShop.generated.h\"",
		"",
		"class IConsoleVariable;",
		"class UFortMcpProfileCommonCore;",
		"struct FStorefrontOffer;",
		"",
	];

	private static List<string> UnplacedAfterInsertingForwards(IReadOnlyList<string> lines, int lastSeenIncludeBeforeCode, params string[] forwards)
	{
		List<string> newLines = [.. lines];
		IWYUMode.InsertForwardDeclarations(newLines, lastSeenIncludeBeforeCode, -1, forwards);
		int firstCodeLine = IWYUMode.GetFirstCodeLine(newLines);
		int[] blocks = IWYUMode.GetConditionalBlocks(newLines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(newLines, blocks, parents);
		List<string> unplaced = [];
		for (int line = 1; line <= newLines.Count; ++line)
		{
			if (newLines[line - 1].StartsWith("#include", System.StringComparison.Ordinal) && (line >= firstCodeLine || !IWYUMode.IsSameOrNestedBlock(codeBlock, blocks[line - 1], parents)))
			{
				unplaced.Add(newLines[line - 1]);
			}
		}
		return unplaced;
	}

	private static int ForwardDeclarationAnchor(IReadOnlyList<string> lines)
	{
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		return IWYUMode.GetForwardDeclarationAnchor(lines, blocks, IWYUMode.GetBraceDepths(lines), IWYUMode.GetFirstCodeLine(lines), IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents));
	}

	[TestMethod]
	public void TestAddedForwardDeclarationsGoBelowTheGeneratedHeader()
	{
		string[] shop = [.. s_delilahShop, "UCLASS()", "class UFortDelilahShop : public UObject", "{", "};"];
		int firstCodeLine = IWYUMode.GetFirstCodeLine(shop);
		Assert.AreEqual(s_delilahShop.Length + 1, firstCodeLine);
		int anchor = ForwardDeclarationAnchor(shop);
		Assert.AreEqual(18, anchor);

		CollectionAssert.AreEqual(new[] { "#include \"McpProfileMockContainer.h\"" }, UnplacedAfterInsertingForwards(shop, System.Math.Max(12, anchor), "struct FMcpQueryResult;"));
		CollectionAssert.AreEqual(new[] { "#include \"McpProfileMockContainer.h\"" }, UnplacedAfterInsertingForwards(shop, 12, "struct FMcpQueryResult;"));

		string[] noInclude = ["#pragma once", "#if X", "#include \"A.h\"", "#endif", "class FFoo;"];
		Assert.AreEqual(3, ForwardDeclarationAnchor(noInclude));
		string[] belowForward = ["#pragma once", "class FFoo;", "#include \"A.h\""];
		Assert.AreEqual(2, ForwardDeclarationAnchor(belowForward));
		string[] none = ["#pragma once", "void Foo();", "#include \"A.h\""];
		Assert.AreEqual(-1, ForwardDeclarationAnchor(none));
	}

	private static readonly string[] s_cellTransformer =
	[
		"// Copyright Epic Games, Inc. All Rights Reserved.",
		"",
		"#pragma once",
		"",
		"#include \"CoreMinimal.h\"",
		"#if WITH_EDITOR",
		"#include \"FNCellTransformerInstance.h\"",
		"#endif",
		"#include \"WorldPartition/WorldPartitionRuntimeCellTransformer.h\"",
		"",
		"#include \"FNCellTransformer.generated.h\"",
		"",
		"UCLASS(MinimalAPI, EditInlineNew)",
		"class UFNCellTransformer : public UWorldPartitionRuntimeCellTransformer",
		"{",
		"	GENERATED_BODY()",
		"};",
	];

	[TestMethod]
	public void TestForwardDeclarationsAddedBelowAConditionalKeepTheNextPassExcused()
	{
		int anchor = ForwardDeclarationAnchor(s_cellTransformer);
		Assert.AreEqual(10, anchor);

		string[] forwards = ["class AActor;", "class ULevel;", "template <typename T> class TSubclassOf;"];
		CollectionAssert.AreEqual(new[] { "#include \"FNCellTransformerInstance.h\"" }, UnplacedAfterInsertingForwards(s_cellTransformer, System.Math.Max(4, anchor), forwards));
		CollectionAssert.Contains(UnplacedAfterInsertingForwards(s_cellTransformer, 4, forwards), "#include \"WorldPartition/WorldPartitionRuntimeCellTransformer.h\"");
	}

	private static readonly string[] s_dynamicXpTests =
	[
		"// Copyright Epic Games, Inc. All Rights Reserved.",
		"",
		"#include \"FortDynamicXpTests.h\"",
		"",
		"#if WITH_DEV_AUTOMATION_TESTS",
		"#if WITH_SERVER_CODE",
		"",
		"#include \"DynamicXp/FortDynamicXpCalculatorData.h\"",
		"#include \"Misc/AutomationTest.h\"",
		"",
		"IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFortDynamicXpTest, \"Fort.DynamicXp\", EAutomationTestFlags::EngineFilter)",
		"bool FFortDynamicXpTest::RunTest(const FString& Parameters)",
		"{",
		"	return IDynamicXpDistributorInterface::Get() != nullptr;",
		"}",
		"",
		"#endif",
		"#endif",
	];

	// The excuse UpdateFile gives an added include with no required line through a carrier spelled in the file
	private static bool SpelledCarrierExcusesAnAddedInclude(string[] lines, string carrier)
	{
		int firstCodeLine = IWYUMode.GetFirstCodeLine(lines);
		int includeBlockCodeLine = IWYUMode.GetIncludeBlockCodeLine(lines, lines, firstCodeLine);
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		Dictionary<string, int> spelled = [];
		for (int line = 1; line <= lines.Length; ++line)
		{
			if (lines[line - 1].StartsWith("#include", System.StringComparison.Ordinal))
			{
				spelled[lines[line - 1]] = line;
			}
		}
		int addedBlock = IWYUMode.GetAddedIncludeBlock(spelled, blocks, includeBlockCodeLine);
		int carrierLine = spelled[carrier];
		return IWYUMode.IsPlacedAboveRequiredLine(0, carrierLine, 0, includeBlockCodeLine)
			&& IWYUMode.ExcusesFromBlock(blocks[carrierLine - 1], IWYUMode.GetAddedIncludeBlock(lines, blocks, parents, 0, addedBlock), false, codeBlock, parents);
	}

	[TestMethod]
	public void TestForwardDeclarationsAddedToCodeInAConditionalKeepTheNextPassExcused()
	{
		const string Carrier = "#include \"DynamicXp/FortDynamicXpCalculatorData.h\"";
		Assert.IsTrue(SpelledCarrierExcusesAnAddedInclude(s_dynamicXpTests, Carrier));

		int anchor = ForwardDeclarationAnchor(s_dynamicXpTests);
		Assert.AreEqual(8, anchor);
		List<string> rewritten = [.. s_dynamicXpTests];
		IWYUMode.InsertForwardDeclarations(rewritten, System.Math.Max(2, anchor), -1, ["class IDynamicXpDistributorInterface;"]);

		string[] secondPass = [.. rewritten];
		Assert.AreEqual(IWYUMode.GetFirstCodeLine(s_dynamicXpTests) + rewritten.Count - s_dynamicXpTests.Length, IWYUMode.GetFirstCodeLine(secondPass));
		int[] blocks = IWYUMode.GetConditionalBlocks(secondPass, out List<int> parents);
		Assert.AreEqual(IWYUMode.GetCodeEnclosingBlock(s_dynamicXpTests, IWYUMode.GetConditionalBlocks(s_dynamicXpTests, out List<int> firstParents), firstParents), IWYUMode.GetCodeEnclosingBlock(secondPass, blocks, parents));
		Assert.IsTrue(SpelledCarrierExcusesAnAddedInclude(secondPass, Carrier));
		Assert.AreEqual(0, UnplacedAfterInsertingForwards(s_dynamicXpTests, System.Math.Max(2, anchor), "class IDynamicXpDistributorInterface;").Count);

		string[] noIncludeInBlock = ["#include \"A.h\"", "", "#if WITH_FOO", "void Foo();", "#endif"];
		Assert.AreEqual(2, ForwardDeclarationAnchor(noIncludeInBlock));
	}

	[TestMethod]
	public void TestSeenMatchingHeaderExcusesWhatItsClosureReaches()
	{
		IWYUInfo cpp = Info("LFNContentModerationDebugDraw.cpp");
		cpp.IsCpp = true;
		IWYUInfo header = Info("LFNContentModerationDebugDraw.h");
		IWYUInfo moderation = Info("LFNContentModeration.h");
		IWYUIncludeEntry seenHeader = Sees(cpp, header, "Debug/LFNContentModerationDebugDraw.h");
		IWYUIncludeEntry moderationEntry = new() { Full = moderation.File, Printable = "LFNContentModeration.h", Resolved = moderation };
		cpp.Includes.Add(moderationEntry);
		Sees(header, moderation, "LFNContentModeration.h");

		Assert.AreSame(seenHeader, IWYUMode.FindSeenMatchingHeader(cpp));
		Assert.IsNull(IWYUMode.FindSeenMatchingHeader(header));
		CollectionAssert.AreEqual(new[] { moderationEntry }, IWYUMode.GetExcusingIncludes(cpp, false));
		cpp.SeenMatchingHeader = seenHeader;
		List<IWYUIncludeEntry> excusing = IWYUMode.GetExcusingIncludes(cpp, false);
		CollectionAssert.AreEqual(new[] { moderationEntry, seenHeader }, excusing);

		IWYUMode.CalculateTransitive(header, header, header.SeenTransitiveIncludes, header.SeenTransitiveForwardDeclarations, true, true);
		Assert.IsTrue(excusing.Exists(include => include != moderationEntry && IWYUMode.SeenClosureOf(include, false)?.Contains(moderation.File) == true));

		header.Projected = true;
		header.SeenTransitiveIncludes.Clear();
		IWYUMode.CalculateTransitive(header, header, header.SeenTransitiveIncludes, header.SeenTransitiveForwardDeclarations, true, true);
		Assert.IsFalse(IWYUMode.SeenClosureOf(seenHeader, false)!.Contains(moderation.File));

		cpp.Includes.Add(new() { Full = header.File, Printable = "lfncontentmoderationdebugdraw.h", Resolved = header });
		Assert.IsNull(IWYUMode.FindSeenMatchingHeader(cpp));
	}

	[TestMethod]
	public void TestSeenMatchingHeaderWithoutARecordGetsItsSeenClosure()
	{
		IWYUInfo cpp = Info("CorgiPersistenceHelpers.cpp");
		cpp.IsCpp = true;
		IWYUInfo playerState = Info("PlayerState.h");
		IWYUIncludeEntry seenHeader = Sees(cpp, null, "Persistence/CorgiPersistenceHelpers.h");
		seenHeader.UnrecordedIncludes = [new() { Full = playerState.File, Printable = "GameFramework/PlayerState.h", Resolved = playerState }];
		cpp.Includes.Add(new() { Full = playerState.File, Printable = "GameFramework/PlayerState.h", Resolved = playerState });

		cpp.SeenMatchingHeader = IWYUMode.FindSeenMatchingHeader(cpp);
		Assert.AreSame(seenHeader, cpp.SeenMatchingHeader);
		IWYUMode.CalculateUnrecordedSeenClosures(cpp, false);
		Assert.IsTrue(IWYUMode.SeenClosureOf(seenHeader, false)?.Contains(playerState.File) == true);
	}

	// The placement UpdateFile gives an add whose every use sits in the branches conditionLines open
	private static IWYUMode.ConditionalIncludePlacement PlaceConditionalAdd(string[] lines, int[] conditionLines, int requiredBeforeLine = 0)
	{
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		int includeBlockCodeLine = IWYUMode.GetIncludeBlockCodeLine(lines, lines, IWYUMode.GetFirstCodeLine(lines));
		IWYUMode.ConditionElement[]? chain = IWYUMode.GetConditionChain(lines, blocks, parents, codeBlock, conditionLines);
		Assert.IsNotNull(chain);
		Assert.AreNotEqual(0, chain.Length);
		Dictionary<string, IWYUMode.ConditionalIncludeBranch> branches = IWYUMode.GetConditionalIncludeBranches(lines, blocks, parents, codeBlock, includeBlockCodeLine);
		return IWYUMode.GetConditionalIncludePlacement(lines, blocks, parents, chain, branches, requiredBeforeLine, 0);
	}

	// The placement UpdateFile's planning gives such an add, through its stability check, or null when it does not write the add
	private static IWYUMode.ConditionalIncludePlacement? PlanConditionalAdd(string[] lines, int[] conditionLines, int requiredBeforeLine = 0)
	{
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		int includeBlockCodeLine = IWYUMode.GetIncludeBlockCodeLine(lines, lines, IWYUMode.GetFirstCodeLine(lines));
		IWYUMode.ConditionElement[]? chain = IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, conditionLines, [], out int lastConditionLine);
		Assert.IsNotNull(chain);
		Assert.AreNotEqual(0, chain.Length);
		Dictionary<string, IWYUMode.ConditionalIncludeBranch> branches = IWYUMode.GetConditionalIncludeBranches(lines, blocks, parents, codeBlock, includeBlockCodeLine);
		IWYUMode.GetLastConfigurationLineInFirstIncludeBlock(lines, out int firstIncludeBlockEnd);
		return IWYUMode.GetStableConditionalIncludePlacement(lines, blocks, parents, chain, branches, requiredBeforeLine, lastConditionLine, 0, firstIncludeBlockEnd);
	}

	// The text after writing the adds, the ones going after the first include block after old line index lastInclude
	private static string[] WriteConditionalAdds(string[] lines, int lastInclude, params (string Line, IWYUMode.ConditionalIncludePlacement Placement)[] adds)
	{
		List<string> result = [.. lines];
		foreach ((int anchor, List<string> added) in IWYUMode.GetConditionalIncludeLines(adds).OrderByDescending(pair => pair.Key == IWYUMode.AfterIncludeBlockAnchor ? lastInclude : pair.Key))
		{
			result.InsertRange((anchor == IWYUMode.AfterIncludeBlockAnchor ? lastInclude : anchor) + 1, added);
		}
		return [.. result];
	}

	// The add at addIndex of the written text sits in the branch its shifted condition lines select, so a second run places it in place
	private static void AssertConditionalAddStable(string[] written, int addIndex, int[] conditionLines)
	{
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(written, conditionLines);
		int[] blocks = IWYUMode.GetConditionalBlocks(written, out _);
		Assert.AreEqual(addIndex, placement.Anchor);
		Assert.AreEqual(blocks[addIndex], placement.Block);
		Assert.AreEqual(0, placement.Opened.Length);
	}

	// The add's condition is the file's own #ifndef X #define X default below the include block, so a group there would read X undefined
	[TestMethod]
	public void ConditionChainIsUnstableAboveItsMacroDefinition()
	{
		string[] lines =
		[
			"#pragma once",
			"#include \"Trace/Trace.h\"",
			"#ifndef ORATOR_TRACE_ENABLED",
			"\t#define ORATOR_TRACE_ENABLED (UE_TRACE_ENABLED && !IS_PROGRAM)",
			"#endif",
			"enum class EOratorEventType : uint8;",
			"#if ORATOR_TRACE_ENABLED",
			"void Trace(const FString& Text = FString());",
			"#endif",
		];
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(lines, [7]);
		Assert.AreEqual(IWYUMode.AfterIncludeBlockAnchor, placement.Anchor);
		Assert.IsFalse(IWYUMode.IsConditionChainStableFrom(lines, placement.Chain, 1, 7));
		Assert.IsTrue(IWYUMode.IsConditionChainStableFrom(lines, placement.Chain, 4, 7));
	}

	// RtAudio.h: the header's only include sits above the #if that holds all its code, so an add keeps the conditions enclosing just the code and
	// goes in after their own #ifs. A chain the uses share with its required line in a branch nested deeper goes into that branch above the line,
	// and one whose inner condition a #define below the group sets keeps that whole chain, going into its own branch, never a shorter chain
	[TestMethod]
	public void AddAboveTheBlockHoldingAllCodeKeepsTheConditionsOfThatBlock()
	{
		string[] lines =
		[
			"#pragma once",
			"",
			"#include \"AudioCaptureCore.h\"",
			"",
			"#if PLATFORM_MICROSOFT || PLATFORM_MAC",
			"#ifndef __RTAUDIO_H",
			"#define __RTAUDIO_H",
			"#if PLATFORM_WINDOWS",
			"#include \"Windows/WindowsHWrapper.h\"",
			"#ifndef __WINDOWS_DS__",
			"#define __WINDOWS_DS__",
			"#endif",
			"#elif PLATFORM_MICROSOFT",
			"#include \"Windows/WindowsHWrapper.h\"",
			"#endif",
			"typedef unsigned long RtAudioFormat;",
			"#if defined(__WINDOWS_DS__) || defined(__WINDOWS_WASAPI__)",
			"typedef HANDLE ThreadHandle;",
			"#include <windows.h>",
			"#endif",
			"#endif",
			"#endif",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		Assert.AreEqual(blocks[5], codeBlock);
		int includeBlockCodeLine = IWYUMode.GetIncludeBlockCodeLine(lines, lines, IWYUMode.GetFirstCodeLine(lines));
		int addedBlock = IWYUMode.GetAddedIncludeBlock(new Dictionary<string, int> { ["audiocapturecore.h"] = 3 }, blocks, includeBlockCodeLine);
		Assert.AreEqual(0, addedBlock);
		int chainBlock = IWYUMode.GetAddChainBlock(codeBlock, addedBlock, parents);
		Assert.AreEqual(0, chainBlock);
		Assert.AreEqual(codeBlock, IWYUMode.GetAddChainBlock(codeBlock, codeBlock, parents));
		Assert.IsTrue(IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, [5, 6], [], out _) is null or { Length: 0 }, "the conditions enclosing the code drop out for an add inside them");

		Dictionary<string, IWYUMode.ConditionalIncludeBranch> branches = IWYUMode.GetConditionalIncludeBranches(lines, blocks, parents, chainBlock, includeBlockCodeLine);
		IWYUMode.GetLastConfigurationLineInFirstIncludeBlock(lines, out int firstIncludeBlockEnd);
		IWYUMode.ConditionElement[]? apiChain = IWYUMode.GetAddConditionChain(lines, blocks, parents, chainBlock, [5, 6], [], out int apiLastConditionLine);
		Assert.AreEqual(2, apiChain?.Length);
		IWYUMode.ConditionalIncludePlacement? api = IWYUMode.GetStableOuterConditionalIncludePlacement(lines, blocks, parents, apiChain!, branches, 18, apiLastConditionLine, addedBlock, firstIncludeBlockEnd);
		Assert.IsNotNull(api);
		Assert.AreEqual(5, api.Anchor);
		Assert.AreEqual(blocks[5], api.Block);
		Assert.AreEqual(0, api.Opened.Length);

		IWYUMode.ConditionalIncludePlacement? apiForUse = IWYUMode.GetStableOuterConditionalIncludePlacement(lines, blocks, parents, apiChain!, branches, 18, apiLastConditionLine, addedBlock, firstIncludeBlockEnd, intoRequiredBranch: true);
		Assert.IsNotNull(apiForUse);
		Assert.AreEqual(16, apiForUse.Anchor, "line 18 sits in the defined(__WINDOWS_DS__) branch inside the chain");
		Assert.AreEqual(blocks[16], apiForUse.Block);
		Assert.AreEqual(api.Key, apiForUse.Key);
		Assert.AreEqual(0, apiForUse.Opened.Length);

		IWYUMode.ConditionElement[]? minChain = IWYUMode.GetAddConditionChain(lines, blocks, parents, chainBlock, [5, 6, 17], [], out int minLastConditionLine);
		Assert.AreEqual(3, minChain?.Length);
		Assert.IsNull(IWYUMode.GetStableConditionalIncludePlacement(lines, blocks, parents, minChain!, branches, 18, minLastConditionLine, addedBlock, firstIncludeBlockEnd), "the #define of __WINDOWS_DS__ lies between the group and its condition");
		IWYUMode.ConditionalIncludePlacement? min = IWYUMode.GetStableOuterConditionalIncludePlacement(lines, blocks, parents, minChain!, branches, 18, minLastConditionLine, addedBlock, firstIncludeBlockEnd);
		Assert.IsNotNull(min);
		Assert.AreEqual(IWYUMode.GetConditionChainKey(minChain!), min.Key, "never a shorter chain");
		Assert.AreEqual(16, min.Anchor);
		Assert.AreEqual(blocks[16], min.Block);
		Assert.AreEqual(0, min.Opened.Length);

		string[] written = WriteConditionalAdds(lines, 2, ("#include \"Windows/MinimalWindowsApi.h\"", apiForUse), ("#include \"Windows/MinWindows.h\"", min));
		int[] writtenBlocks = IWYUMode.GetConditionalBlocks(written, out List<int> writtenParents);
		int useBranch = Array.IndexOf(written, "#if defined(__WINDOWS_DS__) || defined(__WINDOWS_WASAPI__)");
		foreach (string add in new[] { "#include \"Windows/MinimalWindowsApi.h\"", "#include \"Windows/MinWindows.h\"" })
		{
			int index = Array.IndexOf(written, add);
			Assert.IsTrue(index > useBranch && index < Array.IndexOf(written, "typedef HANDLE ThreadHandle;"), add);
			Assert.AreEqual(writtenBlocks[useBranch], writtenBlocks[index], $"{add} sits in the branch of its use");
		}
		Assert.AreEqual(writtenBlocks[Array.IndexOf(written, "typedef unsigned long RtAudioFormat;")], IWYUMode.GetCodeEnclosingBlock(written, writtenBlocks, writtenParents));

		// The analyzer's chains for each use: one add per chain, the one holding the required line taking it; the other has its own branch's include
		List<(IWYUMode.ConditionElement[] Chain, int LastConditionLine)>? useChains = IWYUMode.GetAddConditionChains(lines, blocks, parents, chainBlock, [5, 6], [[5, 6, 8], [5, 6, 17]]);
		Assert.AreEqual(2, useChains?.Count);
		Assert.IsNull(IWYUMode.GetAddConditionChain(lines, blocks, parents, chainBlock, [5, 6], [[5, 6, 8], [5, 6, 17]], out _), "no one chain holds both uses");
		List<IWYUMode.ConditionalIncludePlacement>? placements = IWYUMode.GetConditionalAddPlacements(lines, blocks, parents, useChains!, branches, 18, addedBlock, firstIncludeBlockEnd, false);
		Assert.AreEqual(2, placements?.Count);
		Assert.AreEqual(16, placements![0].Anchor);
		Assert.AreEqual(3, placements[0].Chain.Length);
		Assert.AreEqual(3, placements[1].Chain.Length);
		Assert.AreEqual(0, placements[1].Opened.Length);
		Assert.AreEqual(blocks[7], placements[1].Block, "the other add goes into the PLATFORM_WINDOWS branch of its own use");

		// Written, each copy reads its own chain from the branch it sits in, so a second run keeps both where they are
		string[] writtenForUses = WriteConditionalAdds(lines, 2, ("#include \"Windows/MinimalWindowsApi.h\"", placements[0]), ("#include \"Windows/MinimalWindowsApi.h\"", placements[1]));
		int[] usesBlocks = IWYUMode.GetConditionalBlocks(writtenForUses, out List<int> usesParents);
		int[] copies = [.. Enumerable.Range(0, writtenForUses.Length).Where(index => writtenForUses[index] == "#include \"Windows/MinimalWindowsApi.h\"")];
		Assert.AreEqual(2, copies.Length);
		Assert.AreEqual(placements[1].Key, IWYUMode.GetConditionChainKey(IWYUMode.GetBlockConditionChain(writtenForUses, usesBlocks, usesParents, usesBlocks[copies[0]], out _)!));
		Assert.AreEqual(placements[0].Key, IWYUMode.GetConditionChainKey(IWYUMode.GetBlockConditionChain(writtenForUses, usesBlocks, usesParents, usesBlocks[copies[1]], out _)!));
	}

	// A chain with no slot leaves the add out of its branches only; going in unconditionally would enter branches whose conditions it may #error under
	[TestMethod]
	public void AddChainWithoutPlacementKeepsTheOtherChainsPlacements()
	{
		string[] lines =
		[
			"#pragma once",
			"",
			"#include \"A.h\"",
			"",
			"#if PLATFORM_WINDOWS",
			"#define USE_HANDLE 1",
			"struct FX",
			"{",
			"#if USE_HANDLE",
			"\tHANDLE H;",
			"#endif",
			"};",
			"#else",
			"typedef HANDLE FY;",
			"#endif",
			"int GZ = 0;",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		int includeBlockCodeLine = IWYUMode.GetIncludeBlockCodeLine(lines, lines, IWYUMode.GetFirstCodeLine(lines));
		int addedBlock = IWYUMode.GetAddedIncludeBlock(new Dictionary<string, int> { ["a.h"] = 3 }, blocks, includeBlockCodeLine);
		int chainBlock = IWYUMode.GetAddChainBlock(codeBlock, addedBlock, parents);
		Dictionary<string, IWYUMode.ConditionalIncludeBranch> branches = IWYUMode.GetConditionalIncludeBranches(lines, blocks, parents, chainBlock, includeBlockCodeLine);
		IWYUMode.GetLastConfigurationLineInFirstIncludeBlock(lines, out int firstIncludeBlockEnd);
		List<(IWYUMode.ConditionElement[] Chain, int LastConditionLine)>? chains = IWYUMode.GetAddConditionChains(lines, blocks, parents, chainBlock, [], [[5, 9], [13]]);
		Assert.AreEqual(2, chains?.Count);

		Assert.IsNull(IWYUMode.GetConditionalAddPlacements(lines, blocks, parents, chains!, branches, 10, addedBlock, firstIncludeBlockEnd, true));
		List<IWYUMode.ConditionElement[]> unplaced = [];
		List<IWYUMode.ConditionalIncludePlacement>? placements = IWYUMode.GetConditionalAddPlacements(lines, blocks, parents, chains!, branches, 10, addedBlock, firstIncludeBlockEnd, true, unplaced);
		Assert.AreEqual(1, placements?.Count);
		Assert.AreEqual(1, unplaced.Count);
		Assert.AreEqual(2, unplaced[0].Length, "the USE_HANDLE branch inside the struct has no slot");
		Assert.AreEqual(1, placements![0].Chain.Length);
		Assert.AreNotEqual(IWYUMode.GetConditionChainKey(unplaced[0]), placements[0].Key);

		// RtAudio.h: with no chain placed there is no placement at all, and UpdateFile writes no add rather than an unconditional one
		List<(IWYUMode.ConditionElement[] Chain, int LastConditionLine)>? handleOnly = IWYUMode.GetAddConditionChains(lines, blocks, parents, chainBlock, [5, 9], [[5, 9]]);
		Assert.AreEqual(1, handleOnly?.Count);
		List<IWYUMode.ConditionElement[]> allUnplaced = [];
		Assert.IsNull(IWYUMode.GetConditionalAddPlacements(lines, blocks, parents, handleOnly!, branches, 10, addedBlock, firstIncludeBlockEnd, true, allUnplaced));
		Assert.AreEqual(1, allUnplaced.Count);
		Assert.AreEqual(2, allUnplaced[0].Length);
	}

	// An add that excuses a need is written above the need's use only when nothing the writer floors it on lies at or below that use
	[TestMethod]
	public void AddFloorLineCoversWhatItsClosureEnters()
	{
		IWYUIncludeEntry carrier = new() { Full = "c:/x/carrier.h", Printable = "carrier.h" };
		IWYUIncludeEntry supplied = new() { Full = "c:/x/supplied.h", Printable = "supplied.h", RequiredBeforeLine = 28 };
		IWYUIncludeEntry internals = new() { Full = "c:/x/internals.h", Printable = "internals.h", RequiredBeforeLine = 28, AfterLine = 41 };
		IWYUIncludeEntry hide = new() { Full = "c:/x/hide.h", Printable = "hide.h", Before = ["c:/x/supplied.h"] };
		Dictionary<string, int> spelledLines = new() { ["c:/x/hide.h"] = 48, ["c:/x/allow.h"] = 52 };
		IWYUIncludeEntry[] needs = [carrier, supplied, internals, hide];

		Assert.AreEqual(0, IWYUMode.GetAddFloorLine(carrier, needs, ["c:/x/carrier.h"], null, spelledLines));
		Assert.AreEqual(41, IWYUMode.GetAddFloorLine(carrier, needs, ["c:/x/carrier.h", "c:/x/internals.h"], null, spelledLines));
		Assert.AreEqual(48, IWYUMode.GetAddFloorLine(carrier, needs, ["c:/x/carrier.h", "c:/x/supplied.h"], null, spelledLines), "a spelled need that has to precede what it enters");

		Dictionary<string, (int UndefinitionLine, string[] Undefiners)> entryStateFloors = new() { ["c:/x/supplied.h"] = (30, ["c:/x/allow.h"]) };
		Assert.AreEqual(52, IWYUMode.GetAddFloorLine(carrier, [carrier, supplied], ["c:/x/carrier.h", "c:/x/supplied.h"], entryStateFloors, spelledLines));
		Assert.AreEqual(0, IWYUMode.GetAddFloorLine(carrier, [carrier, supplied], ["c:/x/carrier.h"], entryStateFloors, spelledLines));
	}

	// Uses under a condition and under its #else need no condition; a use whose conditions hold another use's chain is covered by that chain
	[TestMethod]
	public void AddConditionChainsMergeNegationsAndChainsHoldingOthers()
	{
		string[] lines =
		[
			"#pragma once",
			"#include \"A.h\"",
			"#if WITH_EDITOR",
			"void A();",
			"#else",
			"void B();",
			"#endif",
			"#if UE_SERVER",
			"#if WITH_EDITOR",
			"void C();",
			"#endif",
			"#if WITH_EDITORONLY_DATA",
			"void D();",
			"#endif",
			"#endif",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		Assert.AreEqual(0, IWYUMode.GetAddConditionChains(lines, blocks, parents, 0, [], [[3], [5]])?.Count, "a condition and its #else hold every configuration");
		Assert.AreEqual(0, IWYUMode.GetAddConditionChains(lines, blocks, parents, 0, [], [[3], [5], [8, 9]])?.Count);

		List<(IWYUMode.ConditionElement[] Chain, int LastConditionLine)>? held = IWYUMode.GetAddConditionChains(lines, blocks, parents, 0, [], [[8, 9], [3]]);
		Assert.AreEqual(1, held?.Count);
		Assert.AreEqual("#if WITH_EDITOR", IWYUMode.GetConditionChainKey(held![0].Chain));
		Assert.AreEqual(9, held[0].LastConditionLine, "the add is read where the held chain's condition is");

		List<(IWYUMode.ConditionElement[] Chain, int LastConditionLine)>? separate = IWYUMode.GetAddConditionChains(lines, blocks, parents, 0, [8], [[8, 9], [8, 12]]);
		Assert.AreEqual(2, separate?.Count, "neither chain holds the other, so never their shared UE_SERVER");
		Assert.IsTrue(separate!.TrueForAll(chain => chain.Chain.Length == 2));
	}

	[TestMethod]
	public void ConditionChainIsUnstableAboveALaterInclude()
	{
		string[] lines =
		[
			"#include \"Juno.h\"",
			"#if WITH_RPC_REGISTRY",
			"#include \"HttpServerRequest.h\"",
			"#endif",
			"#include \"Engine/World.h\"",
			"void Register();",
			"#if WITH_CHEAT_MANAGER",
			"void Cheat();",
			"#endif",
		];
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(lines, [7]);
		Assert.IsFalse(IWYUMode.IsConditionChainStableFrom(lines, placement.Chain, 0, 7));
		Assert.IsTrue(IWYUMode.IsConditionChainStableFrom(lines, placement.Chain, 4, 7));
		Assert.IsTrue(IWYUMode.IsConditionChainStableFrom(["#include \"A.h\"", "#define OTHER 1", "#if WITH_CHEAT_MANAGER", "#endif"], placement.Chain, 0, 3));
	}

	// AbcImportUtilities.h: a third-party header's unconditional need came through AllowWindowsPlatformTypes.h in #if PLATFORM_WINDOWS. The add
	// belongs to that branch, where the kept supplier excuses it and a written one slots in after it; nothing gives a top-level or dropped supplier a branch.
	[TestMethod]
	public void AddDeliveredThroughABranchGoesIntoThatBranch()
	{
		string[] lines =
		[
			"#pragma once",
			"#include \"UObject/ObjectMacros.h\"",
			"",
			"#if PLATFORM_WINDOWS",
			"#include \"Math/Matrix.h\"",
			"#include \"UObject/ObjectMacros.h\"",
			"#include \"Windows/AllowWindowsPlatformTypes.h\"",
			"#endif",
			"",
			"THIRD_PARTY_INCLUDES_START",
			"#include <Alembic/AbcCoreAbstract/TimeSampling.h>",
			"THIRD_PARTY_INCLUDES_END",
			"",
			"#if PLATFORM_WINDOWS",
			"#include \"Windows/HideWindowsPlatformTypes.h\"",
			"#endif",
			"",
			"class FAbcFile;",
		];
		IWYUIncludeEntry Seen(string printable, bool system = false) => new() { Full = "d:/e/" + printable, Printable = printable, System = system };
		IWYUIncludeEntry objectMacros = Seen("UObject/ObjectMacros.h");
		IWYUIncludeEntry allow = Seen("Windows/AllowWindowsPlatformTypes.h");
		IWYUIncludeEntry alembic = Seen("Alembic/AbcCoreAbstract/TimeSampling.h", system: true);
		List<IWYUIncludeEntry> seen = [objectMacros, Seen("Math/Matrix.h"), objectMacros, allow, alembic, Seen("Windows/HideWindowsPlatformTypes.h")];
		IWYUIncludeEntry windowsHWrapper = new() { Full = "d:/e/Windows/WindowsHWrapper.h", Printable = "Windows/WindowsHWrapper.h", RequiredBeforeLine = 11 };
		Dictionary<string, HashSet<string>> closures = new()
		{
			[allow.Full] = ["d:/e/HAL/Platform.h", windowsHWrapper.Full, "d:/e/Windows/WindowsSystemIncludes.h"],
			[alembic.Full] = ["d:/e/Alembic/Util/Foundation.h"],
		};
		HashSet<string>? ClosureOf(IWYUIncludeEntry entry) => closures.GetValueOrDefault(entry.Full);

		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		List<(int Line, IWYUIncludeEntry Include)> spelledByLine = IWYUMode.GetSpelledIncludesByLine(IWYUMode.GetSpelledIncludeLines(lines, seen), seen);
		CollectionAssert.AreEqual(new[] { 2, 5, 7, 11, 15 }, spelledByLine.Select(spelled => spelled.Line).ToArray());
		HashSet<string> live = [.. seen.Select(entry => entry.Full)];

		int[]? conditionLines = IWYUMode.GetDeliveringBranchConditionLines(windowsHWrapper, spelledByLine, blocks, parents, codeBlock, live, ClosureOf, out int supplierLine);
		Assert.IsNotNull(conditionLines);
		CollectionAssert.AreEqual(new[] { 4 }, conditionLines);
		Assert.AreEqual(7, supplierLine);
		int supplierBlock = blocks[supplierLine - 1];
		IWYUMode.ConditionElement[]? chain = IWYUMode.GetConditionChain(lines, blocks, parents, codeBlock, conditionLines);
		Assert.IsNotNull(chain);
		Assert.AreEqual(IWYUMode.GetConditionChainKey(IWYUMode.GetBlockConditionChain(lines, blocks, parents, supplierBlock, out _)!), IWYUMode.GetConditionChainKey(chain));

		// In the supplier's block the kept supplier excuses the add; at top level it could not, which wrote WindowsHWrapper.h unconditionally
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(supplierBlock, supplierBlock, false, codeBlock, parents));
		Assert.IsFalse(IWYUMode.ExcusesFromBlock(supplierBlock, 0, false, codeBlock, parents));
		IWYUMode.ConditionalIncludePlacement placement = new(supplierLine - 1, supplierBlock, IWYUMode.GetConditionChainKey(chain), chain, []);
		string[] written = WriteConditionalAdds(lines, 14, ("#include \"Windows/WindowsHWrapper.h\"", placement));
		Assert.AreEqual("#include \"Windows/AllowWindowsPlatformTypes.h\"", written[6]);
		Assert.AreEqual("#include \"Windows/WindowsHWrapper.h\"", written[7]);
		Assert.AreEqual("#endif", written[8]);

		// The supplier is dropped, the first one is top level, or the use comes before the supplier
		Assert.IsNull(IWYUMode.GetDeliveringBranchConditionLines(windowsHWrapper, spelledByLine, blocks, parents, codeBlock, live.Where(full => full != allow.Full).ToHashSet(), ClosureOf, out _));
		closures[objectMacros.Full] = [windowsHWrapper.Full];
		Assert.IsNull(IWYUMode.GetDeliveringBranchConditionLines(windowsHWrapper, spelledByLine, blocks, parents, codeBlock, live, ClosureOf, out _));
		closures.Remove(objectMacros.Full);
		IWYUIncludeEntry earlyUse = new() { Full = windowsHWrapper.Full, Printable = windowsHWrapper.Printable, RequiredBeforeLine = 6 };
		Assert.IsNull(IWYUMode.GetDeliveringBranchConditionLines(earlyUse, spelledByLine, blocks, parents, codeBlock, live, ClosureOf, out _));
	}

	[TestMethod]
	public void ConditionalAddsOfOneGroupKeepTheirBeforeOrder()
	{
		// WebJSFunction.cpp: WindowsHWrapper.h and WindowsSystemIncludes.h have to come before MinWindows.h, all three added under WITH_CEF3;
		// sorted alone the group wrote MinWindows.h first
		string[] lines =
		[
			"// Copyright",
			"",
			"#include \"WebJSFunction.h\"",
			"",
			"#if WITH_CEF3",
			"#include \"include/cef_values.h\"",
			"#endif",
			"",
			"void F();",
		];
		IWYUIncludeEntry Need(string printable, params string[] before) => new() { Full = "d:/e/" + printable, Printable = printable, Before = [.. before.Select(path => "d:/e/" + path)] };
		IWYUIncludeEntry[] needs = [Need("Windows/MinWindows.h"), Need("Windows/WindowsHWrapper.h", "Windows/MinWindows.h"), Need("Windows/WindowsSystemIncludes.h", "Windows/MinWindows.h")];
		Dictionary<string, string> kept = needs.ToDictionary(need => $"\"{need.Printable}\"", need => need.Full);
		Dictionary<string, List<string>>? predecessors = IWYUMode.GetKeptPredecessors(needs, kept);
		Assert.IsNotNull(predecessors);
		IEnumerable<string> PredecessorLinesOf(string line) => predecessors.TryGetValue(line["#include ".Length..], out List<string>? quoted) ? quoted.Select(path => "#include " + path) : [];

		IWYUMode.ConditionalIncludePlacement? placement = PlanConditionalAdd(lines, [5], requiredBeforeLine: 6);
		Assert.IsNotNull(placement);
		(string Line, IWYUMode.ConditionalIncludePlacement Placement)[] adds = [.. needs.Select(need => ($"#include \"{need.Printable}\"", placement))];
		List<string> written = [.. IWYUMode.GetConditionalIncludeLines(adds, PredecessorLinesOf).Values.SelectMany(group => group).Where(line => line.StartsWith("#include", StringComparison.Ordinal))];
		CollectionAssert.AreEqual(new[] { "#include \"Windows/WindowsHWrapper.h\"", "#include \"Windows/WindowsSystemIncludes.h\"", "#include \"Windows/MinWindows.h\"" }, written);
		Assert.AreEqual("#include \"Windows/MinWindows.h\"", IWYUMode.GetConditionalIncludeLines(adds).Values.SelectMany(group => group).First(line => line.StartsWith("#include", StringComparison.Ordinal)));
	}

	[TestMethod]
	public void ConditionalUseDeliveredByKeptIncludeInNestedBranchGoesIntoThatBranch()
	{
		// WebJSFunction.cpp: the uses of MinWindows.h are all under WITH_CEF3, and the kept AllowWindowsPlatformTypes.h in the nested
		// PLATFORM_WINDOWS branch delivers it ahead of them. Only that branch excuses the add; a new WITH_CEF3 block of its own wrote
		// a redundant MinWindows.h
		string[] lines =
		[
			"// Copyright",
			"",
			"#include \"WebJSFunction.h\"",
			"",
			"#if WITH_CEF3",
			"#if PLATFORM_WINDOWS",
			"#include \"Windows/AllowWindowsPlatformTypes.h\"",
			"#endif",
			"#include \"include/cef_values.h\"",
			"#if PLATFORM_WINDOWS",
			"#include \"Windows/HideWindowsPlatformTypes.h\"",
			"#endif",
			"#endif",
			"",
			"void F();",
		];
		IWYUIncludeEntry Seen(string printable) => new() { Full = "d:/e/" + printable, Printable = printable };
		IWYUIncludeEntry allow = Seen("Windows/AllowWindowsPlatformTypes.h");
		List<IWYUIncludeEntry> seen = [Seen("WebJSFunction.h"), allow, Seen("include/cef_values.h"), Seen("Windows/HideWindowsPlatformTypes.h")];
		IWYUIncludeEntry minWindows = new() { Full = "d:/e/Windows/MinWindows.h", Printable = "Windows/MinWindows.h", RequiredBeforeLine = 9, ConditionLines = [5], ConditionChains = [[5]] };
		Dictionary<string, HashSet<string>> closures = new() { [allow.Full] = ["d:/e/Windows/WindowsHWrapper.h", minWindows.Full] };
		HashSet<string>? ClosureOf(IWYUIncludeEntry entry) => closures.GetValueOrDefault(entry.Full);

		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		List<(int Line, IWYUIncludeEntry Include)> spelledByLine = IWYUMode.GetSpelledIncludesByLine(IWYUMode.GetSpelledIncludeLines(lines, seen), seen);
		HashSet<string> live = [.. seen.Select(entry => entry.Full)];

		IWYUMode.ConditionElement[]? chain = IWYUMode.GetSupplierBranchChain(lines, minWindows, spelledByLine, blocks, parents, codeBlock, live, ClosureOf, out int supplierLine);
		Assert.IsNotNull(chain);
		Assert.AreEqual(7, supplierLine);
		int supplierBlock = blocks[supplierLine - 1];
		Assert.AreEqual(IWYUMode.GetConditionChainKey(IWYUMode.GetBlockConditionChain(lines, blocks, parents, supplierBlock, out _)!), IWYUMode.GetConditionChainKey(chain));
		Assert.AreEqual(2, chain.Length);
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(supplierBlock, supplierBlock, false, codeBlock, parents));

		// The same for uses in separate branches, and none without a branch supplier
		IWYUIncludeEntry splitUses = new() { Full = minWindows.Full, Printable = minWindows.Printable, RequiredBeforeLine = 9, ConditionChains = [[5], [5, 10]] };
		Assert.AreEqual(IWYUMode.GetConditionChainKey(chain), IWYUMode.GetConditionChainKey(IWYUMode.GetSupplierBranchChain(lines, splitUses, spelledByLine, blocks, parents, codeBlock, live, ClosureOf, out _)!));
		Assert.IsNull(IWYUMode.GetSupplierBranchChain(lines, minWindows, null, blocks, parents, codeBlock, live, ClosureOf, out _));
		Assert.IsNull(IWYUMode.GetSupplierBranchChain(lines, minWindows, spelledByLine, blocks, parents, codeBlock, live.Where(full => full != allow.Full).ToHashSet(), ClosureOf, out _));
	}

	private static readonly string[] s_editorRefresh =
	[
		"#include \"Widget.h\"",
		"#include \"Engine/World.h\"",
		"#if WITH_EDITOR",
		"#include \"Editor/EditorEngine.h\"",
		"#endif",
		"",
		"void UWidget::Refresh()",
		"{",
		"#if  WITH_EDITOR // editor only",
		"	GEditor->RedrawAllViewports();",
		"#endif",
		"}",
	];

	[TestMethod]
	public void TestConditionalAddGoesIntoTheMatchingBranch()
	{
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(s_editorRefresh, [9]);
		Assert.AreEqual(3, placement.Anchor);
		Assert.AreEqual(0, placement.Opened.Length);
		Assert.AreEqual(IWYUMode.GetConditionalBlocks(s_editorRefresh)[3], placement.Block);
		CollectionAssert.AreEqual(new[] { "#include \"UnrealEdGlobals.h\"" }, IWYUMode.GetConditionalIncludeLines([("#include \"UnrealEdGlobals.h\"", placement)])[3]);

		string[] written = WriteConditionalAdds(s_editorRefresh, 1, ("#include \"UnrealEdGlobals.h\"", placement));
		Assert.AreEqual("#include \"UnrealEdGlobals.h\"", written[4]);
		Assert.AreEqual("#endif", written[5]);
		AssertConditionalAddStable(written, 4, [10]);
	}

	[TestMethod]
	public void TestConditionalAddWithoutAMatchingBranchOpensAGroupAfterTheIncludeBlock()
	{
		string[] lines =
		[
			"#include \"Widget.h\"",
			"#include \"Engine/World.h\"",
			"",
			"void UWidget::Refresh()",
			"{",
			"#if WITH_EDITOR",
			"	GEditor->RedrawAllViewports();",
			"#endif",
			"}",
		];
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(lines, [6]);
		Assert.AreEqual(IWYUMode.AfterIncludeBlockAnchor, placement.Anchor);
		Assert.AreEqual(1, placement.Opened.Length);
		CollectionAssert.AreEqual(new[] { "", "#if WITH_EDITOR", "#include \"Editor/EditorEngine.h\"", "#include \"UnrealEdGlobals.h\"", "#endif" },
			IWYUMode.GetConditionalIncludeLines([("#include \"UnrealEdGlobals.h\"", placement), ("#include \"Editor/EditorEngine.h\"", placement)])[IWYUMode.AfterIncludeBlockAnchor]);

		string[] written = WriteConditionalAdds(lines, 1, ("#include \"UnrealEdGlobals.h\"", placement), ("#include \"Editor/EditorEngine.h\"", placement));
		AssertConditionalAddStable(written, 5, [11]);
		Assert.AreEqual("#include \"Editor/EditorEngine.h\"", written[4]);
	}

	[TestMethod]
	public void TestConditionalAddInAnElseBranchOpensTheWholeGroup()
	{
		string[] lines =
		[
			"#include \"Widget.h\"",
			"",
			"void UWidget::Refresh()",
			"{",
			"#if WITH_EDITOR",
			"	RedrawEditor();",
			"#if WITH_EDITORONLY_DATA",
			"	RedrawData();",
			"#endif",
			"#else /* game */",
			"	RedrawGame();",
			"#endif",
			"}",
		];
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(lines, [10]);
		CollectionAssert.AreEqual(new[] { "", "#if !WITH_EDITOR", "#include \"GameRedraw.h\"", "#endif" },
			IWYUMode.GetConditionalIncludeLines([("#include \"GameRedraw.h\"", placement)])[IWYUMode.AfterIncludeBlockAnchor]);

		string[] written = WriteConditionalAdds(lines, 0, ("#include \"GameRedraw.h\"", placement));
		AssertConditionalAddStable(written, 3, [14]);
		Assert.AreNotEqual(IWYUMode.GetConditionChainKey(PlaceConditionalAdd(written, [9]).Chain), placement.Key);

		string[] elif = ["#if A", "#elif B", "#if C", "#endif", "#elif  D", "#else", "#endif"];
		CollectionAssert.AreEqual(new[] { "#if A", "#elif B", "#elif D", "#else" }, IWYUMode.GetBranchDirectives(elif, 5));
		CollectionAssert.AreEqual(new[] { "#if C" }, IWYUMode.GetBranchDirectives(elif, 2));
		Assert.IsNull(IWYUMode.GetBranchDirectives(elif, 3));
	}

	// A use in the #else of #if !WITH_EDITOR goes into the file's #if WITH_EDITOR include block
	[TestMethod]
	public void TestConditionalAddInTheElseOfANegatedIfIsTheIfItSelects()
	{
		string[] lines =
		[
			"#include \"Widget.h\"",
			"",
			"#if WITH_EDITOR",
			"#include \"EditorStyle.h\"",
			"#endif",
			"",
			"void UWidget::Refresh()",
			"{",
			"#if !WITH_EDITOR",
			"	RedrawGame();",
			"#else",
			"	GEditor->Redraw();",
			"#endif",
			"}",
		];
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(lines, [11]);
		Assert.AreEqual(0, placement.Opened.Length);
		Assert.AreEqual(IWYUMode.GetConditionalBlocks(lines, out _)[3], placement.Block);

		string[] unopened = [.. lines[0..2], .. lines[5..]];
		placement = PlaceConditionalAdd(unopened, [8]);
		CollectionAssert.AreEqual(new[] { "", "#if WITH_EDITOR", "#include \"Editor/EditorEngine.h\"", "#endif" },
			IWYUMode.GetConditionalIncludeLines([("#include \"Editor/EditorEngine.h\"", placement)])[IWYUMode.AfterIncludeBlockAnchor]);

		CollectionAssert.AreEqual(new[] { "#ifndef A" }, IWYUMode.GetSelectingDirectives(["#ifdef A", "#else"]));
		CollectionAssert.AreEqual(new[] { "#ifdef A" }, IWYUMode.GetSelectingDirectives(["#ifndef A", "#else"]));
		CollectionAssert.AreEqual(new[] { "#if defined(A)" }, IWYUMode.GetSelectingDirectives(["#if !defined(A)", "#else"]));
		CollectionAssert.AreEqual(new[] { "#if !A" }, IWYUMode.GetSelectingDirectives(["#if A", "#else"]));
		CollectionAssert.AreEqual(new[] { "#if !(A && B)" }, IWYUMode.GetSelectingDirectives(["#if A && B", "#else"]));
		CollectionAssert.AreEqual(new[] { "#if !(!A || B)" }, IWYUMode.GetSelectingDirectives(["#if !A || B", "#else"]));
		CollectionAssert.AreEqual(new[] { "#if A", "#elif B", "#else" }, IWYUMode.GetSelectingDirectives(["#if A", "#elif B", "#else"]));
	}

	[TestMethod]
	public void TestConditionalAddIgnoresABranchEnclosingAllCode()
	{
		string[] lines =
		[
			"#pragma once",
			"",
			"#if WITH_EDITOR",
			"",
			"#include \"EditorWidget.h\"",
			"",
			"class FEditorWidget",
			"{",
			"#if WITH_EDITORONLY_DATA",
			"	FEditorData Data;",
			"#endif",
			"};",
			"",
			"#endif",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		Assert.AreEqual(0, IWYUMode.GetConditionChain(lines, blocks, parents, codeBlock, [3])!.Length);
		IWYUMode.ConditionElement[]? chain = IWYUMode.GetConditionChain(lines, blocks, parents, codeBlock, [3, 9]);
		Assert.AreEqual(1, chain!.Length);
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITORONLY_DATA" }, chain[0].Directives);
		int includeBlockCodeLine = IWYUMode.GetIncludeBlockCodeLine(lines, lines, IWYUMode.GetFirstCodeLine(lines));
		Assert.AreEqual(0, IWYUMode.GetConditionalIncludeBranches(lines, blocks, parents, codeBlock, includeBlockCodeLine).Count);
		Assert.IsNull(IWYUMode.GetConditionChain(lines, blocks, parents, codeBlock, [9, 3]));
	}

	[TestMethod]
	public void TestConditionalAddSharesTheChainOfSeparateBlocks()
	{
		string[] lines =
		[
			"#include \"FortGameMode.h\"",
			"",
			"#if WITH_EDITOR",
			"#include \"Editor.h\"",
			"#endif",
			"",
			"void A()",
			"{",
			"#if WITH_EDITOR",
			"	GEditor->Tick();",
			"#endif",
			"}",
			"",
			"void B()",
			"{",
			"#if WITH_EDITOR",
			"	GEditor->Tick();",
			"#else",
			"	Tick();",
			"#endif",
			"}",
			"",
			"#if !UE_BUILD_SHIPPING",
			"void C() {}",
			"#endif",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		IWYUMode.ConditionElement[]? chain = IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, [], [[9], [16]], out int lastConditionLine);
		Assert.AreEqual(1, chain!.Length);
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR" }, chain[0].Directives);
		Assert.AreEqual(16, lastConditionLine);
		Assert.IsNull(IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, [], [[9], [23]], out lastConditionLine));
		Assert.AreEqual(0, lastConditionLine);
		Assert.IsNull(IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, [], [[9], []], out _));
		Assert.IsNull(IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, [], [[9], [18]], out _));
		chain = IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, [9], [[9]], out lastConditionLine);
		Assert.AreEqual(9, lastConditionLine);
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR" }, chain![0].Directives);
	}

	[TestMethod]
	public void TestConditionalAddSharesTheLeadingChainOfDifferingBlocks()
	{
		string[] lines =
		[
			"#include \"FortGameMode.h\"",
			"",
			"void A()",
			"{",
			"#if WITH_EDITOR",
			"	GEditor->Tick();",
			"#endif",
			"}",
			"",
			"void B()",
			"{",
			"#if WITH_EDITOR",
			"#if WITH_TOOLS",
			"	GEditor->Tick();",
			"#endif",
			"#endif",
			"}",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		IWYUMode.ConditionElement[]? chain = IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, [], [[5], [12, 13]], out int lastConditionLine);
		Assert.AreEqual(1, chain!.Length);
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR" }, chain[0].Directives);
		Assert.AreEqual(12, lastConditionLine);
		chain = IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, [], [[12, 13], [12, 13]], out lastConditionLine);
		Assert.AreEqual(2, chain!.Length);
		Assert.AreEqual(13, lastConditionLine);
	}

	[TestMethod]
	public void TestUnconditionalAddKeepsItsPlacement()
	{
		Assert.AreEqual(0, new IWYUIncludeEntry().ConditionLines.Length);
		int[] blocks = IWYUMode.GetConditionalBlocks(s_editorRefresh, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(s_editorRefresh, blocks, parents);
		Assert.AreEqual(0, IWYUMode.GetConditionChain(s_editorRefresh, blocks, parents, codeBlock, [])!.Length);
		Assert.IsNull(IWYUMode.GetConditionChain(s_editorRefresh, blocks, parents, codeBlock, [6]));
		Assert.IsNull(IWYUMode.GetConditionChain(s_editorRefresh, blocks, parents, codeBlock, [s_editorRefresh.Length + 1]));
	}

	[TestMethod]
	public void TestConditionalAddRequiredAboveItsBranchOpensAGroupAtItsAnchor()
	{
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(s_editorRefresh, [9], 3);
		Assert.AreEqual(1, placement.Anchor);
		Assert.AreEqual(1, placement.Opened.Length);
		string[] written = WriteConditionalAdds(s_editorRefresh, 1, ("#include \"UnrealEdGlobals.h\"", placement));
		CollectionAssert.AreEqual(new[] { "", "#if WITH_EDITOR", "#include \"UnrealEdGlobals.h\"", "#endif" }, written[2..6]);

		Assert.AreEqual(3, PlaceConditionalAdd(s_editorRefresh, [9], 6).Anchor);
	}

	[TestMethod]
	public void TestConditionalAddJoinsTheSameConditionBranchAboveTheGeneratedInclude()
	{
		// An include used only under WITH_EDITOR joins the WITH_EDITOR branch holding the include that excuses it
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"Data/CorgiModSlotUIDataRow.h\"",
			"",
			"#if WITH_EDITOR",
			"#include \"Weapons/Data/FortWeaponModItemDefinition.h\"",
			"#endif",
			"",
			"#include UE_INLINE_GENERATED_CPP_BY_NAME(CorgiModSlotUIDataRow)",
			"#include \"NativeGameplayTags.h\"",
			"",
			"#define LOCTEXT_NAMESPACE \"FCorgiModSlotUIDataRow\"",
			"",
			"#if WITH_EDITOR",
			"EDataValidationResult FCorgiModSlotUIDataRow::IsDataValid(FDataValidationContext& Context) const",
			"{",
			"	return EDataValidationResult::Valid;",
			"}",
			"#endif",
			"",
			"#undef LOCTEXT_NAMESPACE",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		Assert.AreEqual(blocks[14], codeBlock);
		Assert.IsFalse(IWYUMode.ExcusesFromBlock(blocks[5], 0, false, codeBlock, parents));
		Assert.IsTrue(IsBranchActiveForUse(lines, 5, 14));

		// An #undef of the condition between the two branches leaves the include block's branch apart from the code's
		Assert.IsFalse(IsBranchActiveForUse([.. lines[..11], "#undef WITH_EDITOR", .. lines[11..]], 5, 15));

		// The include block's !UE_BUILD_SHIPPING branch supplies a use under !UE_BUILD_SHIPPING && !UE_SERVER, but not the reverse
		string[] stricterUse = [.. lines];
		stricterUse[4] = "#if !UE_BUILD_SHIPPING";
		stricterUse[13] = "#if !UE_BUILD_SHIPPING && (!UE_SERVER)";
		Assert.IsTrue(IsBranchActiveForUse(stricterUse, 5, 14));
		string[] looserUse = [.. lines];
		looserUse[4] = "#if !UE_BUILD_SHIPPING && !UE_SERVER";
		looserUse[13] = "#if !UE_BUILD_SHIPPING";
		Assert.IsFalse(IsBranchActiveForUse(looserUse, 5, 14));
		string[] eitherUse = [.. stricterUse];
		eitherUse[13] = "#if !UE_BUILD_SHIPPING || !UE_SERVER";
		Assert.IsFalse(IsBranchActiveForUse(eitherUse, 5, 14));
		string[] otherUse = [.. lines];
		otherUse[4] = "#if WITH_EDITORONLY_DATA";
		Assert.IsFalse(IsBranchActiveForUse(otherUse, 5, 14));
	}

	[TestMethod]
	public void TestBranchIncludeSuppliesUsesInSeparatelyNestedBranchesOfItsCondition()
	{
		// Uses under two separate WITH_EDITOR chains, one nested in UE_ENABLE_DEBUG_DRAWING, are supplied by the include block's WITH_EDITOR branch
		string[] lines =
		[
			"#include \"AI/Navigation/HeightMap/NavigationHeightMapRenderingComponent.h\"",
			"",
			"#if WITH_EDITOR",
			"#include \"EditorViewportClient.h\"",
			"#endif",
			"",
			"#if WITH_EDITOR",
			"void A() { GEditor->RedrawAllViewports(); }",
			"#endif",
			"",
			"#if UE_ENABLE_DEBUG_DRAWING",
			"void B() {",
			"#if WITH_EDITOR",
			"	GEditor->RedrawAllViewports();",
			"#endif",
			"}",
			"#endif",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		IWYUMode.ConditionElement[]? chain = IWYUMode.GetBlockConditionChain(lines, blocks, parents, blocks[3], out int openingLine);
		Assert.IsNotNull(chain);
		int[][] useChains = [[7], [11, 13]];
		IWYUMode.ConditionElement[]? useChain = IWYUMode.GetAddConditionChain(lines, blocks, parents, 0, WhyIncludeLibrary.GetCommonConditionPrefix(useChains), useChains, out _);
		Assert.AreEqual(IWYUMode.GetConditionChainKey(chain), useChain == null ? null : IWYUMode.GetConditionChainKey(useChain), "the nested use's conditions hold the other's, so one WITH_EDITOR add covers both");
		Assert.IsTrue(IWYUMode.IsConditionImpliedByEveryUse(lines, blocks, parents, chain, openingLine, useChains));

		// A use outside WITH_EDITOR, or an unconditional one, is not supplied by the branch
		Assert.IsFalse(IWYUMode.IsConditionImpliedByEveryUse(lines, blocks, parents, chain, openingLine, [[7], [11]]));
		Assert.IsFalse(IWYUMode.IsConditionImpliedByEveryUse(lines, blocks, parents, chain, openingLine, [[7], []]));
	}

	// ImageSequenceWriter.cpp: an include in the WITH_LIBJPEGTURBO branch holding every use supplies an add required above it
	[TestMethod]
	public void TestBranchIncludeSuppliesUsesInItsOwnBranch()
	{
		string[] lines =
		[
			"#include \"ImageSequenceWriter.h\"",
			"",
			"#if WITH_LIBJPEGTURBO",
			"#include \"IMediaTextureSample.h\"",
			"",
			"void A() { UE_LOGF(LogTemp, Error, \"%ls\", TEXT(\"\")); }",
			"#else",
			"void A() { }",
			"#endif",
		];
		Assert.IsTrue(IsBranchActiveForUse(lines, 3, 3));

		// A use in the #else branch is not
		Assert.IsFalse(IsBranchActiveForUse(lines, 3, 7));
	}

	static bool IsBranchActiveForUse(string[] lines, int branchLine, int useConditionLine)
	{
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		IWYUMode.ConditionElement[]? chain = IWYUMode.GetBlockConditionChain(lines, blocks, parents, blocks[branchLine], out int openingLine);
		IWYUMode.ConditionElement[]? useChain = IWYUMode.GetAddConditionChain(lines, blocks, parents, 0, [useConditionLine], [], out int lastConditionLine);
		Assert.IsNotNull(chain);
		Assert.IsNotNull(useChain);
		return IWYUMode.IsConditionImpliedByUse(lines, chain, openingLine, useChain, lastConditionLine);
	}

	// CorgiCombatPlaylist.cpp: the use is below the inline generated include, so the new group goes after the include block, not below it
	[TestMethod]
	public void TestNewConditionalGroupRequiredBelowTheInlineGeneratedIncludeGoesAfterTheIncludeBlock()
	{
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"Core/CorgiCombatPlaylist.h\"",
			"#include \"Misc/DataValidation.h\"",
			"",
			"#include UE_INLINE_GENERATED_CPP_BY_NAME(CorgiCombatPlaylist)",
			"",
			"namespace CorgiCombatPlaylistConstants",
			"{",
			"	constexpr bool bUsePlayerRating = true;",
			"} //namespace CorgiCombatPlaylistConstants",
			"",
			"#if WITH_EDITOR",
			"EDataValidationResult UCorgiCombatPlaylist::IsDataValid(FDataValidationContext& Context) const",
			"{",
			"	Context.AddMessage(FAssetData(this), EMessageSeverity::Error, FText());",
			"	return Super::IsDataValid(Context);",
			"}",
			"#endif",
		];
		Assert.AreEqual(5, IWYUMode.GetRequiredIncludeAnchor(lines, 16));
		IWYUMode.ConditionalIncludePlacement? placement = PlanConditionalAdd(lines, [13], 16);
		Assert.IsNotNull(placement, "the inlined generated source between the new group and the condition leaves it stable");
		Assert.AreEqual(IWYUMode.AfterIncludeBlockAnchor, placement.Anchor);
		Assert.AreEqual(1, placement.Opened.Length);

		string[] written = WriteConditionalAdds(lines, 3, ("#include \"Logging/MessageSeverity.h\"", placement));
		CollectionAssert.AreEqual(new[] { "#include \"Misc/DataValidation.h\"", "", "#if WITH_EDITOR", "#include \"Logging/MessageSeverity.h\"", "#endif", "",
			"#include UE_INLINE_GENERATED_CPP_BY_NAME(CorgiCombatPlaylist)" }, written[3..10]);
		AssertConditionalAddStable(written, 6, [17]);

		// Another #include after the inlined generated source can define the condition's names, so no new group above it is stable and the add is not written
		string[] includedBelow = [.. lines[..6], "#include \"Corgi/CorgiSettings.h\"", .. lines[6..]];
		Assert.IsNull(PlanConditionalAdd(includedBelow, [14]));
	}

	// CoronadoLatencyTestComponent.cpp: a new group after the include block joins the new group of its condition at the block's last include
	[TestMethod]
	public void TestNewConditionalGroupAfterTheIncludeBlockJoinsTheSameConditionGroupAtItsLastInclude()
	{
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"CoronadoLatencyTestComponent.h\"",
			"",
			"#include \"Engine/LocalPlayer.h\"",
			"#include \"UObject/UObjectIterator.h\"",
			"",
			"DEFINE_LOG_CATEGORY(LogCoronadoLatencyTest);",
			"",
			"#if WITH_CLIENT_CODE && !UE_BUILD_SHIPPING",
			"CSV_DEFINE_CATEGORY(CoronadoLatency, true);",
			"#endif //WITH_CLIENT_CODE && !UE_BUILD_SHIPPING",
		];
		IWYUMode.ConditionalIncludePlacement? required = PlanConditionalAdd(lines, [10], 11);
		IWYUMode.ConditionalIncludePlacement? trailing = PlanConditionalAdd(lines, [10]);
		Assert.IsNotNull(required);
		Assert.IsNotNull(trailing);
		Assert.AreEqual(5, required.Anchor);
		Assert.AreEqual(IWYUMode.AfterIncludeBlockAnchor, trailing.Anchor);

		IWYUMode.GetLastConfigurationLineInFirstIncludeBlock(lines, out int firstIncludeBlockEnd);
		List<(string Line, IWYUMode.ConditionalIncludePlacement Placement)> adds = IWYUMode.JoinTrailingConditionalGroups(lines, firstIncludeBlockEnd,
			[("#include \"ProfilingDebugging/CsvProfiler.h\"", required), ("#include \"Misc/App.h\"", trailing)]);
		string[] written = WriteConditionalAdds(lines, 5, [.. adds]);
		CollectionAssert.AreEqual(new[] { "#include \"UObject/UObjectIterator.h\"", "", "#if WITH_CLIENT_CODE && !UE_BUILD_SHIPPING", "#include \"Misc/App.h\"",
			"#include \"ProfilingDebugging/CsvProfiler.h\"", "#endif", "", "DEFINE_LOG_CATEGORY(LogCoronadoLatencyTest);" }, written[5..13]);
		AssertConditionalAddStable(written, 9, [15]);
	}

	// FortMenuRootStateTree.cpp: an add whose anchor below the inlined generated source is already inside a block of its chain joins that block
	[TestMethod]
	public void TestConditionalAddRequiredInsideSameConditionBlockBelowInlineGeneratedJoinsIt()
	{
		string[] lines =
		[
			"#include \"Menu/Config/FortMenuRootStateTree.h\"",
			"",
			"#include \"UIStateTreeManager.h\"",
			"",
			"#include UE_INLINE_GENERATED_CPP_BY_NAME(FortMenuRootStateTree)",
			"",
			"void UFortMenuRootStateTree::ShowMenu() const",
			"{",
			"}",
			"",
			"#if WITH_EDITOR",
			"#include \"Core/FortDataValidation.h\"",
			"#include \"UIStateTreeSchema.h\"",
			"EDataValidationResult UFortMenuRootStateTree::IsDataValid(class FDataValidationContext& Context) const",
			"{",
			"	return StateTree->GetSchema() ? EDataValidationResult::Valid : EDataValidationResult::Invalid;",
			"}",
			"#endif",
		];
		IWYUMode.ConditionalIncludePlacement? placement = PlanConditionalAdd(lines, [11], 16);
		Assert.IsNotNull(placement);
		Assert.AreEqual(12, placement.Anchor);
		Assert.AreEqual(0, placement.Opened.Length);
	}

	// FootstepFoley.cpp: an add goes into the empty block of its condition wherever it is; a condition without one gets a new group
	[TestMethod]
	public void TestConditionalAddJoinsAnEmptySameConditionBlock()
	{
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"FootstepFoley.h\"",
			"#include \"Misc/StringFormatArg.h\"",
			"",
			"#include UE_INLINE_GENERATED_CPP_BY_NAME(FootstepFoley)",
			"",
			"#if WITH_EDITOR",
			"#endif // WITH_EDITOR",
			"",
			"#define LOCTEXT_NAMESPACE \"FootstepFoley\"",
			"",
			"UFootstepFoley::UFootstepFoley()",
			"{",
			"#if WITH_EDITORONLY_DATA",
			"	Tag = UGameplayTagsManager::Get().RequestGameplayTag(TEXT(\"Foley\"));",
			"#endif",
			"}",
			"",
			"#if WITH_EDITOR",
			"void UFootstepFoley::PostEditChangeProperty(FPropertyChangedEvent& Event)",
			"{",
			"	Super::PostEditChangeProperty(Event);",
			"	Wave->GetDuration();",
			"}",
			"#endif // WITH_EDITOR",
			"",
			"#undef LOCTEXT_NAMESPACE",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out _);
		IWYUMode.ConditionalIncludePlacement? placement = PlanConditionalAdd(lines, [20], 24);
		Assert.IsNotNull(placement);
		Assert.AreEqual(7, placement.Anchor);
		Assert.AreEqual(blocks[7], placement.Block);
		Assert.AreEqual(0, placement.Opened.Length);
		Assert.AreEqual(7, SlotAnchor(lines, "#include \"Sound/SoundWave.h\"", 7, 2, out bool inGroup));
		Assert.IsFalse(inGroup);

		string[] written = WriteConditionalAdds(lines, 3, ("#include \"Sound/SoundWave.h\"", placement));
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR", "#include \"Sound/SoundWave.h\"", "#endif // WITH_EDITOR" }, written[7..10]);
		AssertConditionalAddStable(written, 8, [21]);

		IWYUMode.ConditionalIncludePlacement? editorOnly = PlanConditionalAdd(lines, [15], 16);
		Assert.IsNotNull(editorOnly, "the inlined generated source between the new group and the condition leaves it stable");
		Assert.AreEqual(IWYUMode.AfterIncludeBlockAnchor, editorOnly.Anchor);
		Assert.AreEqual(1, editorOnly.Opened.Length);
	}

	// EditorUsageAnalyticsSummary.h and ID3D11DynamicRHI.h: a new group that would sit right above an #if of its own condition goes into that
	// block instead, whether it follows the include block or a required line's anchor; a #define between them keeps the group apart
	[TestMethod]
	public void TestNewConditionalGroupRightAboveItsConditionsIfJoinsThatBlock()
	{
		static IWYUMode.ConditionalIncludePlacement? Plan(string[] lines, string firstInclude, int[] conditionLines, int requiredBeforeLine)
		{
			int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
			int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
			int includeBlockCodeLine = IWYUMode.GetIncludeBlockCodeLine(lines, lines, IWYUMode.GetFirstCodeLine(lines));
			int addedBlock = IWYUMode.GetAddedIncludeBlock(new Dictionary<string, int> { [firstInclude] = Array.FindIndex(lines, line => line.Contains(firstInclude, StringComparison.OrdinalIgnoreCase)) + 1 }, blocks, includeBlockCodeLine);
			int chainBlock = IWYUMode.GetAddChainBlock(codeBlock, addedBlock, parents);
			Dictionary<string, IWYUMode.ConditionalIncludeBranch> branches = IWYUMode.GetConditionalIncludeBranches(lines, blocks, parents, chainBlock, includeBlockCodeLine);
			IWYUMode.GetLastConfigurationLineInFirstIncludeBlock(lines, out int firstIncludeBlockEnd);
			IWYUMode.ConditionElement[]? chain = IWYUMode.GetAddConditionChain(lines, blocks, parents, chainBlock, conditionLines, [], out int lastConditionLine);
			Assert.AreEqual(1, chain?.Length);
			return IWYUMode.GetStableOuterConditionalIncludePlacement(lines, blocks, parents, chain!, branches, requiredBeforeLine, lastConditionLine, addedBlock, firstIncludeBlockEnd);
		}

		string[] summary =
		[
			"#pragma once",
			"",
			"#include \"Misc/Timespan.h\"",
			"#if WITH_EDITOR",
			"",
			"struct FFocusedWindowAnalyticData",
			"{",
			"	TMap<FString, int32> Counts;",
			"};",
			"#endif",
		];
		int[] summaryBlocks = IWYUMode.GetConditionalBlocks(summary, out _);
		IWYUMode.ConditionalIncludePlacement? trailing = Plan(summary, "misc/timespan.h", [4], 0);
		Assert.IsNotNull(trailing);
		Assert.AreEqual(3, trailing.Anchor);
		Assert.AreEqual(summaryBlocks[3], trailing.Block);
		Assert.AreEqual(0, trailing.Opened.Length);
		CollectionAssert.AreEqual(new[] { "#include \"Misc/Timespan.h\"", "#if WITH_EDITOR", "#include \"Containers/Map.h\"", "", "struct FFocusedWindowAnalyticData" },
			WriteConditionalAdds(summary, 2, ("#include \"Containers/Map.h\"", trailing))[2..7]);

		string[] configured = [.. summary[..3], "#define WITH_SUMMARY 1", .. summary[3..]];
		IWYUMode.ConditionalIncludePlacement? apart = Plan(configured, "misc/timespan.h", [5], 0);
		Assert.IsNotNull(apart);
		Assert.AreEqual(IWYUMode.AfterIncludeBlockAnchor, apart.Anchor);
		Assert.AreEqual(1, apart.Opened.Length);

		string[] rhi =
		[
			"#pragma once",
			"",
			"#include \"RHI.h\"",
			"",
			"#if PLATFORM_WINDOWS",
			"	#include \"Windows/D3D11ThirdParty.h\"",
			"#else",
			"	#include \"D3D11ThirdParty.h\"",
			"#endif",
			"",
			"typedef ID3D11Device FD3D11Device;",
		];
		int[] rhiBlocks = IWYUMode.GetConditionalBlocks(rhi, out _);
		IWYUMode.ConditionalIncludePlacement? required = PlanConditionalAdd(rhi, [5], requiredBeforeLine: 6);
		Assert.IsNotNull(required);
		Assert.AreEqual(4, required.Anchor);
		Assert.AreEqual(rhiBlocks[4], required.Block);
		Assert.AreEqual(0, required.Opened.Length);
	}

	// FortControllerComponent_AccoladeCollection.cpp and FortMovementMode_ExtSkyDiving.cpp: a use below the inline generated include holds the
	// add above it, and the code between it and the include block sends the add into the normal group rather than into a group of its own
	[TestMethod]
	public void TestRequiredAddHeldAboveTheInlineGeneratedIncludeByCodeSlotsIntoTheNormalGroup()
	{
		static int RequiredSlot(string[] lines, string add, int requiredBeforeLine, int lowest, out bool inGroup)
		{
			int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
			int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
			int includeBlockCodeLine = IWYUMode.GetIncludeBlockCodeLine(lines, lines, IWYUMode.GetFirstCodeLine(lines));
			int anchor = IWYUMode.GetRequiredIncludeAnchor(lines, requiredBeforeLine);
			int inlineGenerated = IWYUMode.GetInlineGeneratedIncludeLine(lines, lowest, anchor);
			Assert.AreEqual(anchor, inlineGenerated);
			int slot = SlotAnchor(lines, add, inlineGenerated - 1, lowest, out inGroup);
			Assert.AreEqual(inlineGenerated - 1, slot);
			Assert.IsFalse(inGroup);
			return IWYUMode.GetRequiredIncludeGroupSlot(lines, blocks, parents, add, slot, inlineGenerated - 1, blocks[inlineGenerated], lowest, codeBlock, inlineGenerated,
				includeBlockCodeLine, _ => false, out inGroup);
		}

		string[] accolade =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"Components/FortControllerComponent_AccoladeCollection.h\"",
			"",
			"#include \"Athena/FortPlayerControllerAthena.h\"",
			"#include \"Dom/JsonObject.h\"",
			"#include \"Dom/JsonValue.h\"",
			"#include \"JsonObjectConverter.h\"",
			"#include \"Utils/LoggingUtils.h\"",
			"",
			"PERSISTENCE_FRAMEWORK_DEFINE_GAMEPLAY_TAG(Accolades);",
			"",
			"#include UE_INLINE_GENERATED_CPP_BY_NAME(FortControllerComponent_AccoladeCollection)",
			"",
			"void UFortControllerComponent_AccoladeCollection::BeginPlay()",
			"{",
			"	GetWorld()->GetTimerManager();",
			"}",
		];
		Assert.AreEqual(6, RequiredSlot(accolade, "#include \"Engine/World.h\"", 17, 2, out bool inGroup));
		Assert.IsTrue(inGroup);

		// Engine sorts before Environment, so the fewest inversions put it after Athena
		string[] skyDiving =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"#include \"Movement/FortMovementMode_ExtSkyDiving.h\"",
			"",
			"#include \"Athena/FortPlayerControllerAthena.h\"",
			"#include \"Environment/FortSkyTube.h\"",
			"#include \"FortGlobals.h\"",
			"#include \"FortScalableFloatUtils.h\"",
			"#include \"Abilities/FortGameplayAbility.h\"",
			"#include \"Pawns/FortPawnTypes.h\"",
			"#include \"Pawns/FortPlayerPawn.h\"",
			"#include \"Player/FortPlayerState.h\"",
			"",
			"namespace FortMovementMode_ExtSkyDivingPrivate",
			"{",
			"	static float GetGravityScale() { return 1.f; }",
			"}",
			"",
			"#include UE_INLINE_GENERATED_CPP_BY_NAME(FortMovementMode_ExtSkyDiving)",
			"",
			"void UFortMovementMode_ExtSkyDiving::OnActivated()",
			"{",
			"	GetWorld()->GetTimeSeconds();",
			"}",
		];
		Assert.AreEqual(3, RequiredSlot(skyDiving, "#include \"Engine/World.h\"", 22, 1, out inGroup));
		Assert.IsTrue(inGroup);
	}

	[TestMethod]
	public void FailedUnitIsNamedByItsWioOrItsFirstOutput()
	{
		static string[] Outputs(string wio) => [wio, wio[..^".wio".Length] + ".d"];
		string[] mpegAudio = Outputs(Path.Combine("Intermediate", "ManifestMPEGAudio.cpp.wio"));
		string[] metadata = Outputs(Path.Combine("Intermediate", "MP4Metadata.cpp.wio"));
		string[] generated = [Path.Combine("Intermediate", "Generated.h")];
		string[][] actionOutputs = [mpegAudio, metadata, generated];

		// Nothing missing: the executor failed on something else
		Assert.AreEqual(0, IWYUMode.FindFailedUnits(actionOutputs, _ => true).Count);
		// A unit missing only its .d failed too
		CollectionAssert.AreEqual(new[] { mpegAudio[0], metadata[0] }, IWYUMode.FindFailedUnits(actionOutputs, x => !mpegAudio.Contains(x) && x != metadata[1]));
		CollectionAssert.AreEqual(new[] { generated[0] }, IWYUMode.FindFailedUnits(actionOutputs, x => x != generated[0]));
	}

	[TestMethod]
	public void OutputOfAnEarlierRunIsNotProduced()
	{
		string path = Path.Combine(Path.GetTempPath(), $"IWYUModeTests_{Guid.NewGuid():N}.cpp.wio");
		DateTime startTimeUtc = DateTime.UtcNow;
		Assert.IsFalse(IWYUMode.IsWrittenSince(path, startTimeUtc));
		try
		{
			File.WriteAllText(path, "");
			// The file system's clock is coarser than DateTime.UtcNow, so the write is stamped at the start time itself
			File.SetLastWriteTimeUtc(path, startTimeUtc);
			Assert.IsTrue(IWYUMode.IsWrittenSince(path, startTimeUtc));
			// A failed action keeps the output of the last run it succeeded in
			File.SetLastWriteTimeUtc(path, startTimeUtc.AddHours(-1));
			Assert.IsFalse(IWYUMode.IsWrittenSince(path, startTimeUtc));
		}
		finally
		{
			File.Delete(path);
		}
	}

	[TestMethod]
	public void TestSpelledForwardDeclarationOfForwardingHeaderTypeNeedsNoInclude()
	{
		// MVVMUtils.h spells `template<typename OptionalType> struct TOptional;` and has no includes; its .wio lists that declaration present.
		// The spelled declaration declares TOptional for its uses, so the header needs no Misc/OptionalFwd.h; only a declaration it would have to write does.
		const string Declaration = "template<typename OptionalType> struct TOptional;";
		IWYUIncludeEntry optionalFwd = new() { Full = "d:/p/Core/Public/Misc/OptionalFwd.h", Printable = "Misc/OptionalFwd.h" };
		Dictionary<string, IWYUIncludeEntry?> forwardingHeaders = new() { { "TOptional", optionalFwd } };

		IWYUInfo spelling = Info("MVVMUtils.h");
		spelling.ForwardDeclarations.Add(new IWYUForwardEntry { Printable = Declaration, Present = true });
		IWYUMode.ReplaceForwardDeclarationsWithForwardingHeaders(spelling, forwardingHeaders);
		Assert.AreEqual(0, spelling.Includes.Count);
		Assert.AreEqual(1, spelling.ForwardDeclarations.Count);

		IWYUInfo needing = Info("Needing.h");
		needing.ForwardDeclarations.Add(new IWYUForwardEntry { Printable = Declaration, Present = false });
		IWYUMode.ReplaceForwardDeclarationsWithForwardingHeaders(needing, forwardingHeaders);
		CollectionAssert.AreEqual(new[] { optionalFwd.Full }, needing.Includes.Select(include => include.Full).ToArray());
		Assert.AreEqual(0, needing.ForwardDeclarations.Count);
	}

	[TestMethod]
	public void TestAddToFileWithoutIncludesWritesWhatThePlanAdds()
	{
		// MVVMUtils.h has no includes and no #pragma: the planned add goes below the comment the file starts with, not nowhere
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"class FProperty;",
			"",
			"void F(FProperty* Property);",
		];
		List<string> written = IWYUMode.AddToFileWithoutIncludes(lines, lines, ["#include \"A.h\""], null, []);
		CollectionAssert.AreEqual(new[] { lines[0], "", "#include \"A.h\"", "", lines[2], "", lines[4] }, written);

		// A file with only a #pragma gets its adds below it, and the forward declarations the plan adds after an existing one
		string[] pragmaLines =
		[
			"#pragma once",
			"",
			"class FProperty;",
			"",
			"void F(FProperty* Property, FText* Text);",
		];
		written = IWYUMode.AddToFileWithoutIncludes(pragmaLines, pragmaLines, ["#include \"A.h\""], "class FProperty;", ["class FText;"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "", "#include \"A.h\"", "", "class FProperty;", "class FText;", "", pragmaLines[4] }, written);

		// With no forward declaration spelled, the added ones get their own block after the adds, splitting the file's pair of blank lines there
		written = IWYUMode.AddToFileWithoutIncludes([.. pragmaLines[..2].Concat(pragmaLines[3..])], [.. pragmaLines[..2].Concat(pragmaLines[3..])], [], null, ["class FText;"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "", "class FText;", "", pragmaLines[4] }, written);
	}

	// The roots of a VFS IWYU compile on Win64: the engine root, the clang and MSVC directories, and WhyInclude's own directory under the root as the platform SDK
	private static CppRootPaths VfsRoots(DirectoryReference root, bool useVfs = true)
	{
		CppRootPaths roots = new() { UseVfs = useVfs, TargetUsesVfs = useVfs };
		roots[CppRootPathFolder.Root] = root;
		roots.AddFolderName(CppRootPathFolder.Compiler, "Clang");
		roots[CppRootPathFolder.Compiler] = DirectoryReference.Combine(root.ParentDirectory!, "LLVM");
		roots.AddFolderName(CppRootPathFolder.PlatformSDK, "Win64SDK");
		roots[CppRootPathFolder.PlatformSDK] = DirectoryReference.Combine(root, "Engine", "Extras", "WhyInclude");
		return roots;
	}

	private static Action WioCompile(DirectoryReference root, string name, CppRootPaths roots)
	{
		Action action = new(ActionType.Compile) { RootPaths = roots };
		action.ProducedItems.Add(FileItem.GetItemByFileReference(FileReference.Combine(root, "Intermediate", name + ".wio")));
		return action;
	}

	private static string Slashed(FileSystemReference reference) => reference.FullName.Replace('\\', '/');

	[TestMethod]
	public void TestVfsRootsAreThoseTheWioCompilesAreSpelledWith()
	{
		DirectoryReference root = DirectoryReference.Combine(new DirectoryReference(Path.GetTempPath()), "IWYUModeTests", "Root");
		CppRootPaths first = VfsRoots(root);
		CppRootPaths second = VfsRoots(root);
		second.AddFolderName(CppRootPathFolder.Toolchain, "MSVC");
		second[CppRootPathFolder.Toolchain] = DirectoryReference.Combine(root.ParentDirectory!, "MSVC");
		// A link action's roots, and those of a compile writing no .wio, are not what any .wio is spelled with
		Action link = new(ActionType.Link) { RootPaths = new() { UseVfs = true } };
		link.RootPaths.AddExtraPath(("Other", DirectoryReference.Combine(root.ParentDirectory!, "Other").FullName));
		link.ProducedItems.Add(FileItem.GetItemByFileReference(FileReference.Combine(root, "Binaries", "A.exe")));

		CppRootPaths? vfsRoots = IWYUMode.FindWhyIncludeVfsRoots([link, WioCompile(root, "A.cpp", first), WioCompile(root, "B.cpp", first), WioCompile(root, "C.cpp", second)]);
		Assert.IsNotNull(vfsRoots);
		string vfs = Slashed(CppRootPaths.VfsRootDirectory.ParentDirectory!);
		CollectionAssert.AreEqual(new[]
		{
			("Clang", vfs + "/Clang", Slashed(DirectoryReference.Combine(root.ParentDirectory!, "LLVM"))),
			("MSVC", vfs + "/MSVC", Slashed(DirectoryReference.Combine(root.ParentDirectory!, "MSVC"))),
			("Win64SDK", vfs + "/Win64SDK", Slashed(DirectoryReference.Combine(root, "Engine", "Extras", "WhyInclude"))),
			("Root", vfs + "/Root", Slashed(root)),
		}, IWYUMode.GetWhyIncludeVfsRoots(vfsRoots));

		// Without VFS the .wio files spell local paths, and there is nothing to map
		Assert.IsNull(IWYUMode.FindWhyIncludeVfsRoots([WioCompile(root, "A.cpp", VfsRoots(root, useVfs: false))]));
	}

	[TestMethod]
	public void TestManifestWorkingDirectoryIsSpelledAsTheWioCompilesSpellIt()
	{
		DirectoryReference root = DirectoryReference.Combine(new DirectoryReference(Path.GetTempPath()), "IWYUModeTests", "Root");
		DirectoryReference workingDirectory = DirectoryReference.Combine(root, "Engine", "Source");
		string vfs = Slashed(CppRootPaths.VfsRootDirectory.ParentDirectory!);

		// A compile writing no .wio does not decide it
		Action other = new(ActionType.Compile) { RootPaths = VfsRoots(root), WorkingDirectory = root };
		other.ProducedItems.Add(FileItem.GetItemByFileReference(FileReference.Combine(root, "Intermediate", "A.obj")));
		Action vfsCompile = WioCompile(root, "A.cpp", VfsRoots(root));
		vfsCompile.WorkingDirectory = workingDirectory;
		Assert.AreEqual(vfs + "/Root/Engine/Source", IWYUMode.FindWhyIncludeWorkingDirectory([other, vfsCompile]));

		// Without VFS it is the local directory, with forward slashes and no trailing slash
		Action localCompile = WioCompile(root, "A.cpp", VfsRoots(root, useVfs: false));
		localCompile.WorkingDirectory = workingDirectory;
		Assert.AreEqual(Slashed(workingDirectory), IWYUMode.FindWhyIncludeWorkingDirectory([localCompile]));

		Assert.IsNull(IWYUMode.FindWhyIncludeWorkingDirectory([other]));
	}

	[TestMethod]
	public void TestManifestPathsAreSpelledAsTheWioFilesSpellThem()
	{
		DirectoryReference root = DirectoryReference.Combine(new DirectoryReference(Path.GetTempPath()), "IWYUModeTests", "Root");
		CppRootPaths vfsRoots = VfsRoots(root);
		string vfs = Slashed(CppRootPaths.VfsRootDirectory.ParentDirectory!);
		// The root itself is the root's virtual directory, and WhyInclude's directory is under the root, which comes last
		Assert.AreEqual(vfs + "/Root", IWYUMode.ToWhyIncludePath(root, vfsRoots));
		Assert.AreEqual(vfs + "/Root/Engine/Source/Runtime/Core/Public/CoreMinimal.h", IWYUMode.ToWhyIncludePath(FileReference.Combine(root, "Engine", "Source", "Runtime", "Core", "Public", "CoreMinimal.h"), vfsRoots));
		Assert.AreEqual(vfs + "/Win64SDK/WhyInclude.imp", IWYUMode.ToWhyIncludePath(FileReference.Combine(root, "Engine", "Extras", "WhyInclude", "WhyInclude.imp"), vfsRoots));
		Assert.AreEqual(vfs + "/Clang/lib/clang/20/include", IWYUMode.ToWhyIncludePath(DirectoryReference.Combine(root.ParentDirectory!, "LLVM", "lib", "clang", "20", "include"), vfsRoots));
		// A path under no root stays local, and without VFS every path does
		FileReference outside = FileReference.Combine(root.ParentDirectory!, "Outside", "A.h");
		Assert.AreEqual(outside.FullName, IWYUMode.ToWhyIncludePath(outside, vfsRoots));
		Assert.AreEqual(root.FullName, IWYUMode.ToWhyIncludePath(root, null));
		Assert.AreEqual(root.FullName, IWYUMode.ToWhyIncludePath(root, VfsRoots(root, useVfs: false)));
	}

	[TestMethod]
	public void TestVfsRootsAreWrittenBesideTheManifestOnlyWithVfs()
	{
		DirectoryReference directory = DirectoryReference.Combine(new DirectoryReference(Path.GetTempPath()), $"IWYUModeTests_{Guid.NewGuid():N}");
		DirectoryReference root = DirectoryReference.Combine(directory, "Root");
		FileReference manifest = FileReference.Combine(directory, "Intermediate", "BlankProgram.WhyInclude.json");
		FileReference location = IWYUMode.GetWhyIncludeVfsRootsLocation(manifest);
		Assert.AreEqual(FileReference.Combine(directory, "Intermediate", "BlankProgram.WhyInclude.Vfs.json"), location);
		try
		{
			CppRootPaths vfsRoots = VfsRoots(root);
			string vfs = Slashed(CppRootPaths.VfsRootDirectory.ParentDirectory!);
			IWYUMode.WriteWhyIncludeVfsRoots(manifest, vfsRoots, NullLogger.Instance);
			Assert.AreEqual("{\"SchemaVersion\":1,\"Roots\":["
				+ $"{{\"Id\":\"Clang\",\"Vfs\":\"{vfs}/Clang\",\"Local\":\"{Slashed(DirectoryReference.Combine(directory, "LLVM"))}\"}},"
				+ $"{{\"Id\":\"Win64SDK\",\"Vfs\":\"{vfs}/Win64SDK\",\"Local\":\"{Slashed(DirectoryReference.Combine(root, "Engine", "Extras", "WhyInclude"))}\"}},"
				+ $"{{\"Id\":\"Root\",\"Vfs\":\"{vfs}/Root\",\"Local\":\"{Slashed(root)}\"}}]}}",
				FileReference.ReadAllText(location));

			// The same roots leave the file as it is
			DateTime written = DateTime.UtcNow.AddHours(-1);
			File.SetLastWriteTimeUtc(location.FullName, written);
			IWYUMode.WriteWhyIncludeVfsRoots(manifest, VfsRoots(root), NullLogger.Instance);
			Assert.AreEqual(written, File.GetLastWriteTimeUtc(location.FullName));

			// A target not using VFS has none, so a file left by an earlier VFS build is deleted
			IWYUMode.WriteWhyIncludeVfsRoots(manifest, null, NullLogger.Instance);
			Assert.IsFalse(FileReference.Exists(location));
			IWYUMode.WriteWhyIncludeVfsRoots(manifest, null, NullLogger.Instance);
			Assert.IsFalse(FileReference.Exists(location));
		}
		finally
		{
			if (DirectoryReference.Exists(directory))
			{
				DirectoryReference.Delete(directory, true);
			}
		}
	}
}
