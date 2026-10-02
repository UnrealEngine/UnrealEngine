// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AnimNextTest.h"
#include "BindableValue/UAFBindableOutputTypes.h"
#include "CQTest.h"
#include "Misc/FeedbackContext.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/UnrealType.h"
#include "Variables/AnimNextSharedVariables.h"
#include "Variables/AnimNextVariableReference.h"

namespace UE::UAF::Tests
{

// The Pose History node desc is private to its module, so these tests reach it through reflection.
TEST_CLASS(FUAFPoseHistoryOutputTests, "Animation.UAF.Functional")
{
	const UScriptStruct* DescStruct = nullptr;
	const UScriptStruct* ReferenceStruct = nullptr;
	const FStructProperty* PoseHistoryProperty = nullptr;

	BEFORE_EACH()
	{
		DescStruct = FindObject<UScriptStruct>(nullptr, TEXT("/Script/UAFPoseSearch.UAFPoseHistoryNodeDesc"));
		ASSERT_THAT(IsNotNull(DescStruct));
		ReferenceStruct = FindObject<UScriptStruct>(nullptr, TEXT("/Script/PoseSearch.PoseHistoryReference"));
		ASSERT_THAT(IsNotNull(ReferenceStruct));
		PoseHistoryProperty = CastField<FStructProperty>(DescStruct->FindPropertyByName(TEXT("PoseHistory")));
		ASSERT_THAT(IsNotNull(PoseHistoryProperty));
		ASSERT_THAT(IsTrue(PoseHistoryProperty->Struct == FBindableOutputStruct::StaticStruct()));
	}

	const FBindableOutputStruct& GetPoseHistory(const FInstancedStruct& InDesc) const
	{
		return *PoseHistoryProperty->ContainerPtrToValuePtr<FBindableOutputStruct>(InDesc.GetMemory());
	}

	TEST_METHOD(NewNodes_WritePoseHistoryReferences)
	{
		TestCommandBuilder.Do([this]()
		{
			FInstancedStruct Desc;
			Desc.InitializeAs(DescStruct);
			const FBindableOutputStruct& PoseHistory = GetPoseHistory(Desc);
			ASSERT_THAT(IsFalse(PoseHistory.HasBinding()));
			ASSERT_THAT(IsTrue(PoseHistory.StructClass == ReferenceStruct));
		});
	}

	// Pin text saved before write bindings held a plain variable reference in this field.
	TEST_METHOD(LegacyPinText_MigratesToATypedWriteBinding)
	{
		TestCommandBuilder.Do([this]()
		{
			UUAFSharedVariables* Provider = NewObject<UUAFSharedVariables>(GetTransientPackage(),
				MakeUniqueObjectName(GetTransientPackage(), UUAFSharedVariables::StaticClass(), TEXT("PoseHistoryProvider")));
			const FAnimNextVariableReference Previous = FAnimNextVariableReference::FromNameUnqualified(TEXT("History"), Provider);
			FString ReferenceText;
			FAnimNextVariableReference::StaticStruct()->ExportText(ReferenceText, &Previous, nullptr, nullptr, PPF_SerializedAsImportText, nullptr);

			FInstancedStruct Desc;
			Desc.InitializeAs(DescStruct);
			const FString LegacyText = FString::Printf(TEXT("(PoseHistory=%s)"), *ReferenceText);
			ASSERT_THAT(IsNotNull(DescStruct->ImportText(*LegacyText, Desc.GetMutableMemory(), nullptr, PPF_SerializedAsImportText, GWarn, DescStruct->GetName())));

			const FBindableOutputStruct& PoseHistory = GetPoseHistory(Desc);
			ASSERT_THAT(IsTrue(PoseHistory.HasBinding()));
			ASSERT_THAT(IsTrue(PoseHistory.GetBinding()->TargetVariable == Previous));
			ASSERT_THAT(AreEqual(EUAFBindingTargetType::Variable, PoseHistory.GetBinding()->TargetType));
			ASSERT_THAT(IsTrue(PoseHistory.StructClass == ReferenceStruct));
		});
	}

	// An empty legacy reference leaves the node unbound rather than bound to None.
	TEST_METHOD(LegacyEmptyReference_LeavesTheNodeUnbound)
	{
		TestCommandBuilder.Do([this]()
		{
			const FAnimNextVariableReference Empty;
			FString ReferenceText;
			FAnimNextVariableReference::StaticStruct()->ExportText(ReferenceText, &Empty, nullptr, nullptr, PPF_SerializedAsImportText, nullptr);

			FInstancedStruct Desc;
			Desc.InitializeAs(DescStruct);
			const FString LegacyText = FString::Printf(TEXT("(PoseHistory=%s)"), *ReferenceText);
			ASSERT_THAT(IsNotNull(DescStruct->ImportText(*LegacyText, Desc.GetMutableMemory(), nullptr, PPF_SerializedAsImportText, GWarn, DescStruct->GetName())));
			ASSERT_THAT(IsFalse(GetPoseHistory(Desc).HasBinding()));
			ASSERT_THAT(IsTrue(GetPoseHistory(Desc).StructClass == ReferenceStruct));
		});
	}
};

} // namespace UE::UAF::Tests

#endif
