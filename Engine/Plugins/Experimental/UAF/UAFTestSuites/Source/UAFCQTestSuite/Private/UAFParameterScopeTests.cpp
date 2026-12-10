// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "UAFTestsUtilities.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "AnimNextStateTree.h"
#include "AnimNextStateTreeFactory.h"
#include "AnimNextTest.h"
#include "BindableValue/UAFBindableOutputTypes.h"
#include "BindableValue/UAFOutputPropertyBinding.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "Chooser.h"
#include "ChooserParameters.h"
#include "ChooserTableEditorLibrary.h"
#include "CQTest.h"
#include "Common/GraphEditorSchemaActions.h"
#include "EdGraph/EdGraph.h"
#include "ObjectTools.h"
#include "RigVMModel/Nodes/RigVMLibraryNode.h"
#include "StructUtils/InstancedStruct.h"
#include "UAFAssetInstance.h"
#include "UAFChooserEditorLibrary.h"
#include "UncookedOnlyUtils.h"
#include "Variables/AnimNextVariableReference.h"
#include "Variables/IAnimNextRigVMVariableInterface.h"
#include "Variables/UAFVariableScope.h"

namespace UE::UAF::Tests
{

// Parameter variables are read-only inside UAF: graph Set nodes and chooser writes refuse them.
TEST_CLASS(FUAFParameterScopeTests, "Animation.UAF.Variables.ParameterScope")
{
	UAnimNextStateTree* StateTree = nullptr;
	UChooserTable* Chooser = nullptr;

	AFTER_EACH()
	{
		FUtils::CleanupAfterTests();
		if (Chooser)
		{
			ObjectTools::DeleteSingleObject(Chooser);
			Chooser = nullptr;
		}
		if (StateTree)
		{
			ObjectTools::DeleteSingleObject(StateTree);
			StateTree = nullptr;
		}
		FUtils::CleanupAfterTests();
	}

	// Returns false if the variable could not be added in the requested scope.
	bool AddVariable(const TCHAR* InName, const FAnimNextParamType& InType, const TCHAR* InDefault, EUAFVariableScope InScope)
	{
		IUAFRigVMVariableInterface* Variable = UAFTestsUtilities::AddVariable(StateTree, InType, InName, InDefault);
		return Variable != nullptr && Variable->SetVariableScope(InScope);
	}

	// A State Tree with the Parameters Speed and Velocity, and the Internal variables Free and FreeVelocity.
	bool CreateStateTree(const TCHAR* InAssetName)
	{
		StateTree = Cast<UAnimNextStateTree>(UAFTestsUtilities::CreateFactoryObject(NewObject<UAnimNextStateTreeFactory>(), UAnimNextStateTree::StaticClass(), InAssetName));
		if (StateTree == nullptr
			|| !AddVariable(TEXT("Speed"), FAnimNextParamType::GetType<float>(), TEXT("1.0"), EUAFVariableScope::Parameter)
			|| !AddVariable(TEXT("Velocity"), FAnimNextParamType::GetType<FVector>(), TEXT("(X=2.0,Y=3.0,Z=4.0)"), EUAFVariableScope::Parameter)
			|| !AddVariable(TEXT("Free"), FAnimNextParamType::GetType<float>(), TEXT("1.0"), EUAFVariableScope::Internal)
			|| !AddVariable(TEXT("FreeVelocity"), FAnimNextParamType::GetType<FVector>(), TEXT("(X=2.0,Y=3.0,Z=4.0)"), EUAFVariableScope::Internal))
		{
			return false;
		}
		CastChecked<IRigVMClientHost>(UE::UAF::UncookedOnly::FUtils::GetEditorData(StateTree))->RecompileVM();
		return true;
	}

	FAnimNextVariableReference Ref(const TCHAR* InName) const
	{
		return FAnimNextVariableReference::FromName(InName, StateTree);
	}

	// A legacy chooser float parameter bound to a member of a struct variable.
	FInstancedStruct MakeFieldParameter(const TCHAR* InVariable) const
	{
		FUAFPropertyBinding Binding;
		Binding.SourceType = EUAFBindingSourceType::SubProperty;
		Binding.SourceVariable = Ref(InVariable);
		Binding.SubPropertyPath.FromString(TEXT("X"));

		FInstancedStruct Parameter;
		Parameter.InitializeAs(FFloatAnimProperty::StaticStruct());
		Parameter.GetMutable<FFloatAnimProperty>().Value.SetBinding(Binding);
		return Parameter;
	}

	// A chooser struct output parameter bound to a whole struct variable.
	FInstancedStruct MakeStructOutput(const TCHAR* InVariable) const
	{
		FInstancedStruct Parameter;
		Parameter.InitializeAs(FStructAnimProperty::StaticStruct());
		FBindableOutputBase::SetResolvedBinding(FBindableOutputStruct::StaticStruct(), Parameter.GetMutable<FStructAnimProperty>().Output,
			FUAFOutputPropertyBinding::Make(Ref(InVariable)));
		return Parameter;
	}

	TEST_METHOD(SetActionOnParameterIsRefused)
	{
		ASSERT_THAT(IsTrue(CreateStateTree(TEXT("ST_ParameterSetAction"))));

		URigVMLibraryNode* FunctionNode = UAFTestsUtilities::AddFunctionNode(StateTree, TEXT("WriteSpeed"));
		ASSERT_THAT(IsNotNull(FunctionNode));
		UEdGraph* EdGraph = Cast<UEdGraph>(CastChecked<IRigVMClientHost>(UE::UAF::UncookedOnly::FUtils::GetEditorData(StateTree))->GetEditorObjectForRigVMGraph(FunctionNode->GetContainedGraph()));
		ASSERT_THAT(IsNotNull(EdGraph));

		TArray<UEdGraphPin*> FromPins;
		const int32 NodesBefore = EdGraph->Nodes.Num();
		ASSERT_THAT(IsNull(UAFTestsUtilities::AddVariableNode(EdGraph, StateTree, TEXT("Speed"), FAnimNextParamType::GetType<float>(),
			FAnimNextSchemaAction_Variable::EVariableAccessorChoice::Set, FromPins, FVector2f::ZeroVector), TEXT("A Set node on a Parameter is refused")));
		ASSERT_THAT(AreEqual(NodesBefore, EdGraph->Nodes.Num()));

		ASSERT_THAT(IsNotNull(UAFTestsUtilities::AddVariableNode(EdGraph, StateTree, TEXT("Speed"), FAnimNextParamType::GetType<float>(),
			FAnimNextSchemaAction_Variable::EVariableAccessorChoice::Get, FromPins, FVector2f::ZeroVector), TEXT("A Get node on a Parameter is allowed")));
		ASSERT_THAT(IsNotNull(UAFTestsUtilities::AddVariableNode(EdGraph, StateTree, TEXT("Free"), FAnimNextParamType::GetType<float>(),
			FAnimNextSchemaAction_Variable::EVariableAccessorChoice::Set, FromPins, FVector2f(0.0f, 200.0f)), TEXT("A Set node on an Internal variable is allowed")));
	}

	TEST_METHOD(ChooserWritesRefuseParameters)
	{
		ASSERT_THAT(IsTrue(CreateStateTree(TEXT("ST_ParameterChooserWrites"))));

		TestRunner->AddExpectedMessagePlain(TEXT("is a Parameter variable and cannot be written from inside UAF"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);

		FUAFAssetInstance Instance(StateTree, nullptr);
		FChooserEvaluationContext ChooserContext;
		ChooserContext.AddStructParam(Instance);
		FVector Velocity = FVector::ZeroVector;

		const FInstancedStruct ToParameterField = MakeFieldParameter(TEXT("Velocity"));
		ASSERT_THAT(IsFalse(ToParameterField.Get<FChooserParameterFloatBase>().SetValue(ChooserContext, 22.0), TEXT("A field binding can't write a Parameter")));
		ASSERT_THAT(AreEqual(EPropertyBagResult::Success, Instance.GetVariable(Ref(TEXT("Velocity")), Velocity)));
		ASSERT_THAT(IsTrue(Velocity == FVector(2.0, 3.0, 4.0)));

		const FInstancedStruct ToInternalField = MakeFieldParameter(TEXT("FreeVelocity"));
		ASSERT_THAT(IsTrue(ToInternalField.Get<FChooserParameterFloatBase>().SetValue(ChooserContext, 22.0), TEXT("A field binding writes an Internal variable")));
		ASSERT_THAT(AreEqual(EPropertyBagResult::Success, Instance.GetVariable(Ref(TEXT("FreeVelocity")), Velocity)));
		ASSERT_THAT(IsTrue(Velocity == FVector(22.0, 3.0, 4.0)));

		const FInstancedStruct NewVelocity = FInstancedStruct::Make(FVector(7.0, 8.0, 9.0));
		const FInstancedStruct ToParameterStruct = MakeStructOutput(TEXT("Velocity"));
		ASSERT_THAT(IsFalse(ToParameterStruct.Get<FChooserParameterStructBase>().SetValue(ChooserContext, NewVelocity), TEXT("A struct output can't write a Parameter")));
		ASSERT_THAT(AreEqual(EPropertyBagResult::Success, Instance.GetVariable(Ref(TEXT("Velocity")), Velocity)));
		ASSERT_THAT(IsTrue(Velocity == FVector(2.0, 3.0, 4.0)));

		const FInstancedStruct ToInternalStruct = MakeStructOutput(TEXT("FreeVelocity"));
		ASSERT_THAT(IsTrue(ToInternalStruct.Get<FChooserParameterStructBase>().SetValue(ChooserContext, NewVelocity), TEXT("A struct output writes an Internal variable")));
		ASSERT_THAT(AreEqual(EPropertyBagResult::Success, Instance.GetVariable(Ref(TEXT("FreeVelocity")), Velocity)));
		ASSERT_THAT(IsTrue(Velocity == FVector(7.0, 8.0, 9.0)));
	}

	TEST_METHOD(OutputColumnRejectsParameter)
	{
		ASSERT_THAT(IsTrue(CreateStateTree(TEXT("ST_ParameterOutputColumn"))));
		Chooser = UUAFChooserEditorLibrary::CreateUAFChooser(TEXT("/Game/UAFParameterScopeTests"), TEXT("CT_ParameterOutputColumn"), { StateTree });
		ASSERT_THAT(IsNotNull(Chooser));

		// The chooser reports the new column as unbound until the test binds it.
		TestRunner->AddExpectedError(TEXT("Missing property binding"), EAutomationExpectedErrorFlags::Contains, 0);
		ASSERT_THAT(AreEqual(0, UChooserTableEditorLibrary::AddColumn(Chooser, TEXT("/Script/Chooser.OutputFloatColumn"))));

		TestRunner->AddExpectedMessagePlain(TEXT("can't write Input or Parameter scope variables"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		ASSERT_THAT(IsFalse(UUAFChooserEditorLibrary::SetColumnInputVariableBinding(Chooser, 0, TEXT("Speed"), {}), TEXT("An output column can't bind a Parameter")));
		ASSERT_THAT(IsTrue(UUAFChooserEditorLibrary::SetColumnInputVariableBinding(Chooser, 0, TEXT("Free"), {}), TEXT("An output column binds an Internal variable")));
	}
};

} // namespace UE::UAF::Tests

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
