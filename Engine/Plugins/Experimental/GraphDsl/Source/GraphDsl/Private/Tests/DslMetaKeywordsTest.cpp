// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "GraphDsl/DslMetaKeywords.h"
#include "Tests/GraphDslTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::GraphDsl;

BEGIN_DEFINE_SPEC(FGraphDslMetaKeywordsSpec, "GraphDsl.Core.MetaKeywords", GraphDslTest::Flags)
	// ExtractPair with every test capability enabled.
	Meta::EDslMetaExtract Extract(const TCHAR* MetaName, const FDslForm& Value,
		Meta::FDslMetaValues& OutValues, FString& OutIssue,
		const TArray<FString>& Supported = { TEXT("pos"), TEXT("pinned"), TEXT("event"), TEXT("class") })
	{
		return Meta::ExtractPair(MetaName, Value, Supported, OutValues, OutIssue);
	}
END_DEFINE_SPEC(FGraphDslMetaKeywordsSpec)

void FGraphDslMetaKeywordsSpec::Define()
{
	Describe(TEXT("Table"), [this]()
	{
		It(TEXT("finds keywords case-insensitively, like every core meta comparison"), [this]()
		{
			const Meta::FDslMetaKeywordDesc* Pos = Meta::FindMetaKeyword(TEXT("POS"));
			if (TestNotNull(TEXT("POS found"), Pos))
			{
				TestTrue(TEXT("it is pos"), Pos->Keyword == Meta::EDslMetaKeyword::Pos);
				TestTrue(TEXT("advisory"), Pos->bAdvisory);
			}
			const Meta::FDslMetaKeywordDesc* Event = Meta::FindMetaKeyword(TEXT("event"));
			if (TestNotNull(TEXT("event found"), Event))
			{
				TestFalse(TEXT("semantic, not advisory"), Event->bAdvisory);
			}
			const Meta::FDslMetaKeywordDesc* Id = Meta::FindMetaKeyword(TEXT("id"));
			if (TestNotNull(TEXT("id found"), Id))
			{
				TestTrue(TEXT("service-owned"), Id->bServiceOwned);
			}
			TestNull(TEXT("unknown keyword is null"), Meta::FindMetaKeyword(TEXT("bogus")));
			TestNull(TEXT("note left the table (notes are trailing ';' comments)"), Meta::FindMetaKeyword(TEXT("note")));
		});
	});

	Describe(TEXT("ExtractPair"), [this]()
	{
		It(TEXT("applies a well-formed :!pos and drops a malformed one with the canonical warning"), [this]()
		{
			Meta::FDslMetaValues Values;
			FString Issue;
			const FDslForm Good = FDslForm::MakeArray({ FDslForm::MakeInt(3), FDslForm::MakeInt(-7) });
			TestTrue(TEXT("applied"), Extract(TEXT("pos"), Good, Values, Issue) == Meta::EDslMetaExtract::Applied);
			TestTrue(TEXT("value set"), Values.Pos.IsSet() && Values.Pos.GetValue() == FIntPoint(3, -7));

			Meta::FDslMetaValues Dropped;
			const FDslForm Bad = FDslForm::MakeArray({ FDslForm::MakeInt(3) });
			TestTrue(TEXT("ignored"), Extract(TEXT("pos"), Bad, Dropped, Issue) == Meta::EDslMetaExtract::Ignored);
			TestFalse(TEXT("nothing half-applied"), Dropped.Pos.IsSet());
			TestTrue(TEXT("canonical text"), Issue.Contains(TEXT(":!pos expects [x y] with two numbers")));
		});

		It(TEXT("drops a retired :!note pair as an unknown keyword"), [this]()
		{
			/** Notes use trailing ';' comments. :!note is not a recognized metadata keyword and
			 * therefore follows the unknown-keyword policy. */
			Meta::FDslMetaValues Values;
			FString Issue;
			TestTrue(TEXT("ignored"),
				Extract(TEXT("note"), FDslForm::MakeString(TEXT("hi")), Values, Issue) == Meta::EDslMetaExtract::Ignored);
			TestTrue(TEXT("canonical text"), Issue.Contains(TEXT("unknown metadata keyword ':!note'")));
		});

		It(TEXT("takes :!pinned as a real bool only"), [this]()
		{
			Meta::FDslMetaValues Values;
			FString Issue;
			TestTrue(TEXT("bool applies"),
				Extract(TEXT("pinned"), FDslForm::MakeBool(true), Values, Issue) == Meta::EDslMetaExtract::Applied);
			TestTrue(TEXT("pinned set"), Values.Pinned.IsSet() && Values.Pinned.GetValue());

			Meta::FDslMetaValues Dropped;
			TestTrue(TEXT("a typo symbol drops"),
				Extract(TEXT("pinned"), FDslForm::MakeSymbol(TEXT("ture")), Dropped, Issue) == Meta::EDslMetaExtract::Ignored);
			TestTrue(TEXT("canonical text"), Issue.Contains(TEXT(":!pinned expects true or false")));
		});

		It(TEXT("hard-errors a malformed :!event (semantic, not advisory)"), [this]()
		{
			Meta::FDslMetaValues Values;
			FString Issue;
			TestTrue(TEXT("name applies"),
				Extract(TEXT("event"), FDslForm::MakeSymbol(TEXT("Custom|Evt")), Values, Issue) == Meta::EDslMetaExtract::Applied);
			TestTrue(TEXT("event set"), Values.EventName.IsSet() && Values.EventName.GetValue() == TEXT("Custom|Evt"));

			Meta::FDslMetaValues Dropped;
			TestTrue(TEXT("a literal errors"),
				Extract(TEXT("event"), FDslForm::MakeInt(42), Dropped, Issue) == Meta::EDslMetaExtract::Error);
			TestTrue(TEXT("canonical text"), Issue.Contains(TEXT(":!event expects an event name")));
		});

		It(TEXT("hard-errors a malformed :!class (semantic, not advisory)"), [this]()
		{
			Meta::FDslMetaValues Values;
			FString Issue;
			TestTrue(TEXT("path applies"),
				Extract(TEXT("class"), FDslForm::MakeSymbol(TEXT("/Script/Engine.Actor")), Values, Issue) == Meta::EDslMetaExtract::Applied);
			TestTrue(TEXT("path set"), Values.DeclaringClassPath.IsSet()
				&& Values.DeclaringClassPath.GetValue() == TEXT("/Script/Engine.Actor"));

			Meta::FDslMetaValues Dropped;
			TestTrue(TEXT("a literal errors"),
				Extract(TEXT("class"), FDslForm::MakeInt(42), Dropped, Issue) == Meta::EDslMetaExtract::Error);
			TestFalse(TEXT("nothing half-applied"), Dropped.DeclaringClassPath.IsSet());
			TestTrue(TEXT("canonical text"), Issue.Contains(TEXT(":!class expects a class path")));
		});

		It(TEXT("applies :!version and :!enabled and hard-errors malformed values (semantic)"), [this]()
		{
			const TArray<FString> Supported = { TEXT("version"), TEXT("enabled") };
			Meta::FDslMetaValues Values;
			FString Issue;
			TestTrue(TEXT("version string applies"),
				Extract(TEXT("version"), FDslForm::MakeString(TEXT("1.3")), Values, Issue, Supported) == Meta::EDslMetaExtract::Applied);
			TestTrue(TEXT("version set"), Values.Version.IsSet() && Values.Version.GetValue() == TEXT("1.3"));
			TestTrue(TEXT("enabled bool applies"),
				Extract(TEXT("enabled"), FDslForm::MakeBool(false), Values, Issue, Supported) == Meta::EDslMetaExtract::Applied);
			TestTrue(TEXT("enabled set"), Values.Enabled.IsSet() && !Values.Enabled.GetValue());

			Meta::FDslMetaValues Dropped;
			TestTrue(TEXT("a list version errors"),
				Extract(TEXT("version"), FDslForm::MakeList({}), Dropped, Issue, Supported) == Meta::EDslMetaExtract::Error);
			TestTrue(TEXT("canonical text"), Issue.Contains(TEXT(":!version expects a version")));
			TestTrue(TEXT("a typo symbol errors (dropping would re-enable the node)"),
				Extract(TEXT("enabled"), FDslForm::MakeSymbol(TEXT("ture")), Dropped, Issue, Supported) == Meta::EDslMetaExtract::Error);
			TestTrue(TEXT("canonical text"), Issue.Contains(TEXT(":!enabled expects true or false")));
		});

		It(TEXT("drops an unsupported keyword with a warning, valid value or not"), [this]()
		{
			// This capability list recognizes :!pinned but does not support it.
			Meta::FDslMetaValues Values;
			FString Issue;
			const TArray<FString> PcgSupported = { TEXT("pos") };
			TestTrue(TEXT("ignored"),
				Extract(TEXT("pinned"), FDslForm::MakeBool(true), Values, Issue, PcgSupported) == Meta::EDslMetaExtract::Ignored);
			TestFalse(TEXT("not applied"), Values.Pinned.IsSet());
			TestTrue(TEXT("canonical text"), Issue.Contains(TEXT(":!pinned is not supported here")));
		});

		It(TEXT("drops an unknown keyword with a warning"), [this]()
		{
			Meta::FDslMetaValues Values;
			FString Issue;
			TestTrue(TEXT("ignored"),
				Extract(TEXT("bogus"), FDslForm::MakeBool(true), Values, Issue) == Meta::EDslMetaExtract::Ignored);
			TestTrue(TEXT("canonical text"), Issue.Contains(TEXT("unknown metadata keyword ':!bogus'")));
		});

		It(TEXT("drops a direct :!id (the service strips it before any domain)"), [this]()
		{
			Meta::FDslMetaValues Values;
			FString Issue;
			TestTrue(TEXT("ignored"),
				Extract(TEXT("id"), FDslForm::MakeString(TEXT("/Some/Path")), Values, Issue) == Meta::EDslMetaExtract::Ignored);
			TestTrue(TEXT("names :!id"), Issue.Contains(TEXT(":!id")));
		});
	});

	Describe(TEXT("Append"), [this]()
	{
		It(TEXT("emits the pair shapes ExtractPair reads back"), [this]()
		{
			TArray<FDslForm> Items;
			Meta::AppendPos(Items, FIntPoint(3, -7));
			Meta::AppendPinned(Items);
			Meta::AppendEvent(Items, TEXT("Custom|Evt"));
			if (!TestEqual(TEXT("six items (pos, pinned, event)"), Items.Num(), 6))
			{
				return;
			}
			TestTrue(TEXT("pos keyword"), Items[0].StringValue == Meta::PosToken);
			TestTrue(TEXT("pos array"), Items[1].Kind == EDslFormKind::Array && Items[1].Items.Num() == 2
				&& Items[1].Items[0].IntValue == 3 && Items[1].Items[1].IntValue == -7);
			TestTrue(TEXT("pinned pair"), Items[2].StringValue == Meta::PinnedToken
				&& Items[3].Kind == EDslFormKind::Bool && Items[3].bBoolValue);
			TestTrue(TEXT("event pair"), Items[4].StringValue == Meta::EventToken
				&& Items[5].Kind == EDslFormKind::Symbol && Items[5].StringValue == TEXT("Custom|Evt"));

			TArray<FDslForm> ClassPair;
			Meta::AppendClass(ClassPair, TEXT("/Script/Engine.Actor"));
			TestTrue(TEXT("class pair"), ClassPair.Num() == 2
				&& ClassPair[0].StringValue == Meta::ClassToken
				&& ClassPair[1].Kind == EDslFormKind::Symbol
				&& ClassPair[1].StringValue == TEXT("/Script/Engine.Actor"));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
