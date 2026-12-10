// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Covers the official branch resolution over a small branch graph (no workspace): p4-stream metadata on
// the current branch or an ancestor, its accepted forms, OfficialBranchPatterns, the first-parent
// fallback, the cycle and hop guards; the depot root (p4-depot-path over p4-stream, mappings, the
// DepotPathPrefix override); the change request base (the immediate parent).

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Lore/LoreChangelistService.h"
#include "Lore/LoreOfficialBranch.h"
#include "Parameters/SubmitToolParameters.h"

namespace LoreOfficialBranchTestHelpers
{
	struct FGraph
	{
		TMap<FString, FLoreBranchNode> Nodes;
		FString Current;
		TSet<FString> Failing;
		int32 Lookups = 0;

		FGraph& Add(const FString& InName, const FString& InParent, const FString& InStream = FString())
		{
			FLoreBranchNode Node;
			Node.Id = InName;
			Node.Name = InName;
			Node.ParentId = InParent;
			Node.P4Stream = InStream;
			Nodes.Add(InName, Node);
			if (Current.IsEmpty())
			{
				Current = InName;
			}
			return *this;
		}

		FLoreOfficialBranch Resolve(const FLoreParameters& InParameters)
		{
			return FLoreOfficialBranchResolver::Resolve(FString(), [this](const FString& InKey, FLoreBranchNode& OutNode, FString& OutError)
			{
				++Lookups;
				const FString Key = InKey.IsEmpty() ? Current : InKey;
				const FLoreBranchNode* Node = Nodes.Find(Key);
				if (Node == nullptr || Failing.Contains(Key))
				{
					OutError = TEXT("not found");
					return false;
				}
				OutNode = *Node;
				return true;
			}, InParameters);
		}
	};

	FLoreParameters MakeParameters()
	{
		FLoreParameters Parameters;
		Parameters.OfficialBranchPatterns = { TEXT("main"), TEXT("Release-*") };
		FLoreDepotRootMapping Main;
		Main.Pattern = TEXT("main");
		Main.DepotRoot = TEXT("//Depot/Main/");
		FLoreDepotRootMapping Release;
		Release.Pattern = TEXT("Release-*");
		Release.DepotRoot = TEXT("//Depot/{Branch}");
		Parameters.OfficialBranchDepotRoots = { Main, Release };
		return Parameters;
	}
}

GROUP_TEST_CASE("LoreOfficialBranch", "SubmitTool::Lore::OfficialBranch::p4-stream metadata on an ancestor decides", "[SubmitTool][Lore]")
{
	using namespace LoreOfficialBranchTestHelpers;
	FGraph Graph;
	Graph.Add(TEXT("user/tests"), TEXT("user/dev")).Add(TEXT("user/dev"), TEXT("user/base")).Add(TEXT("user/base"), TEXT("main")).Add(TEXT("main"), FString(), TEXT("//Depot/Main"));

	const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
	CHECK_EQUALS(TEXT("source"), Official.Source == ELoreOfficialBranchSource::Metadata, true);
	CHECK_EQUALS_SENSITIVE(TEXT("branch"), Official.Branch, FString(TEXT("main")));
	CHECK_EQUALS_SENSITIVE(TEXT("stream"), Official.Stream, FString(TEXT("//Depot/Main")));
	CHECK_EQUALS_SENSITIVE(TEXT("depot root"), Official.DepotRoot, FString(TEXT("//Depot/Main/")));
	CHECK_EQUALS_SENSITIVE(TEXT("current"), Official.CurrentBranch, FString(TEXT("user/tests")));
	CHECK_EQUALS_SENSITIVE(TEXT("chain"), FString::Join(Official.Chain, TEXT(">")), FString(TEXT("user/tests>user/dev>user/base>main")));
	CHECK_EQUALS(TEXT("no error"), Official.Error.IsEmpty(), true);
	CHECK_EQUALS_SENSITIVE(TEXT("lex"), FString(LexToString(Official.Source)), FString(TEXT("metadata")));
}

GROUP_TEST_CASE("LoreOfficialBranch", "SubmitTool::Lore::OfficialBranch::The nearest official branch wins and the current branch counts", "[SubmitTool][Lore]")
{
	using namespace LoreOfficialBranchTestHelpers;
	{
		// Validating on a mirrored branch itself.
		FGraph Graph;
		Graph.Add(TEXT("Release-9.00"), TEXT("main"), TEXT("//Depot/Release-9.00/")).Add(TEXT("main"), FString(), TEXT("//Depot/Main"));
		const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
		CHECK_EQUALS_SENSITIVE(TEXT("current branch is official"), Official.Branch, FString(TEXT("Release-9.00")));
		CHECK_EQUALS_SENSITIVE(TEXT("trailing slash dropped"), Official.Stream, FString(TEXT("//Depot/Release-9.00")));
		CHECK_EQUALS_SENSITIVE(TEXT("one trailing slash"), Official.DepotRoot, FString(TEXT("//Depot/Release-9.00/")));
	}
	{
		// A nearer ancestor matches a pattern, a farther one has metadata: the nearer one decides.
		FGraph Graph;
		Graph.Add(TEXT("user/x"), TEXT("Release-9.00")).Add(TEXT("Release-9.00"), TEXT("main")).Add(TEXT("main"), FString(), TEXT("//Depot/Main"));
		const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
		CHECK_EQUALS(TEXT("pattern nearer than metadata"), Official.Source == ELoreOfficialBranchSource::Pattern, true);
		CHECK_EQUALS_SENSITIVE(TEXT("nearest branch"), Official.Branch, FString(TEXT("Release-9.00")));
	}
	{
		// Metadata nearer than a pattern match decides as well.
		FGraph Graph;
		Graph.Add(TEXT("user/x"), TEXT("dev/mirrored")).Add(TEXT("dev/mirrored"), TEXT("Release-9.00"), TEXT("//Depot/Mirrored")).Add(TEXT("Release-9.00"), FString());
		const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
		CHECK_EQUALS(TEXT("metadata nearer than pattern"), Official.Source == ELoreOfficialBranchSource::Metadata, true);
		CHECK_EQUALS_SENSITIVE(TEXT("nearest metadata branch"), Official.Branch, FString(TEXT("dev/mirrored")));
	}
}

GROUP_TEST_CASE("LoreOfficialBranch", "SubmitTool::Lore::OfficialBranch::p4-stream values", "[SubmitTool][Lore]")
{
	struct FRow
	{
		const TCHAR* Value;
		bool bValid;
		const TCHAR* Expected;
	};
	const FRow Rows[] = {
		{ TEXT("//Depot/Main"), true, TEXT("//Depot/Main") },
		{ TEXT("//Depot/Main/"), true, TEXT("//Depot/Main") },
		{ TEXT("  //Depot/Main//  "), true, TEXT("//Depot/Main") },
		{ TEXT("//Depot/Dev/Sub"), true, TEXT("//Depot/Dev/Sub") },
		{ TEXT("main"), false, TEXT("") },
		{ TEXT("/Depot/Main"), false, TEXT("") },
		{ TEXT("//Depot"), false, TEXT("") },
		{ TEXT("//Depot/"), false, TEXT("") },
		{ TEXT("//Depot//Main"), false, TEXT("") },
		{ TEXT("//Depot/Main/..."), false, TEXT("") },
		{ TEXT("//Depot/Ma in"), false, TEXT("") },
		{ TEXT("\\\\Depot\\Main"), false, TEXT("") },
		{ TEXT(""), false, TEXT("") },
	};
	for (const FRow& Row : Rows)
	{
		FString Stream;
		const bool bValid = FLoreOfficialBranchResolver::NormalizeStreamPath(Row.Value, Stream);
		CHECK_EQUALS(*FString::Printf(TEXT("valid: '%s'"), Row.Value), bValid, Row.bValid);
		if (Row.bValid)
		{
			CHECK_EQUALS_SENSITIVE(*FString::Printf(TEXT("normalised: '%s'"), Row.Value), Stream, FString(Row.Expected));
		}
	}
}

GROUP_TEST_CASE("LoreOfficialBranch", "SubmitTool::Lore::OfficialBranch::An invalid p4-stream value is ignored with a warning", "[SubmitTool][Lore]")
{
	using namespace LoreOfficialBranchTestHelpers;
	FGraph Graph;
	// The branch with the invalid value matches no pattern, so the next valid metadata decides.
	Graph.Add(TEXT("user/x"), TEXT("user/mid")).Add(TEXT("user/mid"), TEXT("main"), TEXT("not a stream")).Add(TEXT("main"), FString(), TEXT("//Depot/Main/"));
	const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
	CHECK_EQUALS_SENSITIVE(TEXT("next valid metadata"), Official.Branch, FString(TEXT("main")));
	CHECK_EQUALS(TEXT("source"), Official.Source == ELoreOfficialBranchSource::Metadata, true);
	REQUIRE(Official.Warnings.Num() == 1);
	CHECK(Official.Warnings[0].Contains(TEXT("not a stream")));
}

GROUP_TEST_CASE("LoreOfficialBranch", "SubmitTool::Lore::OfficialBranch::Pattern when no branch has metadata", "[SubmitTool][Lore]")
{
	using namespace LoreOfficialBranchTestHelpers;
	{
		FGraph Graph;
		Graph.Add(TEXT("user/x"), TEXT("user/base")).Add(TEXT("user/base"), TEXT("Release-9.00")).Add(TEXT("Release-9.00"), TEXT("main")).Add(TEXT("main"), FString());
		const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
		CHECK_EQUALS(TEXT("source"), Official.Source == ELoreOfficialBranchSource::Pattern, true);
		CHECK_EQUALS_SENSITIVE(TEXT("first matching ancestor"), Official.Branch, FString(TEXT("Release-9.00")));
		CHECK_EQUALS_SENSITIVE(TEXT("{Branch} substituted"), Official.DepotRoot, FString(TEXT("//Depot/Release-9.00/")));
		CHECK_EQUALS_SENSITIVE(TEXT("stream is the root"), Official.Stream, FString(TEXT("//Depot/Release-9.00")));
	}
	{
		// Patterns match ancestors only: a user branch named like an official one is not official.
		FGraph Graph;
		Graph.Add(TEXT("Release-9.00-mywork"), TEXT("main")).Add(TEXT("main"), FString());
		const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
		CHECK_EQUALS(TEXT("source"), Official.Source == ELoreOfficialBranchSource::Pattern, true);
		CHECK_EQUALS_SENSITIVE(TEXT("ancestor, not current"), Official.Branch, FString(TEXT("main")));
		CHECK_EQUALS_SENSITIVE(TEXT("main root"), Official.DepotRoot, FString(TEXT("//Depot/Main/")));
	}
	{
		// A pattern match without a depot root mapping: official branch known, no root.
		FGraph Graph;
		Graph.Add(TEXT("user/x"), TEXT("main")).Add(TEXT("main"), FString());
		FLoreParameters Parameters = MakeParameters();
		Parameters.OfficialBranchDepotRoots.Reset();
		const FLoreOfficialBranch Official = Graph.Resolve(Parameters);
		CHECK_EQUALS_SENSITIVE(TEXT("branch"), Official.Branch, FString(TEXT("main")));
		CHECK_EQUALS(TEXT("no root"), Official.DepotRoot.IsEmpty(), true);
		CHECK_EQUALS(TEXT("warned"), Official.Warnings.Num(), 1);
	}
}

GROUP_TEST_CASE("LoreOfficialBranch", "SubmitTool::Lore::OfficialBranch::First parent fallback and no parent", "[SubmitTool][Lore]")
{
	using namespace LoreOfficialBranchTestHelpers;
	{
		FGraph Graph;
		Graph.Add(TEXT("user/x"), TEXT("user/base")).Add(TEXT("user/base"), TEXT("trunk")).Add(TEXT("trunk"), FString());
		const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
		CHECK_EQUALS(TEXT("source"), Official.Source == ELoreOfficialBranchSource::FirstParent, true);
		CHECK_EQUALS_SENSITIVE(TEXT("first parent"), Official.Branch, FString(TEXT("user/base")));
		CHECK_EQUALS(TEXT("unmapped root"), Official.DepotRoot.IsEmpty(), true);
		CHECK_EQUALS(TEXT("warned"), Official.Warnings.Num() >= 1, true);
		CHECK_EQUALS_SENSITIVE(TEXT("lex"), FString(LexToString(Official.Source)), FString(TEXT("first_parent")));
	}
	{
		FGraph Graph;
		Graph.Add(TEXT("trunk"), FString());
		const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
		CHECK_EQUALS(TEXT("none"), Official.Source == ELoreOfficialBranchSource::None, true);
		CHECK_EQUALS(TEXT("no branch"), Official.Branch.IsEmpty(), true);
		CHECK_EQUALS(TEXT("no root"), Official.DepotRoot.IsEmpty(), true);
		CHECK_EQUALS(TEXT("not an error"), Official.Error.IsEmpty(), true);
		CHECK_EQUALS_SENSITIVE(TEXT("lex"), FString(LexToString(Official.Source)), FString(TEXT("none")));
	}
}

GROUP_TEST_CASE("LoreOfficialBranch", "SubmitTool::Lore::OfficialBranch::Cycle, hop limit and lookup failure", "[SubmitTool][Lore]")
{
	using namespace LoreOfficialBranchTestHelpers;
	{
		FGraph Graph;
		Graph.Add(TEXT("a"), TEXT("b")).Add(TEXT("b"), TEXT("c")).Add(TEXT("c"), TEXT("a"));
		const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
		CHECK_EQUALS(TEXT("cycle stops"), Graph.Lookups, 4);
		CHECK_EQUALS(TEXT("chain without repeats"), Official.Chain.Num(), 3);
		CHECK_EQUALS(TEXT("falls back to first parent"), Official.Source == ELoreOfficialBranchSource::FirstParent, true);
		CHECK(FString::Join(Official.Warnings, TEXT("|")).Contains(TEXT("loops back")));
	}
	{
		FGraph Graph;
		for (int32 Index = 0; Index < 100; ++Index)
		{
			Graph.Add(FString::Printf(TEXT("b%d"), Index), FString::Printf(TEXT("b%d"), Index + 1));
		}
		Graph.Add(TEXT("b100"), FString(), TEXT("//Depot/Main"));
		const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
		CHECK_EQUALS(TEXT("hop limit"), Graph.Lookups, FLoreOfficialBranchResolver::MaxHops);
		CHECK_EQUALS(TEXT("metadata past the limit is not read"), Official.Source == ELoreOfficialBranchSource::FirstParent, true);
		CHECK(FString::Join(Official.Warnings, TEXT("|")).Contains(TEXT("longer than")));
	}
	{
		FGraph Graph;
		Graph.Add(TEXT("user/x"), TEXT("user/base")).Add(TEXT("user/base"), TEXT("main")).Add(TEXT("main"), FString(), TEXT("//Depot/Main"));
		Graph.Failing.Add(TEXT("main"));
		const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
		// No stack to go on with: the branches read so far decide, and the chain is marked partial.
		CHECK_EQUALS(TEXT("first parent of what was read"), Official.Source == ELoreOfficialBranchSource::FirstParent, true);
		CHECK_EQUALS(TEXT("partial chain"), Official.ChainSource == ELoreBranchChainSource::Partial, true);
		CHECK_EQUALS(TEXT("no root"), Official.DepotRoot.IsEmpty(), true);
		CHECK(FString::Join(Official.Warnings, TEXT("|")).Contains(TEXT("could not read branch 'main'")));
		CHECK_EQUALS_SENSITIVE(TEXT("current still named"), Official.CurrentBranch, FString(TEXT("user/x")));
	}
	{
		FGraph Graph;
		Graph.Add(TEXT("user/x"), TEXT("main"));
		Graph.Failing.Add(TEXT("user/x"));
		const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
		CHECK_EQUALS(TEXT("no current branch"), Official.Source == ELoreOfficialBranchSource::None, true);
		CHECK_EQUALS(TEXT("error"), Official.Error.IsEmpty(), false);
		CHECK_EQUALS(TEXT("attempted"), Official.bAttempted, true);
	}
}

GROUP_TEST_CASE("LoreOfficialBranch", "SubmitTool::Lore::OfficialBranch::Depot root mapping and depot path prefix", "[SubmitTool][Lore]")
{
	using namespace LoreOfficialBranchTestHelpers;
	FLoreParameters Parameters = MakeParameters();
	FLoreDepotRootMapping CatchAll;
	CatchAll.Pattern = TEXT("*");
	CatchAll.DepotRoot = TEXT("//Other/{Branch}/");
	Parameters.OfficialBranchDepotRoots.Add(CatchAll);

	CHECK_EQUALS_SENSITIVE(TEXT("main"), FLoreOfficialBranchResolver::MapDepotRoot(TEXT("main"), Parameters.OfficialBranchDepotRoots), FString(TEXT("//Depot/Main/")));
	CHECK_EQUALS_SENSITIVE(TEXT("{Branch} and slash added"), FLoreOfficialBranchResolver::MapDepotRoot(TEXT("Release-9.10"), Parameters.OfficialBranchDepotRoots), FString(TEXT("//Depot/Release-9.10/")));
	CHECK_EQUALS_SENSITIVE(TEXT("first match wins"), FLoreOfficialBranchResolver::MapDepotRoot(TEXT("trunk"), Parameters.OfficialBranchDepotRoots), FString(TEXT("//Other/trunk/")));
	CHECK_EQUALS_SENSITIVE(TEXT("case-sensitive pattern"), FLoreOfficialBranchResolver::MapDepotRoot(TEXT("Main"), Parameters.OfficialBranchDepotRoots), FString(TEXT("//Other/Main/")));
	CHECK_EQUALS(TEXT("no branch"), FLoreOfficialBranchResolver::MapDepotRoot(FString(), Parameters.OfficialBranchDepotRoots).IsEmpty(), true);
	CHECK_EQUALS(TEXT("no mapping"), FLoreOfficialBranchResolver::MapDepotRoot(TEXT("main"), {}).IsEmpty(), true);

	FLoreOfficialBranch Official;
	Official.Branch = TEXT("main");
	Official.DepotRoot = TEXT("//Depot/Main/");
	Official.Source = ELoreOfficialBranchSource::Metadata;
	CHECK_EQUALS_SENSITIVE(TEXT("derived root"), FLoreOfficialBranchResolver::SelectDepotPathPrefix(Parameters, Official), FString(TEXT("//Depot/Main/")));
	Parameters.DepotPathPrefix = TEXT("//Forced/Root");
	CHECK_EQUALS_SENSITIVE(TEXT("explicit prefix wins"), FLoreOfficialBranchResolver::SelectDepotPathPrefix(Parameters, Official), FString(TEXT("//Forced/Root")));
	Parameters.DepotPathPrefix.Reset();
	CHECK_EQUALS(TEXT("unresolved: local paths"), FLoreOfficialBranchResolver::SelectDepotPathPrefix(Parameters, FLoreOfficialBranch()).IsEmpty(), true);

	CHECK_EQUALS_SENSITIVE(TEXT("stream root"), FLoreOfficialBranchResolver::ToStreamRoot(TEXT("//Depot/Main/")), FString(TEXT("//Depot/Main")));
	CHECK_EQUALS_SENSITIVE(TEXT("stream root no slash"), FLoreOfficialBranchResolver::ToStreamRoot(TEXT("//Depot/Main")), FString(TEXT("//Depot/Main")));

	// The root joins the repository-relative path with exactly one separator.
	CHECK_EQUALS_SENSITIVE(TEXT("join"), FLoreChangelistService::MakeDepotPath(Official.DepotRoot, TEXT("Engine/a.txt"), TEXT("/ws/Engine/a.txt")), FString(TEXT("//Depot/Main/Engine/a.txt")));
	CHECK_EQUALS_SENSITIVE(TEXT("join backslashes"), FLoreChangelistService::MakeDepotPath(TEXT("//Depot/Main"), TEXT("\\Engine\\a.txt"), TEXT("/ws/Engine/a.txt")), FString(TEXT("//Depot/Main/Engine/a.txt")));
	CHECK_EQUALS_SENSITIVE(TEXT("no root: local path"), FLoreChangelistService::MakeDepotPath(FString(), TEXT("Engine/a.txt"), TEXT("/ws/Engine/a.txt")), FString(TEXT("/ws/Engine/a.txt")));
}

GROUP_TEST_CASE("LoreOfficialBranch", "SubmitTool::Lore::OfficialBranch::The depot root comes from p4-depot-path when valid", "[SubmitTool][Lore]")
{
	using namespace LoreOfficialBranchTestHelpers;
	const auto ResolveWith = [](const FString& InDepotPath)
	{
		FGraph Graph;
		Graph.Add(TEXT("user/tests"), TEXT("main")).Add(TEXT("main"), FString(), TEXT("//Depot/Main"));
		Graph.Nodes[TEXT("main")].P4DepotPath = InDepotPath;
		return Graph.Resolve(MakeParameters());
	};

	SECTION("present and different from the stream")
	{
		const FLoreOfficialBranch Official = ResolveWith(TEXT("//Depot/MainVirtual"));
		CHECK_EQUALS_SENSITIVE(TEXT("stream stays p4-stream"), Official.Stream, FString(TEXT("//Depot/Main")));
		CHECK_EQUALS_SENSITIVE(TEXT("root from depot path"), Official.DepotRoot, FString(TEXT("//Depot/MainVirtual/")));
		CHECK_EQUALS_SENSITIVE(TEXT("root source"), Official.DepotRootSource, FString(TEXT("p4-depot-path")));
		CHECK_EQUALS(TEXT("no warning"), Official.Warnings.Num(), 0);
		CHECK(FLoreOfficialBranchResolver::Describe(Official).Contains(TEXT("depot root '//Depot/MainVirtual/' (root from p4-depot-path)")));
		CHECK_EQUALS_SENSITIVE(TEXT("prefix follows the root"), FLoreOfficialBranchResolver::SelectDepotPathPrefix(FLoreParameters(), Official), FString(TEXT("//Depot/MainVirtual/")));
	}

	SECTION("trailing slash or /... accepted")
	{
		CHECK_EQUALS_SENSITIVE(TEXT("slash"), ResolveWith(TEXT("//Depot/Other/")).DepotRoot, FString(TEXT("//Depot/Other/")));
		CHECK_EQUALS_SENSITIVE(TEXT("ellipsis"), ResolveWith(TEXT("//Depot/Other/...")).DepotRoot, FString(TEXT("//Depot/Other/")));
	}

	SECTION("absent: root from the stream")
	{
		const FLoreOfficialBranch Official = ResolveWith(FString());
		CHECK_EQUALS_SENSITIVE(TEXT("root from stream"), Official.DepotRoot, FString(TEXT("//Depot/Main/")));
		CHECK_EQUALS_SENSITIVE(TEXT("root source"), Official.DepotRootSource, FString(TEXT("p4-stream")));
		CHECK_EQUALS(TEXT("no warning"), Official.Warnings.Num(), 0);
	}

	SECTION("invalid: ignored with a warning")
	{
		for (const TCHAR* Invalid : { TEXT("Depot/Main"), TEXT("//Depot"), TEXT("//Depot/Ma in"), TEXT("//Depot/*") })
		{
			const FLoreOfficialBranch Official = ResolveWith(Invalid);
			CHECK_EQUALS_SENSITIVE(*FString::Printf(TEXT("root from stream for '%s'"), Invalid), Official.DepotRoot, FString(TEXT("//Depot/Main/")));
			CHECK_EQUALS_SENSITIVE(TEXT("root source"), Official.DepotRootSource, FString(TEXT("p4-stream")));
			CHECK_EQUALS(TEXT("official branch kept"), Official.Source == ELoreOfficialBranchSource::Metadata, true);
			REQUIRE(Official.Warnings.Num() == 1);
			CHECK(Official.Warnings[0].Contains(TEXT("p4-depot-path")));
			CHECK(Official.Warnings[0].Contains(Invalid));
		}
	}

	SECTION("pattern rule: root from config")
	{
		FGraph Graph;
		Graph.Add(TEXT("user/tests"), TEXT("main")).Add(TEXT("main"), FString());
		const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
		CHECK_EQUALS_SENSITIVE(TEXT("root"), Official.DepotRoot, FString(TEXT("//Depot/Main/")));
		CHECK_EQUALS_SENSITIVE(TEXT("root source"), Official.DepotRootSource, FString(TEXT("config")));
	}
}

GROUP_TEST_CASE("LoreOfficialBranch", "SubmitTool::Lore::OfficialBranch::Review base defaults to the immediate parent branch", "[SubmitTool][Lore]")
{
	using namespace LoreOfficialBranchTestHelpers;

	SECTION("stacked branch: parent, not the official branch")
	{
		FGraph Graph;
		Graph.Add(TEXT("user/tests"), TEXT("user/dev")).Add(TEXT("user/dev"), TEXT("main")).Add(TEXT("main"), FString(), TEXT("//Depot/Main"));
		const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
		CHECK_EQUALS_SENSITIVE(TEXT("official"), Official.Branch, FString(TEXT("main")));
		CHECK_EQUALS_SENSITIVE(TEXT("parent"), Official.ParentBranch, FString(TEXT("user/dev")));
		CHECK_EQUALS_SENSITIVE(TEXT("base = parent"), FLoreOfficialBranchResolver::SelectReviewBase(FString(), Official.ParentBranch), FString(TEXT("user/dev")));
		CHECK_EQUALS_SENSITIVE(TEXT("explicit wins"), FLoreOfficialBranchResolver::SelectReviewBase(TEXT("dev/base"), Official.ParentBranch), FString(TEXT("dev/base")));
	}

	SECTION("branch off the official branch: parent is the official branch")
	{
		FGraph Graph;
		Graph.Add(TEXT("user/dev"), TEXT("main")).Add(TEXT("main"), FString(), TEXT("//Depot/Main"));
		CHECK_EQUALS_SENSITIVE(TEXT("parent"), Graph.Resolve(MakeParameters()).ParentBranch, FString(TEXT("main")));
	}

	SECTION("a lookup failure past the parent still names the parent")
	{
		FGraph Graph;
		Graph.Add(TEXT("user/tests"), TEXT("user/dev")).Add(TEXT("user/dev"), TEXT("main")).Add(TEXT("main"), FString(), TEXT("//Depot/Main"));
		Graph.Failing.Add(TEXT("main"));
		const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
		CHECK_EQUALS(TEXT("official from the branches read"), Official.Source == ELoreOfficialBranchSource::FirstParent, true);
		CHECK_EQUALS(TEXT("no depot root"), Official.DepotRoot.IsEmpty(), true);
		CHECK_EQUALS_SENSITIVE(TEXT("parent"), Official.ParentBranch, FString(TEXT("user/dev")));
	}

	SECTION("no parent: no default base")
	{
		FGraph Graph;
		Graph.Add(TEXT("root"), FString());
		const FLoreOfficialBranch Official = Graph.Resolve(MakeParameters());
		CHECK_EQUALS(TEXT("no parent"), Official.ParentBranch.IsEmpty(), true);
		CHECK_EQUALS(TEXT("no base"), FLoreOfficialBranchResolver::SelectReviewBase(FString(), Official.ParentBranch).IsEmpty(), true);
	}
}

GROUP_TEST_CASE("LoreOfficialBranch", "SubmitTool::Lore::OfficialBranch::A failed metadata read warns, a missing key does not", "[SubmitTool][Lore]")
{
	CHECK_EQUALS(TEXT("missing key: no warning"), FLoreOfficialBranchResolver::DescribeMetadataReadFailure(true, 0, {}, TEXT("user/tests"), TEXT("p4-stream")).IsEmpty(), true);

	const FString Failed = FLoreOfficialBranchResolver::DescribeMetadataReadFailure(false, 7, { TEXT("permission denied") }, TEXT("user/tests"), TEXT("p4-stream"));
	CHECK_EQUALS(TEXT("names the key"), Failed.Contains(TEXT("'p4-stream'")), true);
	CHECK_EQUALS(TEXT("names the branch"), Failed.Contains(TEXT("'user/tests'")), true);
	CHECK_EQUALS(TEXT("carries the error"), Failed.Contains(TEXT("permission denied")), true);
	CHECK_EQUALS(TEXT("says it counts as not set"), Failed.Contains(TEXT("not set")), true);

	const FString NoErrors = FLoreOfficialBranchResolver::DescribeMetadataReadFailure(false, 7, {}, TEXT("user/tests"), TEXT("p4-depot-path"));
	CHECK_EQUALS(TEXT("status without errors"), NoErrors.Contains(TEXT("status 7")), true);
}

#endif
