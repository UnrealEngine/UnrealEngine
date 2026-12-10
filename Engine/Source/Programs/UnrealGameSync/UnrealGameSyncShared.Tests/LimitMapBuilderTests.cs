// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Linq;
using Xunit;

namespace UnrealGameSync.Tests;

/// <summary>
/// The limit map is only an optimization: it must never exclude a file the local filter would keep, so anything these tests
/// cannot show to be exact has to be left out of the map.
/// </summary>
public sealed class LimitMapBuilderTests
{
	static readonly string[] s_simpleView =
	[
		"//depot/Main/... //ws/...",
	];

	static List<string> Exclusions(LimitMapResult result) => result.Entries.Skip(1).ToList();

	[Fact]
	public void RootedRuleBecomesDepotRule()
	{
		LimitMapResult result = LimitMapBuilder.Build(["-/Docs/..."], s_simpleView);

		Assert.Null(result.DisabledReason);
		Assert.Equal(["//...", "-//depot/Main/Docs/..."], result.Entries);
	}

	[Fact]
	public void ManyViewLinesWithTheSameLayoutCollapseToOneBase()
	{
		string[] view =
		[
			"//depot/Main/%%1 //ws/%%1",
			"//depot/Main/Engine/... //ws/Engine/...",
			"//depot/Main/Game/... //ws/Game/...",
			"//depot/Main/Game/Build/File.txt //ws/Game/Build/File.txt",
			"-//depot/Main/Game/Hidden/... //ws/Game/Hidden/...",
		];

		LimitMapResult result = LimitMapBuilder.Build(["-/Docs/..."], view);

		Assert.Equal(["//depot/Main/"], result.Bases);
		Assert.Equal(["-//depot/Main/Docs/..."], Exclusions(result));
	}

	[Fact]
	public void RulesAreRepeatedForEveryMappedDepotRoot()
	{
		string[] view =
		[
			"//depot/Main/Engine/... //ws/Engine/...",
			"//other/Branch/Samples/Titan/... //ws/Samples/Titan/...",
		];

		LimitMapResult result = LimitMapBuilder.Build(["-*.uasset"], view);

		Assert.Equal(["//depot/Main/", "//other/Branch/"], result.Bases);
		Assert.Contains("-//depot/Main/.../*.uasset", result.Entries);
		Assert.Contains("-//other/Branch/.../*.uasset", result.Entries);
	}

	[Fact]
	public void FileMaskAppliesAtAnyDepthIncludingTheRoot()
	{
		LimitMapResult result = LimitMapBuilder.Build(["-*.umap"], s_simpleView);

		Assert.Equal(["-//depot/Main/.../*.umap", "-//depot/Main/*.umap"], Exclusions(result));
	}

	[Fact]
	public void MiddleWildcardAlsoGetsTheZeroDirectoryForm()
	{
		// Perforce's "a/.../b" needs at least one directory between a and b; the local filter's does not
		LimitMapResult result = LimitMapBuilder.Build(["-/ThirdParty/.../Android/..."], s_simpleView, new LimitMapOptions { AllowWildcardDirectories = true });

		Assert.Equal(["-//depot/Main/ThirdParty/.../Android/...", "-//depot/Main/ThirdParty/Android/..."], Exclusions(result));
	}

	[Fact]
	public void RulesWithAWildcardDirectoryInTheMiddleAreLeftToTheLocalFilterByDefault()
	{
		LimitMapResult result = LimitMapBuilder.Build(["-/Docs/...", "-/Plugins/.../Content/L10N/..."], s_simpleView);

		Assert.Equal(["-//depot/Main/Docs/..."], Exclusions(result));
		Assert.Contains(result.Skipped, x => x.Rule == "-/Plugins/.../Content/L10N/...");
	}

	[Fact]
	public void LeadingWildcardDirectoryIsLeftToTheLocalFilterByDefault()
	{
		LimitMapResult result = LimitMapBuilder.Build(["-/Docs/...", "-.../Platform/..."], s_simpleView);

		Assert.Equal(["-//depot/Main/Docs/..."], Exclusions(result));
		Assert.Contains(result.Skipped, x => x.Rule == "-.../Platform/...");
	}

	[Fact]
	public void LeadingWildcardDirectoryCanBeEnabled()
	{
		LimitMapResult result = LimitMapBuilder.Build(["-.../Platform/..."], s_simpleView, new LimitMapOptions { AllowWildcardDirectories = true });

		Assert.Equal(["-//depot/Main/.../Platform/...", "-//depot/Main/Platform/..."], Exclusions(result));
	}

	[Fact]
	public void IncludeRulesAreTranslatedInOrder()
	{
		LimitMapResult result = LimitMapBuilder.Build(["-/Docs/...", "/Docs/Keep/..."], s_simpleView);

		Assert.Null(result.DisabledReason);
		Assert.Equal(["//...", "-//depot/Main/Docs/...", "//depot/Main/Docs/Keep/..."], result.Entries);
	}

	[Fact]
	public void AnIncludeRuleThatCannotBeTranslatedDisablesTheMap()
	{
		// It could bring back files that an earlier exclusion in the map removed
		LimitMapResult result = LimitMapBuilder.Build(["-/Docs/...", ".../Keep/..."], s_simpleView);

		Assert.Empty(result.Entries);
		Assert.NotNull(result.DisabledReason);
	}

	[Fact]
	public void TheLastOccurrenceOfARepeatedEntryWins()
	{
		LimitMapResult result = LimitMapBuilder.Build(["-/Docs/...", "/Docs/...", "-/Docs/...", "-/Other/..."], s_simpleView);

		Assert.Equal(["//...", "//depot/Main/Docs/...", "-//depot/Main/Docs/...", "-//depot/Main/Other/..."], result.Entries);
	}

	[Fact]
	public void TooManyEntriesKeepsEveryIncludeAndTheEarliestExclusions()
	{
		string[] rules = Enumerable.Range(0, 20).Select(x => $"-/Dir{x}/...").Append("/Dir1/Keep/...").ToArray();

		LimitMapResult result = LimitMapBuilder.Build(rules, s_simpleView, new LimitMapOptions { MaxEntries = 5 });

		Assert.Equal(["//...", "-//depot/Main/Dir0/...", "-//depot/Main/Dir1/...", "-//depot/Main/Dir2/...", "//depot/Main/Dir1/Keep/..."], result.Entries);
		Assert.Contains(result.Skipped, x => x.Reason == "over the size limit");
	}

	[Fact]
	public void TooManyIncludeRulesForTheEntryLimitDisablesTheMap()
	{
		string[] rules = ["-/Dir/...", "/Dir/A/...", "/Dir/B/...", "/Dir/C/...", "/Dir/D/..."];

		LimitMapResult result = LimitMapBuilder.Build(rules, s_simpleView, new LimitMapOptions { MaxEntries = 5 });

		Assert.Empty(result.Entries);
		Assert.NotNull(result.DisabledReason);
	}

	[Fact]
	public void OnlyIncludeRulesMeansNoMap()
	{
		LimitMapResult result = LimitMapBuilder.Build(["/Samples/Lyra/..."], s_simpleView);

		Assert.Empty(result.Entries);
		Assert.NotNull(result.DisabledReason);
	}

	[Theory]
	[InlineData("-/Odd@Name/...")]
	[InlineData("-/Odd#Name/...")]
	[InlineData("-/Odd%Name/...")]
	[InlineData("-/What?/...")]
	[InlineData("-/Has Space/...")]
	[InlineData("-/Pat...tern/*.txt")]
	[InlineData("-/Tab\tName/...")]
	[InlineData("-/Return\rName/...")]
	public void RulesWithSpecialCharactersAreSkipped(string rule)
	{
		LimitMapResult result = LimitMapBuilder.Build([rule, "-/Docs/..."], s_simpleView);

		Assert.Equal(["-//depot/Main/Docs/..."], Exclusions(result));
		Assert.Contains(result.Skipped, x => x.Rule == rule);
	}

	[Fact]
	public void ARemappedViewKeepsFileMasksButDropsPathRules()
	{
		string[] view =
		[
			"//depot/Main/... //ws/...",
			"//elsewhere/Stuff/... //ws/Docs/...", // Not the same layout: depot Stuff/x appears as Docs/x
		];

		LimitMapResult result = LimitMapBuilder.Build(["-/Docs/...", "-*.uasset"], view);

		Assert.DoesNotContain(Exclusions(result), x => x.Contains("Docs", System.StringComparison.Ordinal));
		Assert.Contains("-//depot/Main/.../*.uasset", result.Entries);
		Assert.Contains(result.Skipped, x => x.Rule == "-/Docs/...");
	}

	[Fact]
	public void ExclusionLinesInTheViewAreIgnored()
	{
		string[] view =
		[
			"//depot/Main/... //ws/...",
			"-//depot/Main/Docs/... //ws/Docs/...",
		];

		LimitMapResult result = LimitMapBuilder.Build(["-/Docs/..."], view);

		Assert.Equal(["-//depot/Main/Docs/..."], Exclusions(result));
	}

	[Fact]
	public void CommentsAndBlankLinesAreIgnored()
	{
		LimitMapResult result = LimitMapBuilder.Build(["; a comment", "", "# another", "-/Docs/..."], s_simpleView);

		Assert.Equal(["-//depot/Main/Docs/..."], Exclusions(result));
		Assert.Empty(result.Skipped);
	}

	[Fact]
	public void TheNumberOfEntriesIsCapped()
	{
		string[] rules = Enumerable.Range(0, 20).Select(x => $"-/Dir{x}/...").ToArray();

		LimitMapResult result = LimitMapBuilder.Build(rules, s_simpleView, new LimitMapOptions { MaxEntries = 5 });

		Assert.Equal(5, result.Entries.Count);
		Assert.Equal("//...", result.Entries[0]);
		Assert.Contains(result.Skipped, x => x.Reason == "over the size limit");
	}

	[Fact]
	public void TheTotalLengthOfTheEntriesIsCapped()
	{
		// The include-all entry and the include take 32 characters and each exclusion 23, so only two exclusions fit in 100
		string[] rules = Enumerable.Range(10, 20).Select(x => $"-/Dir{x}/...").Append("/Dir11/Keep/...").ToArray();

		LimitMapResult result = LimitMapBuilder.Build(rules, s_simpleView, new LimitMapOptions { MaxEntries = 100, MaxTotalLength = 100 });

		Assert.Equal(["//...", "-//depot/Main/Dir10/...", "-//depot/Main/Dir11/...", "//depot/Main/Dir11/Keep/..."], result.Entries);
		Assert.True(result.Entries.Sum(x => x.Length) <= 100);
	}

	[Fact]
	public void NothingTranslatableMeansNoMap()
	{
		LimitMapResult result = LimitMapBuilder.Build(["-.../Platform/..."], s_simpleView);

		Assert.Empty(result.Entries);
		Assert.NotNull(result.DisabledReason);
	}

	[Fact]
	public void AnUnparseableViewMeansNoMap()
	{
		LimitMapResult result = LimitMapBuilder.Build(["-/Docs/..."], ["this is not a view line at all and has too many parts"]);

		Assert.Empty(result.Entries);
		Assert.NotNull(result.DisabledReason);
	}

	[Fact]
	public void DuplicatesAreRemovedIgnoringCase()
	{
		LimitMapResult result = LimitMapBuilder.Build(["-/Docs/...", "-/docs/..."], s_simpleView);

		Assert.Single(Exclusions(result));
	}

	[Fact]
	public void RootedRulesAreRelativeToTheProjectFolder()
	{
		// The local filter sees //depot/Main/Docs/File.txt as Docs/File.txt when the project sits in the workspace's Main folder
		string[] view = ["//depot/... //ws/..."];

		LimitMapResult result = LimitMapBuilder.Build(["-/Docs/..."], view, new LimitMapOptions { BranchPath = "/Main" });

		Assert.Equal(["//depot/Main/"], result.Bases);
		Assert.Equal(["-//depot/Main/Docs/..."], Exclusions(result));
	}

	[Fact]
	public void MappingsInsideTheProjectFolderAreMadeRelativeToIt()
	{
		string[] view =
		[
			"//depot/Main/... //ws/Main/...",
			"//depot/Other/... //ws/Other/...", // outside the project folder: none of its files are synced
		];

		LimitMapResult result = LimitMapBuilder.Build(["-/Docs/..."], view, new LimitMapOptions { BranchPath = "/Main" });

		Assert.Equal(["//depot/Main/"], result.Bases);
		Assert.Equal(["-//depot/Main/Docs/..."], Exclusions(result));
	}

	[Fact]
	public void OverlappingMappingsWithDifferentLayoutsDropPathRules()
	{
		// The later mapping wins, so //depot/Main/Docs/File.txt is Docs/File.txt in the workspace, not Main/Docs/File.txt
		string[] view =
		[
			"//depot/... //ws/...",
			"//depot/Main/... //ws/...",
		];

		LimitMapResult result = LimitMapBuilder.Build(["-/Main/Docs/...", "-*.uasset"], view);

		Assert.Contains(result.Skipped, x => x.Rule == "-/Main/Docs/...");
		Assert.DoesNotContain(Exclusions(result), x => x.Contains("Docs", System.StringComparison.Ordinal));
		Assert.Contains("-//depot/.../*.uasset", result.Entries);
	}

	[Fact]
	public void FileMasksAreDroppedWhenAMappingRenamesAFile()
	{
		string[] view =
		[
			"//depot/Main/... //ws/...",
			"//depot/Main/Old.uasset //ws/New.txt",
		];

		LimitMapResult result = LimitMapBuilder.Build(["-*.uasset", "-/Docs/..."], view);

		Assert.Contains(result.Skipped, x => x.Rule == "-*.uasset");
		Assert.DoesNotContain(Exclusions(result), x => x.Contains("uasset", System.StringComparison.Ordinal));
	}

	[Fact]
	public void OnlyTheFirstMinusMarksAnExclusion()
	{
		// The local filter excludes names starting with '+' here, not every .uasset file
		LimitMapResult result = LimitMapBuilder.Build(["-+*.uasset", "-/Docs/..."], s_simpleView);

		Assert.Contains(result.Skipped, x => x.Rule == "-+*.uasset");
		Assert.Equal(["-//depot/Main/Docs/..."], Exclusions(result));
	}

	[Fact]
	public void NamesEndingInADotAreLeftToTheLocalFilter()
	{
		// The local filter reads 'Readme.' as "Readme with no extension"
		LimitMapResult excluded = LimitMapBuilder.Build(["-/Docs/*.", "-/Other/..."], s_simpleView);
		Assert.Contains(excluded.Skipped, x => x.Rule == "-/Docs/*.");

		LimitMapResult included = LimitMapBuilder.Build(["-/Docs/...", "/Docs/Readme."], s_simpleView);
		Assert.Empty(included.Entries);
		Assert.NotNull(included.DisabledReason);
	}

	[Fact]
	public void ASingleFileMovedToAnotherFolderDropsPathRules()
	{
		// Docs/keep.txt appears as keep.txt, so the local filter's -/Docs/... rule doesn't remove it
		string[] view =
		[
			"//depot/Main/... //ws/...",
			"//depot/Main/Docs/keep.txt //ws/keep.txt",
		];

		LimitMapResult result = LimitMapBuilder.Build(["-/Docs/...", "-*.uasset"], view);

		Assert.Contains(result.Skipped, x => x.Rule == "-/Docs/...");
		Assert.Contains("-//depot/Main/.../*.uasset", result.Entries);
	}

	[Fact]
	public void APartialNameMappingThatRenamesFilesDropsFileMasks()
	{
		string[] view =
		[
			"//depot/Main/... //ws/...",
			"//depot/Main/Old* //ws/New*",
		];

		LimitMapResult result = LimitMapBuilder.Build(["-Old*.txt", "-/Docs/..."], view);

		Assert.Contains(result.Skipped, x => x.Rule == "-Old*.txt");
		Assert.DoesNotContain(Exclusions(result), x => x.Contains("Old", System.StringComparison.Ordinal));
	}

	[Fact]
	public void AnUnrootedRuleWithASlashMatchesAtAnyDepth()
	{
		// The local filter matches 'Keep/*.uasset' in any folder, so the map has to as well
		FileFilter filter = WorkspaceUpdate.CreateSyncFileFilter(["-*.uasset", "Keep/*.uasset"]);
		Assert.True(filter.Matches("Keep/Item.uasset"));
		Assert.True(filter.Matches("Engine/Keep/Item.uasset"));

		// By default a rule starting with a wildcard folder is too costly for the server, and an include can't be left out
		LimitMapResult conservative = LimitMapBuilder.Build(["-*.uasset", "Keep/*.uasset"], s_simpleView);
		Assert.Empty(conservative.Entries);
		Assert.NotNull(conservative.DisabledReason);

		LimitMapResult aggressive = LimitMapBuilder.Build(["-*.uasset", "Keep/*.uasset"], s_simpleView, new LimitMapOptions { AllowWildcardDirectories = true });
		Assert.Contains("//depot/Main/.../Keep/*.uasset", aggressive.Entries);
		Assert.Contains("//depot/Main/Keep/*.uasset", aggressive.Entries);

		// An exclusion like it is left to the local filter
		LimitMapResult exclusion = LimitMapBuilder.Build(["-Docs/Temp/...", "-/Other/..."], s_simpleView);
		Assert.Contains(exclusion.Skipped, x => x.Rule == "-Docs/Temp/...");
	}

	[Fact]
	public void AMappingThatAddsANamePrefixDropsFileMasks()
	{
		// OldAsset.uasset appears as NewOldAsset.uasset, which -Old*.uasset doesn't match locally
		string[] view =
		[
			"//depot/Main/... //ws/...",
			"//depot/Main/* //ws/New*",
		];

		LimitMapResult result = LimitMapBuilder.Build(["-Old*.uasset", "-/Docs/..."], view);

		Assert.Contains(result.Skipped, x => x.Rule == "-Old*.uasset");
	}

	[Fact]
	public void AnIncludeOfEverythingAlsoCoversTheRoot()
	{
		LimitMapResult result = LimitMapBuilder.Build(["-*.txt", ".../..."], s_simpleView, new LimitMapOptions { AllowWildcardDirectories = true });

		Assert.Contains("//depot/Main/...", result.Entries);
	}

	[Fact]
	public void AViewTheParserCannotReadDisablesTheMap()
	{
		// A valid view with reordered positional wildcards, which PerforceViewMap can't parse
		LimitMapResult result = LimitMapBuilder.Build(["-/Docs/..."], ["//depot/Main/*/*.c //ws/%%2/%%1.c"]);

		Assert.Empty(result.Entries);
		Assert.NotNull(result.DisabledReason);
	}
}
