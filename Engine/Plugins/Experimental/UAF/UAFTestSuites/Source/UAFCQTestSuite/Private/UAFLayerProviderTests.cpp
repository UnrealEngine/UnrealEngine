// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "CQTest.h"

#include "AnimNode/UAFRunAnimNodeComponent.h"
#include "Layers/UAFExternalPoseProvider.h"
#include "Layers/UAFLayer.h"
#include "Layers/UAFLayerContentProviderBase.h"
#include "LayeringUncookedOnlyTypes.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/AssertionMacros.h"
#include "RigVMCompiler/RigVMCompiler.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimNodes/UAFMakeAndCacheAdditivePoseNode.h"
#include "UAF/AnimNodes/UAFUseExternalPoseNode.h"
#include "UAF/AnimNodes/UAFWritePoseToCacheNode.h"
#include "UAF/AnimOps/UAFRetargetMethodDesc.h"
#include "UAF/AnimOps/UAFTranslationRetargetAnimOp.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "Variables/UAFInputVariableReference.h"

namespace UE::UAF::Tests
{

namespace ExternalPoseProviderHelpers
{
	TInstancedStruct<FUAFLayerContentProviderBase> MakeExternalPoseProvider()
	{
		TInstancedStruct<FUAFLayerContentProviderBase> Provider;
		Provider.InitializeAsScriptStruct(FUAFExternalPoseProvider::StaticStruct());
		return Provider;
	}

	template<typename MemberType>
	MemberType& GetProviderMember(TInstancedStruct<FUAFLayerContentProviderBase>& InProvider, FName InMemberName)
	{
		const FProperty* Property = FUAFExternalPoseProvider::StaticStruct()->FindPropertyByName(InMemberName);
		check(Property != nullptr);
		return *Property->ContainerPtrToValuePtr<MemberType>(InProvider.GetMutableMemory());
	}

	TInstancedStruct<FUAFModifierAnimNodeDesc> MakeModifier(const UScriptStruct* InModifierStruct)
	{
		TInstancedStruct<FUAFModifierAnimNodeDesc> Modifier;
		Modifier.InitializeAsScriptStruct(InModifierStruct);
		return Modifier;
	}

	// Compile settings that collect what the provider reports rather than letting it reach the message log,
	// so a test can assert on the exact diagnostics a compile would surface to the author.
	struct FCompileReportScope
	{
		FCompileReportScope()
		{
			Settings.ASTSettings.ReportDelegate.BindRaw(this, &FCompileReportScope::OnReport);
		}

		FCompileReportScope(const FCompileReportScope&) = delete;
		FCompileReportScope& operator=(const FCompileReportScope&) = delete;

		FRigVMCompileSettings Settings;
		TArray<FString> Errors;
		TArray<FString> Warnings;

	private:
		void OnReport(EMessageSeverity::Type InSeverity, UObject* /*InSubject*/, const FString& InMessage)
		{
			if (InSeverity == EMessageSeverity::Error)
			{
				Errors.Add(InMessage);
			}
			else if (InSeverity == EMessageSeverity::Warning)
			{
				Warnings.Add(InMessage);
			}
		}
	};
}

// The external pose layer is the seam through which a layer stack consumes a pose produced outside of it.
TEST_CLASS(FUAFExternalPoseProviderTests, "Animation.UAF.Layering")
{
	TStrongObjectPtr<UUAFLayer> Layer;

	BEFORE_EACH()
	{
		Layer = TStrongObjectPtr<UUAFLayer>(NewObject<UUAFLayer>(GetTransientPackage()));
		Layer->RenameLayer("ExternalPoseLayer");
	}

	AFTER_EACH()
	{
		Layer.Reset();
	}

	// The authored variable must land on the generated node unchanged, because the node and whoever writes the pose have to agree on the same reference.
	TEST_METHOD(AnimNodeDesc_EmitsUseExternalPoseNodeCarryingTheExternalPoseVariable)
	{
		TInstancedStruct<FUAFLayerContentProviderBase> Provider = ExternalPoseProviderHelpers::MakeExternalPoseProvider();
		const FUAFInputVariableReference InputPoseReference = FUAFRunAnimNodeData::GetInputPoseVariableReference();
		ExternalPoseProviderHelpers::GetProviderMember<FUAFInputVariableReference>(Provider, "ExternalPose") = InputPoseReference;

		ExternalPoseProviderHelpers::FCompileReportScope Reports;
		Layering::FLayerAnimNodeCreationContext Context(Reports.Settings);
		Context.Layer = Layer.Get();

		FUAFAnimNodeDescEx AnimNodeData;
		ASSERT_THAT(IsTrue(Provider.GetMutable().CreateLayerContentAnimNodeDesc(Context, AnimNodeData)));
		ASSERT_THAT(IsTrue(AnimNodeData.IsValid(), TEXT("A configured external pose layer must produce a baked anim node")));

		const FUAFUseExternalPoseNodeDesc* ExternalPoseDesc = AnimNodeData.Get().GetPtr<FUAFUseExternalPoseNodeDesc>();
		ASSERT_THAT(IsNotNull(ExternalPoseDesc, TEXT("The external pose layer must generate a Use External Pose node")));
		ASSERT_THAT(IsTrue(ExternalPoseDesc->InputPose == InputPoseReference,
			TEXT("The authored variable reference must be copied onto the node - the reader and the writer of the pose bind by reference")));

		ASSERT_THAT(AreEqual(0, Reports.Errors.Num(), TEXT("A fully configured layer must compile without errors")));
		ASSERT_THAT(AreEqual(0, Reports.Warnings.Num(), TEXT("A fully configured layer must compile without warnings")));
	}

	// An unset variable is legal authoring: the node falls back to the reference pose at runtime.
	// It must still compile, and it must emit a warning.
	TEST_METHOD(AnimNodeDesc_UnsetExternalPoseStillEmitsNodeAndWarns)
	{
		TInstancedStruct<FUAFLayerContentProviderBase> Provider = ExternalPoseProviderHelpers::MakeExternalPoseProvider();

		ExternalPoseProviderHelpers::FCompileReportScope Reports;
		Layering::FLayerAnimNodeCreationContext Context(Reports.Settings);
		Context.Layer = Layer.Get();

		FUAFAnimNodeDescEx AnimNodeData;
		ASSERT_THAT(IsTrue(Provider.GetMutable().CreateLayerContentAnimNodeDesc(Context, AnimNodeData),
			TEXT("An unset external pose must still compile - the node falls back to the reference pose at runtime")));

		const FUAFUseExternalPoseNodeDesc* ExternalPoseDesc = AnimNodeData.Get().GetPtr<FUAFUseExternalPoseNodeDesc>();
		ASSERT_THAT(IsNotNull(ExternalPoseDesc, TEXT("An unset external pose must still generate a Use External Pose node")));
		ASSERT_THAT(IsTrue(ExternalPoseDesc->InputPose.IsNone(), TEXT("The node's variable reference must stay unset")));
		ASSERT_THAT(IsTrue(Reports.Warnings.Num() > 0, TEXT("An unset external pose must warn")));
	}

	// Retargeting is chosen on the layer but applied by the node, so the authored method has to survive the hand off.
	TEST_METHOD(AnimNodeDesc_CarriesRetargetMethod)
	{
		TInstancedStruct<FUAFLayerContentProviderBase> Provider = ExternalPoseProviderHelpers::MakeExternalPoseProvider();
		ExternalPoseProviderHelpers::GetProviderMember<FUAFInputVariableReference>(Provider, "ExternalPose") = FUAFRunAnimNodeData::GetInputPoseVariableReference();
		ExternalPoseProviderHelpers::GetProviderMember<TInstancedStruct<FUAFRetargetMethodDesc>>(Provider, "RetargetMethod")
			.InitializeAsScriptStruct(FUAFTranslationRetargetMethodDesc::StaticStruct());

		ExternalPoseProviderHelpers::FCompileReportScope Reports;
		Layering::FLayerAnimNodeCreationContext Context(Reports.Settings);
		Context.Layer = Layer.Get();

		FUAFAnimNodeDescEx AnimNodeData;
		ASSERT_THAT(IsTrue(Provider.GetMutable().CreateLayerContentAnimNodeDesc(Context, AnimNodeData)));

		const FUAFUseExternalPoseNodeDesc* ExternalPoseDesc = AnimNodeData.Get().GetPtr<FUAFUseExternalPoseNodeDesc>();
		ASSERT_THAT(IsNotNull(ExternalPoseDesc, TEXT("The external pose layer must generate a Use External Pose node")));
		ASSERT_THAT(IsTrue(ExternalPoseDesc->RetargetMethod.GetScriptStruct() == FUAFTranslationRetargetMethodDesc::StaticStruct(),
			TEXT("The authored retarget method must be copied onto the node")));
	}

	// An unset method means plain remapping. Leaving it unset must reach the node as unset.
	TEST_METHOD(AnimNodeDesc_LeavesRetargetMethodUnsetForPlainRemapping)
	{
		TInstancedStruct<FUAFLayerContentProviderBase> Provider = ExternalPoseProviderHelpers::MakeExternalPoseProvider();
		ExternalPoseProviderHelpers::GetProviderMember<FUAFInputVariableReference>(Provider, "ExternalPose") = FUAFRunAnimNodeData::GetInputPoseVariableReference();

		ExternalPoseProviderHelpers::FCompileReportScope Reports;
		Layering::FLayerAnimNodeCreationContext Context(Reports.Settings);
		Context.Layer = Layer.Get();

		FUAFAnimNodeDescEx AnimNodeData;
		ASSERT_THAT(IsTrue(Provider.GetMutable().CreateLayerContentAnimNodeDesc(Context, AnimNodeData)));

		const FUAFUseExternalPoseNodeDesc* ExternalPoseDesc = AnimNodeData.Get().GetPtr<FUAFUseExternalPoseNodeDesc>();
		ASSERT_THAT(IsNotNull(ExternalPoseDesc, TEXT("The external pose layer must generate a Use External Pose node")));
		ASSERT_THAT(IsFalse(ExternalPoseDesc->RetargetMethod.IsValid(),
			TEXT("An unset retarget method must stay unset - the node reads that as plain remapping")));
	}

	// Modifiers are authored as a flat list but compiled into a chain.
	// The order is a behavioral contract: swapping two modifiers changes the pose that comes out of the layer.
	TEST_METHOD(AnimNodeDesc_ModifiersWrapTheExternalPoseInAuthoredOrder)
	{
		TInstancedStruct<FUAFLayerContentProviderBase> Provider = ExternalPoseProviderHelpers::MakeExternalPoseProvider();
		ExternalPoseProviderHelpers::GetProviderMember<FUAFInputVariableReference>(Provider, "ExternalPose") = FUAFRunAnimNodeData::GetInputPoseVariableReference();

		TArray<TInstancedStruct<FUAFModifierAnimNodeDesc>>& Modifiers =
			ExternalPoseProviderHelpers::GetProviderMember<TArray<TInstancedStruct<FUAFModifierAnimNodeDesc>>>(Provider, "ModifierNodes");
		Modifiers.Add(ExternalPoseProviderHelpers::MakeModifier(FUAFWritePoseToCacheNodeDesc::StaticStruct()));
		Modifiers.Add(ExternalPoseProviderHelpers::MakeModifier(FUAFMakeAndCacheAdditivePoseNodeDesc::StaticStruct()));

		ExternalPoseProviderHelpers::FCompileReportScope Reports;
		Layering::FLayerAnimNodeCreationContext Context(Reports.Settings);
		Context.Layer = Layer.Get();

		FUAFAnimNodeDescEx AnimNodeData;
		ASSERT_THAT(IsTrue(Provider.GetMutable().CreateLayerContentAnimNodeDesc(Context, AnimNodeData)));

		const FUAFMakeAndCacheAdditivePoseNodeDesc* OuterModifier = AnimNodeData.Get().GetPtr<FUAFMakeAndCacheAdditivePoseNodeDesc>();
		ASSERT_THAT(IsNotNull(OuterModifier, TEXT("The last authored modifier must end up outermost")));

		const FUAFWritePoseToCacheNodeDesc* InnerModifier = OuterModifier->Input.GetPtr<FUAFWritePoseToCacheNodeDesc>();
		ASSERT_THAT(IsNotNull(InnerModifier, TEXT("The first authored modifier must sit between the outer modifier and the external pose")));

		ASSERT_THAT(IsNotNull(InnerModifier->Input.GetPtr<FUAFUseExternalPoseNodeDesc>(),
			TEXT("The Use External Pose node must remain the innermost node of the chain")));
	}

	// There is no trait equivalent of the Use External Pose node, so the provider has to fail.
	TEST_METHOD(Trait_RefusesTraitGeneration)
	{
		TInstancedStruct<FUAFLayerContentProviderBase> Provider = ExternalPoseProviderHelpers::MakeExternalPoseProvider();
		ExternalPoseProviderHelpers::GetProviderMember<FUAFInputVariableReference>(Provider, "ExternalPose") = FUAFRunAnimNodeData::GetInputPoseVariableReference();

		ExternalPoseProviderHelpers::FCompileReportScope Reports;
		Layering::FLayerTraitCreationContext Context(Reports.Settings);
		Context.Layer = Layer.Get();

		ASSERT_THAT(IsNull(Provider.GetMutable().CreateLayerContentTrait(Context),
			TEXT("Trait generation is unsupported and must not produce an output pin")));
	}
};

} // namespace UE::UAF::Tests

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
