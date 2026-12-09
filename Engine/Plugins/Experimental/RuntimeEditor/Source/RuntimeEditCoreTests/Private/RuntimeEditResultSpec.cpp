// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditCore/RuntimeEditResult.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "RuntimeEditCore/RuntimeEditTypes.h"

BEGIN_DEFINE_SPEC(FRuntimeEditResultSpec, "RuntimeEdit.Core.Result", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FRuntimeEditResultSpec)

void FRuntimeEditResultSpec::Define()
{
	using namespace UE::RuntimeEdit;

	It(TEXT("starts pending, neither accepted nor refused"), [this]()
	{
		FRuntimeEditResult Result;
		TestEqual(TEXT("Status"), Result.Status, ERuntimeEditStatus::Pending);
		TestFalse(TEXT("Not accepted"), Result.IsAccepted());
		TestFalse(TEXT("Not refused"), Result.IsRefused());
		TestFalse(TEXT("Not partially applied"), Result.IsPartiallyApplied());
	});

	It(TEXT("tells a refused batch that applied some edits from one that applied none"), [this]()
	{
		FRuntimeEditOutcome Applied;
		Applied.bApplied = true;
		const FRuntimeEditOutcome Failed;

		FRuntimeEditResult Refused;
		Refused.Status = ERuntimeEditStatus::Refused;
		Refused.Outcomes.Add(Failed);
		TestFalse(TEXT("Nothing applied"), Refused.IsPartiallyApplied());

		Refused.Outcomes.Insert(Applied, 0);
		TestTrue(TEXT("The edit before the failed one applied"), Refused.IsPartiallyApplied());

		FRuntimeEditResult Accepted;
		Accepted.Status = ERuntimeEditStatus::Accepted;
		Accepted.Outcomes.Add(Applied);
		TestFalse(TEXT("An accepted batch is not partial"), Accepted.IsPartiallyApplied());
	});

	It(TEXT("describes each refusal as reason and message, in order"), [this]()
	{
		FRuntimeEditResult Result;
		Result.Refusals.Add(MakeRefusal(FName("locked"), TEXT("'Door' is selected by another creator.")));
		Result.Refusals.Add(MakeRefusal(Reasons::NotFound, TEXT("'Gate' was not found.")));

		TestEqualSensitive(TEXT("Description"), Result.DescribeRefusals(),
			FString(TEXT("locked: 'Door' is selected by another creator.; not_found: 'Gate' was not found.")));
		TestTrue(TEXT("Nothing to describe without refusals"), FRuntimeEditResult().DescribeRefusals().IsEmpty());
	});

	It(TEXT("makes a refusal naming its target"), [this]()
	{
		const FRuntimeEditTargetId Target = FRuntimeEditTargetId::MakeObjectPath(TEXT("/Game/RuntimeEditTest/Map.Map:PersistentLevel.Gate"));
		const FRuntimeEditRefusal Refusal = MakeRefusal(Reasons::NotFound, TEXT("'Gate' was not found."), Target);

		TestTrue(TEXT("Target"), Refusal.Target == Target);
		TestEqual(TEXT("Reason"), Refusal.Reason, Reasons::NotFound);
		TestEqualSensitive(TEXT("Message"), Refusal.Message, FString(TEXT("'Gate' was not found.")));
		TestFalse(TEXT("No edit named until its authority sets one"), Refusal.EditId.IsValid());
		TestFalse(TEXT("A batch-level refusal names no target"), MakeRefusal(Reasons::EmptyBatch, TEXT("Nothing to change.")).Target.IsSet());
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
