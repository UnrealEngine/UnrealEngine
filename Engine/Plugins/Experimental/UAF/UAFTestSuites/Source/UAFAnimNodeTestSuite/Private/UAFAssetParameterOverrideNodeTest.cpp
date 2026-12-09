// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AnimNode/UAFAnimTreeEdGraphNode.h"
#include "BindableValue/UAFBindableTypes.h"
#include "EdGraph/EdGraphPin.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimNodeCore/UAFAssetParameterBindings.h"
#include "UAF/AnimNodeCore/UAFSubTreeInput.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasParameterBindings.h"
#include "UAF/AnimNodes/UAFAssetParameterOverrideNode.h"
#include "UAFAssetParameterOverrideEditorTestUtils.h"
#include "UAFAnimTreeTestUtils.h"
#include "Variables/AnimNextSharedVariables.h"

namespace UE::UAF::AnimNode::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetParameterOverride_RefreshMirrorsTheSignature, "Animation.AnimNext.Editor.AssetParameterOverride.RefreshMirrorsTheSignature", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAssetParameterOverride_RefreshMirrorsTheSignature::RunTest(const FString& InParameters)
	{
		using namespace AssetParameterOverride;

		UUAFAnimTree* Signature = FFixture::CreateAsset<UUAFAnimTree>(
			{
				{ TEXT("Speed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter },
				{ TEXT("Count"), EPropertyBagPropertyType::Int32, EUAFVariableScope::Parameter },
				{ TEXT("Hidden"), EPropertyBagPropertyType::Float, EUAFVariableScope::Internal },
			});

		FUAFAssetParameterOverrideNodeDesc Desc;
		Desc.Signature = Signature;

		// Editor code reaches the bindings through the interface, without knowing the desc type.
		TestTrue(TEXT("The desc exposes its parameters"), FindParameterBindings(Desc) == &Desc.Parameters);
		TestTrue(TEXT("The first refresh changes the bag"), RefreshParameterBindings(Desc));
		TestEqual(TEXT("One entry per Parameter variable of the Signature"), Desc.Parameters.Bindings.GetNumPropertiesInBag(), 2);

		const FPropertyBagPropertyDesc* SpeedDesc = Desc.Parameters.Bindings.FindPropertyDescByName(TEXT("Speed"));
		TestTrue(TEXT("Speed binds through FBindableFloat"), SpeedDesc != nullptr && SpeedDesc->ValueTypeObject == FBindableFloat::StaticStruct());
		TestNull(TEXT("Internal variables get no entry"), Desc.Parameters.Bindings.FindPropertyDescByName(TEXT("Hidden")));
		TestFalse(TEXT("A refresh against an unchanged Signature changes nothing"), RefreshParameterBindings(Desc));

		// Clearing the Signature clears the parameters.
		Desc.Signature = nullptr;
		TestTrue(TEXT("A refresh without a Signature changes the bag"), RefreshParameterBindings(Desc));
		TestEqual(TEXT("The bag is empty"), Desc.Parameters.Bindings.GetNumPropertiesInBag(), 0);

		FTestValidationSink Sink;
		Desc.Validate(Sink);
		TestEqual(TEXT("An override without a Signature warns"), Sink.Warnings.Num(), 1);
		TestEqual(TEXT("An override without a Signature has no error"), Sink.Errors.Num(), 0);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetParameterOverride_CompileKeepsTheParametersWhenTheSignatureIsMissing, "Animation.AnimNext.Editor.AssetParameterOverride.CompileKeepsTheParametersWhenTheSignatureIsMissing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAssetParameterOverride_CompileKeepsTheParametersWhenTheSignatureIsMissing::RunTest(const FString& InParameters)
	{
		using namespace AssetParameterOverride;

		UUAFAnimTree* Signature = FFixture::CreateAsset<UUAFAnimTree>(
			{
				{ TEXT("Speed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter },
				{ TEXT("Count"), EPropertyBagPropertyType::Int32, EUAFVariableScope::Parameter },
			});

		FUAFAssetParameterOverrideNodeDesc Desc;
		Desc.Signature = Signature;
		RefreshParameterBindings(Desc);
		TestEqual(TEXT("One entry per Parameter variable of the Signature"), Desc.Parameters.Bindings.GetNumPropertiesInBag(), 2);

		// A compile can't tell a cleared Signature from one that failed to load, so it keeps the entries.
		Desc.Signature = nullptr;
		TestFalse(TEXT("A compile without a Signature changes nothing"), RefreshParameterBindingsForCompile(Desc));
		TestEqual(TEXT("The entries survive the compile"), Desc.Parameters.Bindings.GetNumPropertiesInBag(), 2);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetParameterOverride_SubTreeInputsArePins, "Animation.AnimNext.Editor.AssetParameterOverride.SubTreeInputsArePins", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAssetParameterOverride_SubTreeInputsArePins::RunTest(const FString& InParameters)
	{
		using namespace AssetParameterOverride;

		UUAFAnimTree* Signature = FFixture::CreateAsset<UUAFAnimTree>(
			{
				{ TEXT("Speed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter },
				{ TEXT("Pose"), EPropertyBagPropertyType::Struct, EUAFVariableScope::Parameter, FUAFSubTreeInput::StaticStruct() },
			});

		FTestAnimTree Tree;
		FUAFAssetParameterOverrideNodeDesc Desc;
		Desc.Signature = Signature;
		RefreshParameterBindings(Desc);
		UUAFAnimTreeEdGraphNode* Node = AddNode(*Tree.Graph, Desc);

		// The modifier input and the sub tree input are pins.
		// A plain parameter is not a pin.
		TestNotNull(TEXT("The modifier input is a pin"), Node->GetInputPin(GET_MEMBER_NAME_CHECKED(FUAFAssetParameterOverrideNodeDesc, Input)));
		const UEdGraphPin* PosePin = Node->GetInputPin(TEXT("Pose"));
		TestTrue(TEXT("The sub tree input is a pin"), PosePin != nullptr && Node->IsSubTreeInputPin(*PosePin));
		TestNull(TEXT("A plain parameter is not a pin"), Node->GetInputPin(TEXT("Speed")));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetParameterOverride_SubTreeInputNamedInputIsAnError, "Animation.AnimNext.Editor.AssetParameterOverride.SubTreeInputNamedInputIsAnError", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAssetParameterOverride_SubTreeInputNamedInputIsAnError::RunTest(const FString& InParameters)
	{
		using namespace AssetParameterOverride;

		// The modifier input pin is named Input, so a sub tree input of that name would share its pin.
		UUAFAnimTree* Signature = FFixture::CreateAsset<UUAFAnimTree>(
			{
				{ TEXT("Input"), EPropertyBagPropertyType::Struct, EUAFVariableScope::Parameter, FUAFSubTreeInput::StaticStruct() },
			});

		FUAFAssetParameterOverrideNodeDesc Desc;
		Desc.Signature = Signature;
		RefreshParameterBindings(Desc);

		FTestValidationSink Sink;
		Desc.Validate(Sink);
		TestEqual(TEXT("The clash is an error"), Sink.Errors.Num(), 1);
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
