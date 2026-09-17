// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "GraphDsl/GraphDslDomain.h"
#include "GraphDsl/GraphDslVocabulary.h"
#include "Tests/GraphDslTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::GraphDsl;

namespace VocabularyTest
{
	// A named domain info carrying just a vocabulary; each case fills in the head lists it needs.
	FGraphDslDomainInfo MakeInfo(const TCHAR* DomainName, TArray<FString> Vocabulary = TArray<FString>())
	{
		FGraphDslDomainInfo Info;
		Info.DomainName = FName(DomainName);
		Info.Vocabulary = MoveTemp(Vocabulary);
		return Info;
	}
}

BEGIN_DEFINE_SPEC(FGraphDslVocabularySpec, "GraphDsl.Vocabulary", GraphDslTest::Flags)
END_DEFINE_SPEC(FGraphDslVocabularySpec)

void FGraphDslVocabularySpec::Define()
{
	Describe(TEXT("ValidateDomainVocabulary"), [this]()
	{
		It(TEXT("rejects a domain declaring a core-reserved head"), [this]()
		{
			const FGraphDslDomainInfo Info = VocabularyTest::MakeInfo(TEXT("BadReserved"), { TEXT("if") });
			FString Error;
			const bool bOk = ValidateDomainVocabulary(Info, Error);
			TestFalse(TEXT("rejected"), bOk);
			TestTrue(TEXT("names the reserved head"), Error.Contains(TEXT("if")));
		});

		It(TEXT("compares vocabulary case-sensitively against the reserved heads"), [this]()
		{
			// Title Case dialect words are legal beside lowercase core keywords.
			const FGraphDslDomainInfo Info = VocabularyTest::MakeInfo(TEXT("TitleCase"), { TEXT("If"), TEXT("Bind") });
			FString Error;
			TestTrue(TEXT("Title Case beside a reserved head validates"), ValidateDomainVocabulary(Info, Error));
		});

		It(TEXT("rejects a container head that is a core-reserved head"), [this]()
		{
			FGraphDslDomainInfo Info = VocabularyTest::MakeInfo(TEXT("ReservedContainer"));
			Info.ContainerHeads = { TEXT("bind") };
			FString Error;
			TestFalse(TEXT("rejected"), ValidateDomainVocabulary(Info, Error));
			TestTrue(TEXT("names the container head"), Error.Contains(TEXT("container head 'bind'")));
		});

		It(TEXT("rejects structural-head drift"), [this]()
		{
			/** The planner reads the head lists independently. Validation prevents inconsistent lists
			 *  from misclassifying an edit. */
			FString Error;

			FGraphDslDomainInfo StrayStatement = VocabularyTest::MakeInfo(TEXT("StrayStatement"), { TEXT("alpha") });
			StrayStatement.StatementHeads = { TEXT("output") };
			TestFalse(TEXT("statement head outside Vocabulary rejected"), ValidateDomainVocabulary(StrayStatement, Error));
			TestTrue(TEXT("names the head"), Error.Contains(TEXT("output")));

			FGraphDslDomainInfo CaseDrift = VocabularyTest::MakeInfo(TEXT("CaseDrift"), { TEXT("Struct") });
			CaseDrift.ValueFormHeads = { TEXT("struct") };
			TestFalse(TEXT("case-variant value-form head rejected (heads match case-sensitively)"), ValidateDomainVocabulary(CaseDrift, Error));

			FGraphDslDomainInfo DoubleClaim = VocabularyTest::MakeInfo(TEXT("DoubleClaim"), { TEXT("output") });
			DoubleClaim.ContainerHeads = { TEXT("output") };
			DoubleClaim.StatementHeads = { TEXT("output") };
			TestFalse(TEXT("container+statement double claim rejected"), ValidateDomainVocabulary(DoubleClaim, Error));

			FGraphDslDomainInfo PrefixOk = VocabularyTest::MakeInfo(TEXT("PrefixOk"), { TEXT("struct") });
			PrefixOk.ValueFormHeads = { TEXT("struct"), TEXT("class:") };
			TestTrue(TEXT("a ':'-terminated prefix entry needs no Vocabulary counterpart"), ValidateDomainVocabulary(PrefixOk, Error));

			FGraphDslDomainInfo StrayDisplay = VocabularyTest::MakeInfo(TEXT("StrayDisplay"), { TEXT("alpha") });
			StrayDisplay.DisplayBlockHeads = { TEXT("stage") };
			TestFalse(TEXT("display-block head outside Vocabulary rejected"), ValidateDomainVocabulary(StrayDisplay, Error));
			TestTrue(TEXT("names the display head"), Error.Contains(TEXT("stage")));
		});

		It(TEXT("rejects an empty value-form prefix"), [this]()
		{
			// A bare ":" would prefix-match every token.
			FGraphDslDomainInfo EmptyPrefix = VocabularyTest::MakeInfo(TEXT("EmptyPrefix"));
			EmptyPrefix.ValueFormHeads = { TEXT(":") };
			FString Error;
			TestFalse(TEXT("bare ':' rejected"), ValidateDomainVocabulary(EmptyPrefix, Error));
			TestTrue(TEXT("names the empty prefix"), Error.Contains(TEXT("empty value-form prefix")));
		});

		It(TEXT("rejects metadata capabilities outside the core table"), [this]()
		{
			/** SupportedMetaKeywords names rows in the core metadata table. Validation prevents a typo
			 *  from declaring a keyword the dialect can never match. */
			FString Error;

			FGraphDslDomainInfo Typo = VocabularyTest::MakeInfo(TEXT("MetaTypo"));
			Typo.SupportedMetaKeywords = { TEXT("pos"), TEXT("nope") };
			TestFalse(TEXT("unknown keyword rejected"), ValidateDomainVocabulary(Typo, Error));
			TestTrue(TEXT("names the keyword"), Error.Contains(TEXT("nope")));

			FGraphDslDomainInfo ServiceOwned = VocabularyTest::MakeInfo(TEXT("MetaId"));
			ServiceOwned.SupportedMetaKeywords = { TEXT("id") };
			TestFalse(TEXT(":!id is service-owned, never a domain capability"), ValidateDomainVocabulary(ServiceOwned, Error));

			FGraphDslDomainInfo Ok = VocabularyTest::MakeInfo(TEXT("MetaOk"));
			Ok.SupportedMetaKeywords = { TEXT("pos"), TEXT("pinned"), TEXT("event") };
			TestTrue(TEXT("the full appliable table validates"), ValidateDomainVocabulary(Ok, Error));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
