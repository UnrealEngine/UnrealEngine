// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Guards FTagService against splicing the CL description at a stale cached tag
// span after the description changed without a re-parse (e.g. an async
// changelist refresh): shorter text asserted in RemoveAt, equal-or-longer text
// silently corrupted the description.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Logic/TagService.h"
#include "Parameters/SubmitToolParameters.h"
#include "Models/Tag.h"
#include "Models/TagDefinition.h"

namespace TagServiceTestHelpers
{
	// FTagService over an in-memory description; no changelist service needed.
	class FTestTagService : public FTagService
	{
	public:
		FTestTagService(const FSubmitToolParameters& InParameters, const FString& InDescription)
			: FTagService(InParameters, nullptr)
			, CLDescription(InDescription)
		{}

		FString CLDescription;

	protected:
		virtual FString& GetCLDescription() override { return CLDescription; }
	};

	FTagDefinition MakeReviewerTagDefinition()
	{
		FTagDefinition Reviewers;
		Reviewers.TagId = TEXT("#rb");
		Reviewers.ValueDelimiter = TEXT(", ");
		Reviewers.MinValues = 0;
		Reviewers.MaxValues = 255;
		return Reviewers;
	}

	FSubmitToolParameters MakeParamsWithReviewerTag()
	{
		FSubmitToolParameters Params;
		Params.AvailableTags.Add(MakeReviewerTagDefinition());
		return Params;
	}

	int32 CountOccurrences(const FString& Haystack, const TCHAR* Needle)
	{
		int32 Count = 0;
		int32 From = 0;
		int32 Found = INDEX_NONE;
		while((Found = Haystack.Find(Needle, ESearchCase::IgnoreCase, ESearchDir::FromStart, From)) != INDEX_NONE)
		{
			++Count;
			From = Found + 1;
		}
		return Count;
	}
}

GROUP_TEST_CASE("TagServiceTest", "SubmitTool::Logic::FTagService::UpdateTagsInCL::StaleSpanPastEndRecovers", "[SubmitTool][Logic][FTagService]")
{
	using namespace TagServiceTestHelpers;

	const FSubmitToolParameters Params = MakeParamsWithReviewerTag();
	FTestTagService Service(Params, TEXT("My change description"));

	FTag* ReviewerTag = Service.GetTag(TEXT("#rb"));
	REQUIRE(ReviewerTag != nullptr);
	Service.SetTagValues(*ReviewerTag, FString(TEXT("alice")));

	// Replace the description without a re-parse, leaving the cached span past the end.
	// Splicing at it previously asserted in FString::RemoveAt.
	Service.CLDescription = TEXT("x");
	Service.SetTagValues(*ReviewerTag, FString(TEXT("alice, bob")));

	const FString& FinalDescription = Service.CLDescription;
	CHECK_MESSAGE(TEXT("Replacement text is preserved"), FinalDescription.Contains(TEXT("x")));
	CHECK_MESSAGE(TEXT("New reviewer value is present"), FinalDescription.Contains(TEXT("bob")));
	CHECK_EQUALS(TEXT("Exactly one reviewer tag"), CountOccurrences(FinalDescription, TEXT("#rb")), 1);
	CHECK_MESSAGE(TEXT("Tag span is within bounds"), ReviewerTag->StartPos <= static_cast<size_t>(FinalDescription.Len()));
}

GROUP_TEST_CASE("TagServiceTest", "SubmitTool::Logic::FTagService::UpdateTagsInCL::StaleInBoundsSpanDoesNotCorrupt", "[SubmitTool][Logic][FTagService]")
{
	using namespace TagServiceTestHelpers;

	const FSubmitToolParameters Params = MakeParamsWithReviewerTag();
	FTestTagService Service(Params, TEXT("My change description"));

	FTag* ReviewerTag = Service.GetTag(TEXT("#rb"));
	REQUIRE(ReviewerTag != nullptr);
	Service.SetTagValues(*ReviewerTag, FString(TEXT("alice")));

	// Longer replacement keeps the cached span in bounds but pointing at unrelated
	// text; splicing at it previously deleted that text without any crash.
	const FString Replacement = TEXT("Replaced with a considerably longer description body than the original one");
	Service.CLDescription = Replacement;
	Service.SetTagValues(*ReviewerTag, FString(TEXT("alice, bob")));

	const FString& FinalDescription = Service.CLDescription;
	CHECK_MESSAGE(TEXT("Replacement text is intact"), FinalDescription.Contains(Replacement));
	CHECK_MESSAGE(TEXT("New reviewer value is present"), FinalDescription.Contains(TEXT("bob")));
	CHECK_EQUALS(TEXT("Exactly one reviewer tag"), CountOccurrences(FinalDescription, TEXT("#rb")), 1);
}

GROUP_TEST_CASE("TagServiceTest", "SubmitTool::Logic::FTagService::RemoveTag::StaleSpanLeavesDescriptionIntact", "[SubmitTool][Logic][FTagService]")
{
	using namespace TagServiceTestHelpers;

	const FSubmitToolParameters Params = MakeParamsWithReviewerTag();
	FTestTagService Service(Params, TEXT("My change description"));

	FTag* ReviewerTag = Service.GetTag(TEXT("#rb"));
	REQUIRE(ReviewerTag != nullptr);
	Service.SetTagValues(*ReviewerTag, FString(TEXT("alice")));

	const FString Replacement = TEXT("Replaced with a considerably longer description body than the original one");
	Service.CLDescription = Replacement;
	Service.RemoveTag(*ReviewerTag);

	CHECK_EQUALS(TEXT("Removing a tag whose text is gone changes nothing"), Service.CLDescription, Replacement);
	CHECK_MESSAGE(TEXT("Tag is disabled after removal"), !ReviewerTag->IsEnabled());
}

GROUP_TEST_CASE("TagServiceTest", "SubmitTool::Logic::FTagService::RemoveTag::StaleSpansWithMultipleTagsStayConsistent", "[SubmitTool][Logic][FTagService]")
{
	using namespace TagServiceTestHelpers;

	FSubmitToolParameters Params;
	Params.AvailableTags.Add(MakeReviewerTagDefinition());

	FTagDefinition Docs;
	Docs.TagId = TEXT("#docs");
	Docs.ValueDelimiter = TEXT(", ");
	Docs.MinValues = 0;
	Docs.MaxValues = 255;
	Params.AvailableTags.Add(Docs);

	FTestTagService Service(Params, TEXT("My change description"));

	FTag* ReviewerTag = Service.GetTag(TEXT("#rb"));
	FTag* DocsTag = Service.GetTag(TEXT("#docs"));
	REQUIRE(ReviewerTag != nullptr);
	REQUIRE(DocsTag != nullptr);
	Service.SetTagValues(*ReviewerTag, FString(TEXT("alice")));
	Service.SetTagValues(*DocsTag, FString(TEXT("readme")));

	// Removing the first tag must not splice at either tag's stale span.
	const FString Replacement = TEXT("Replaced with a considerably longer description body than the original one");
	Service.CLDescription = Replacement;
	Service.RemoveTag(*ReviewerTag);

	CHECK_EQUALS(TEXT("Stale removal leaves the description intact"), Service.CLDescription, Replacement);
	CHECK_MESSAGE(TEXT("The other tag's stale span is cleared too"), !DocsTag->IsEnabled());

	// The second tag re-applies cleanly instead of splicing at its own stale span.
	Service.SetTagValues(*DocsTag, FString(TEXT("guide")));
	CHECK_MESSAGE(TEXT("Updated docs value is present"), Service.CLDescription.Contains(TEXT("guide")));
	CHECK_EQUALS(TEXT("Exactly one docs tag"), CountOccurrences(Service.CLDescription, TEXT("#docs")), 1);
	CHECK_MESSAGE(TEXT("Replacement text is intact"), Service.CLDescription.Contains(Replacement));
}

GROUP_TEST_CASE("TagServiceTest", "SubmitTool::Models::FTag::CopyAndMovePreserveSpan", "[SubmitTool][Models][FTag]")
{
	using namespace TagServiceTestHelpers;

	const FTagDefinition Definition = MakeReviewerTagDefinition();
	FTag Applied(Definition);
	Applied.StartPos = 4;
	Applied.LastSize = 10;

	FTag Copied(Applied);
	CHECK_EQUALS(TEXT("Copy keeps the span start"), Copied.StartPos, static_cast<size_t>(4));
	CHECK_EQUALS(TEXT("Copy keeps the span length"), Copied.LastSize, static_cast<size_t>(10));

	FTag Moved(MoveTemp(Copied));
	CHECK_EQUALS(TEXT("Move keeps the span start"), Moved.StartPos, static_cast<size_t>(4));
	CHECK_EQUALS(TEXT("Move keeps the span length"), Moved.LastSize, static_cast<size_t>(10));
}

GROUP_TEST_CASE("TagServiceTest", "SubmitTool::Models::FTag::HasValidSpan::RejectsOutOfBoundsAndDisabled", "[SubmitTool][Models][FTag]")
{
	using namespace TagServiceTestHelpers;

	const FTagDefinition Definition = MakeReviewerTagDefinition();

	FTag Disabled(Definition);
	CHECK_MESSAGE(TEXT("A disabled tag has no valid span"), !Disabled.HasValidSpan(TEXT("Desc\n#rb alice")));

	FTag PastEnd(Definition);
	PastEnd.StartPos = 4;
	PastEnd.LastSize = 10;
	CHECK_MESSAGE(TEXT("A span past the end of the description is stale"), !PastEnd.HasValidSpan(TEXT("x")));
}

GROUP_TEST_CASE("TagServiceTest", "SubmitTool::Models::FTagDefinition::IsIgnoredValue::MatchesCaseInsensitiveAndTrimsAt", "[SubmitTool][Models][FTagDefinition]")
{
	using namespace TagServiceTestHelpers;

	FTagDefinition Definition = MakeReviewerTagDefinition();
	CHECK_MESSAGE(TEXT("Nothing is ignored without IgnoredValues"), !Definition.IsIgnoredValue(TEXT("svc-bughawk")));

	Definition.IgnoredValues.Add(TEXT("svc-bughawk"));
	CHECK_MESSAGE(TEXT("Exact value is ignored"), Definition.IsIgnoredValue(TEXT("svc-bughawk")));
	CHECK_MESSAGE(TEXT("Match is case-insensitive"), Definition.IsIgnoredValue(TEXT("SVC-Bughawk")));
	CHECK_MESSAGE(TEXT("Leading '@' is trimmed"), Definition.IsIgnoredValue(TEXT("@svc-bughawk")));
	CHECK_MESSAGE(TEXT("Other values are not ignored"), !Definition.IsIgnoredValue(TEXT("alice")));
	CHECK_MESSAGE(TEXT("Partial matches are not ignored"), !Definition.IsIgnoredValue(TEXT("svc-bughawk2")));
}

#endif // WITH_LOW_LEVEL_TESTS
