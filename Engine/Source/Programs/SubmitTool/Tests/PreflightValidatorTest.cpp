// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Logic/Validators/PreflightValidator.h"
#include "Logic/Services/Interfaces/IPreflightService.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Models/Tag.h"
#include "Parameters/SubmitToolParameters.h"

class FPreflightValidatorTestHelper : public FPreflightValidator
{
	static FSubmitToolParameters TestParameters;

public:
	FPreflightValidatorTestHelper()
		: FPreflightValidatorTestHelper(MakeShared<FSubmitToolServiceProvider>())
	{}

	/// The validator holds the provider weakly; the caller keeps it alive.
	explicit FPreflightValidatorTestHelper(TSharedRef<FSubmitToolServiceProvider> InProvider)
		: FPreflightValidator(
			FName(TEXT("TestPreflight")),
			TestParameters,
			InProvider,
			FString{})
	{}

	FString TestGetURLTextblock(const FString& InPFId) const
	{
		return GetURLTextblock(InPFId);
	}

	static void SetHordeServerAddress(const FString& InAddress)
	{
		TestParameters.HordeParameters.HordeServerAddress = InAddress;
	}

	void SetPreflightTag(FTag* InTag)
	{
		PreflightTag = InTag;
	}
};

FSubmitToolParameters FPreflightValidatorTestHelper::TestParameters{};

namespace
{
	/// Reports only the fetch state; everything else is empty.
	class FFakePreflightService : public IPreflightService
	{
	public:
		bool bHordeInformationReady = false;
		bool bFetching = false;

		virtual EPreflightServiceState GetState() const override { return EPreflightServiceState::Idle; }
		virtual bool IsRequestInProgress() const override { return false; }
		virtual bool IsFetchingPreflightInfo() const override { return bFetching; }
		virtual bool GetIsHordeInformationReady() const override { return bHordeInformationReady; }
		virtual const TUniquePtr<FPreflightList>& GetPreflightData() const override { return PreflightData; }
		virtual const TMap<FString, FPreflightData>& GetUnlinkedPreflights() const override { return UnlinkedPreflights; }
		virtual TArray<const FPreflightData*> GetTaggedPreflights() const override { return {}; }
		virtual FString GetNewestTaggedPreflightId() const override { return FString(); }
		virtual const FString& GetHordeServerAddress() const override { return Empty; }
		virtual const FString& GetDefaultPreflightTemplate() const override { return Empty; }
		virtual bool SelectPreflightTemplate(FPreflightTemplateDefinition&, bool) const override { return false; }
		virtual TArray<const FPreflightTemplateDefinition*> GetRequiredPreflightTemplates(bool) const override { return {}; }
		virtual TMap<FString, bool> GetRequiredPreflightSteps(bool) const override { return {}; }
		virtual TMap<FString, FStringFormatArg> GetFormatParameters(const FString&) override { return {}; }
		virtual void RequestPreflight(const FString) override {}
		virtual void FetchPreflightInfo(bool, const FString&) override {}

	private:
		TUniquePtr<FPreflightList> PreflightData;
		TMap<FString, FPreflightData> UnlinkedPreflights;
		FString Empty;
	};
}


GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::GetURLTextblock::EmptyServerAddress", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FPreflightValidatorTestHelper::SetHordeServerAddress(TEXT(""));
	FPreflightValidatorTestHelper Helper;
	FString Result = Helper.TestGetURLTextblock(TEXT("alphabeta"));
	CHECK_EQUALS(TEXT("Result contains href with job path"), Result.Contains(TEXT("href=\"job/alphabeta\"")), true);
	CHECK_EQUALS(TEXT("Result contains preflight ID as text"), Result.Contains(TEXT(">alphabeta</")), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::GetURLTextblock::WithServerAddress", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FPreflightValidatorTestHelper::SetHordeServerAddress(TEXT("https://horde.example.com/"));
	FPreflightValidatorTestHelper Helper;
	FString Result = Helper.TestGetURLTextblock(TEXT("alphabeta"));
	CHECK_EQUALS(TEXT("Result contains full server address in href"), Result.Contains(TEXT("href=\"https://horde.example.com/job/alphabeta\"")), true);
	CHECK_EQUALS(TEXT("Result contains preflight ID as text"), Result.Contains(TEXT(">alphabeta</")), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::GetURLTextblock::HyperLinkStyle", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	FPreflightValidatorTestHelper::SetHordeServerAddress(TEXT(""));
	FPreflightValidatorTestHelper Helper;
	FString Result = Helper.TestGetURLTextblock(TEXT("alphabeta"));
	CHECK_EQUALS(TEXT("Result contains browser anchor id"), Result.Contains(TEXT("id=\"browser\"")), true);
	CHECK_EQUALS(TEXT("Result contains Hyperlink style"), Result.Contains(TEXT("style=\"Hyperlink\"")), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::GetOperatorBlockReason::OnlyWhenTagFailed", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
	FPreflightValidatorTestHelper Helper(Provider);
	CHECK_EQUALS(TEXT("No tag, no block"), Helper.GetOperatorBlockReason().IsEmpty(), true);

	FTagDefinition Definition;
	Definition.TagId = TEXT("#preflight");
	FTag Tag(Definition, /*start=*/0);
	Helper.SetPreflightTag(&Tag);

	Tag.SetTagState(ETagState::Unchecked);
	CHECK_EQUALS(TEXT("Unchecked tag is still pending, not blocked"), Helper.GetOperatorBlockReason().IsEmpty(), true);

	Tag.SetTagState(ETagState::Success);
	CHECK_EQUALS(TEXT("Valid tag, no block"), Helper.GetOperatorBlockReason().IsEmpty(), true);

	Tag.SetTagState(ETagState::Failed);
	CHECK_EQUALS(TEXT("Failed tag blocks and names the tag"), Helper.GetOperatorBlockReason().Contains(TEXT("#preflight")), true);
}

GROUP_TEST_CASE("PreflightValidatorTest", "SubmitTool::Logic::Validators::FPreflightValidator::GetOperatorBlockReason::NotWhileFetching", "[SubmitTool][Logic][Validators][FPreflightValidator]")
{
	// A fetch can still auto-fill the tag and re-validate it, so a Failed tag is not final yet.
	TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
	TSharedRef<FFakePreflightService> PreflightService = MakeShared<FFakePreflightService>();
	Provider->RegisterService<IPreflightService>(PreflightService);
	FPreflightValidatorTestHelper Helper(Provider);

	FTagDefinition Definition;
	Definition.TagId = TEXT("#preflight");
	FTag Tag(Definition, /*start=*/0);
	Tag.SetTagState(ETagState::Failed);
	Helper.SetPreflightTag(&Tag);

	CHECK_EQUALS(TEXT("No block before Horde information is ready"), Helper.GetOperatorBlockReason().IsEmpty(), true);

	PreflightService->bHordeInformationReady = true;
	PreflightService->bFetching = true;
	CHECK_EQUALS(TEXT("No block while a fetch is in flight"), Helper.GetOperatorBlockReason().IsEmpty(), true);

	PreflightService->bFetching = false;
	CHECK_EQUALS(TEXT("Blocks once the fetch settled"), Helper.GetOperatorBlockReason().IsEmpty(), false);
}

#endif
