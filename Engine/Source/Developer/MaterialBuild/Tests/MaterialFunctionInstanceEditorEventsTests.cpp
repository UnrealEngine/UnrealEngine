// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The editor functions of material function instances, without Engine: renamed parameters, values from their parents and final ancestors.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionBuildData.h"
#include "Materials/MaterialFunctionInstance.h"
#include "Materials/MaterialFunctionInstanceBuildData.h"
#include "TestHarness.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::MaterialBuild::Tests
{

template<typename ExpressionType>
static ExpressionType* AddInstanceTestExpression(UMaterialFunction& Function)
{
	ExpressionType* Expression = NewObject<ExpressionType>(&Function);
	Expression->Function = &Function;
	Function.GetPartial<FMaterialFunctionBuildData>().GetExpressionCollection().AddExpression(Expression);
	return Expression;
}

TEST_CASE("MaterialBuild::FunctionInstanceEditorEvents::RenamedParameters", "[MaterialBuild][FunctionExpressions]")
{
	const FGuid ScalarGuid(1, 2, 3, 4);
	const FGuid SwitchGuid(5, 6, 7, 8);
	const FGuid UnknownGuid(9, 10, 11, 12);

	// The switch is a parameter of the base function, the scalar of a function that it calls
	TStrongObjectPtr<UMaterialFunction> Called(NewObject<UMaterialFunction>(GetTransientPackage(), NAME_None, RF_Transient));
	UMaterialExpressionScalarParameter* Scalar = AddInstanceTestExpression<UMaterialExpressionScalarParameter>(*Called);
	Scalar->ParameterName = TEXT("NewScalar");
	Scalar->ExpressionGUID = ScalarGuid;

	TStrongObjectPtr<UMaterialFunction> Base(NewObject<UMaterialFunction>(GetTransientPackage(), NAME_None, RF_Transient));
	UMaterialExpressionStaticSwitchParameter* Switch = AddInstanceTestExpression<UMaterialExpressionStaticSwitchParameter>(*Base);
	Switch->ParameterName = TEXT("NewSwitch");
	Switch->ExpressionGUID = SwitchGuid;
	UMaterialExpressionMaterialFunctionCall* Call = AddInstanceTestExpression<UMaterialExpressionMaterialFunctionCall>(*Base);
	REQUIRE(Call->SetMaterialFunction(Called.Get()));
	Base->GetPartial<FMaterialFunctionBuildData>().UpdateDependentFunctionCandidates();

	TStrongObjectPtr<UMaterialFunctionInstance> Instance(NewObject<UMaterialFunctionInstance>(GetTransientPackage(), NAME_None, RF_Transient));
	Instance->ScalarParameterValues.Emplace(FMaterialParameterInfo(TEXT("OldScalar")), 2.0f);
	Instance->ScalarParameterValues.Last().ExpressionGUID = ScalarGuid;
	Instance->ScalarParameterValues.Emplace(FMaterialParameterInfo(TEXT("Unknown")), 3.0f);
	Instance->ScalarParameterValues.Last().ExpressionGUID = UnknownGuid;
	Instance->StaticSwitchParameterValues.Emplace(FMaterialParameterInfo(TEXT("OldSwitch")), true, true, SwitchGuid);

	// Without a parent there is no base function to read
	FMaterialFunctionInstanceBuildData& BuildData = Instance->GetPartial<FMaterialFunctionInstanceBuildData>();
	BuildData.UpdateParameterSet();
	CHECK(Instance->ScalarParameterValues[0].ParameterInfo.Name == FName(TEXT("OldScalar")));

	Instance->SetParent(Base.Get());
	BuildData.UpdateParameterSet();
	REQUIRE(Instance->ScalarParameterValues.Num() == 2);
	CHECK(Instance->ScalarParameterValues[0].ParameterInfo.Name == FName(TEXT("NewScalar")));
	CHECK(Instance->ScalarParameterValues[0].ParameterValue == 2.0f);
	CHECK(Instance->ScalarParameterValues[1].ParameterInfo.Name == FName(TEXT("Unknown")));
	REQUIRE(Instance->StaticSwitchParameterValues.Num() == 1);
	CHECK(Instance->StaticSwitchParameterValues[0].ParameterInfo.Name == FName(TEXT("NewSwitch")));
}

/** A function, an instance of it and an instance of that instance. */
struct FFunctionInstanceChain
{
	FFunctionInstanceChain()
	{
		Parent->SetParent(Function.Get());
		Child->SetParent(Parent.Get());
	}

	TStrongObjectPtr<UMaterialFunction> Function{ NewObject<UMaterialFunction>(GetTransientPackage(), NAME_None, RF_Transient) };
	TStrongObjectPtr<UMaterialFunctionInstance> Parent{ NewObject<UMaterialFunctionInstance>(GetTransientPackage(), NAME_None, RF_Transient) };
	TStrongObjectPtr<UMaterialFunctionInstance> Child{ NewObject<UMaterialFunctionInstance>(GetTransientPackage(), NAME_None, RF_Transient) };
};

TEST_CASE("MaterialBuild::FunctionInstance::DependsOnItsParents", "[MaterialBuild][FunctionExpressions]")
{
	FFunctionInstanceChain Chain;
	TArray<UMaterialFunctionInterface*> Functions;
	Chain.Child->GetDependentFunctions(Functions);
	CHECK(Functions.Num() == 2);
	CHECK(Functions.Contains(Chain.Parent.Get()));
	CHECK(Functions.Contains(Chain.Function.Get()));
	CHECK(Chain.Child->IsDependent(Chain.Function.Get()));

	// The functions are visited from the base function up, until the visitor stops
	Functions.Reset();
	CHECK(Chain.Child->IterateDependentFunctions([&Functions](UMaterialFunctionInterface* Function) { Functions.Add(Function); return true; }));
	REQUIRE(Functions.Num() == 2);
	CHECK(Functions[0] == Chain.Function.Get());
	CHECK(Functions[1] == Chain.Parent.Get());
	Functions.Reset();
	CHECK_FALSE(Chain.Child->IterateDependentFunctions([&Functions](UMaterialFunctionInterface* Function) { Functions.Add(Function); return false; }));
	CHECK(Functions.Num() == 1);

	UMaterialFunctionInterface* Parent = nullptr;
	CHECK(Chain.Child->GetParentFunction(Parent));
	CHECK(Parent == Chain.Parent.Get());

	// Previews are made by the module that renders materials
	CHECK(Chain.Child->GetPreviewMaterial() == nullptr);
}

TEST_CASE("MaterialBuild::FunctionInstance::ReadsTheGraphOfItsBaseFunction", "[MaterialBuild][FunctionExpressions]")
{
	FFunctionInstanceChain Chain;
	UMaterialExpressionFunctionInput* Input = AddInstanceTestExpression<UMaterialExpressionFunctionInput>(*Chain.Function);
	Input->InputName = TEXT("Value");
	Input->ConditionallyGenerateId(true);
	UMaterialExpressionFunctionOutput* Output = AddInstanceTestExpression<UMaterialExpressionFunctionOutput>(*Chain.Function);
	Output->OutputName = TEXT("Result");
	Output->ConditionallyGenerateId(true);

	const UMaterialFunctionInstance* ConstChild = Chain.Child.Get();
	CHECK(ConstChild->GetBaseFunction() == Chain.Function.Get());
	CHECK(ConstChild->GetBaseFunctionInterface() == Chain.Function.Get());

	TArray<FFunctionExpressionInput> Inputs;
	TArray<FFunctionExpressionOutput> Outputs;
	Chain.Child->GetInputsAndOutputs(Inputs, Outputs);
	REQUIRE(Inputs.Num() == 1);
	REQUIRE(Outputs.Num() == 1);
	CHECK(Inputs[0].ExpressionInput == Input);
	CHECK(Outputs[0].ExpressionOutput == Output);

	Chain.Child->UpdateInputOutputTypes();
	CHECK(Chain.Function->CombinedInputTypes == Input->GetInputValueType(0));
	CHECK(Chain.Function->CombinedOutputTypes == Output->GetOutputValueType(0));

	// Old functions have their outputs left of what they connect
	CHECK_FALSE(Chain.Child->HasFlippedCoordinates());
	Output->A.Connect(0, Input);
	Output->MaterialExpressionEditorX = -100;
	CHECK(Chain.Child->HasFlippedCoordinates());

	// The function's calls take their pins from the functions they call
	TStrongObjectPtr<UMaterialFunction> Called(NewObject<UMaterialFunction>(GetTransientPackage(), NAME_None, RF_Transient));
	UMaterialExpressionFunctionOutput* CalledOutput = AddInstanceTestExpression<UMaterialExpressionFunctionOutput>(*Called);
	CalledOutput->OutputName = TEXT("Result");
	CalledOutput->ConditionallyGenerateId(true);
	UMaterialExpressionMaterialFunctionCall* Call = AddInstanceTestExpression<UMaterialExpressionMaterialFunctionCall>(*Chain.Function);
	REQUIRE(Call->SetMaterialFunction(Called.Get()));
	CalledOutput->OutputName = TEXT("Renamed");
	Chain.Child->UpdateFromFunctionResource();
	REQUIRE(Call->Outputs.Num() == 1);
	CHECK(Call->Outputs[0].OutputName == FName(TEXT("Renamed")));

	// Without a parent there is no graph to read
	TStrongObjectPtr<UMaterialFunctionInstance> NoParent(NewObject<UMaterialFunctionInstance>(GetTransientPackage(), NAME_None, RF_Transient));
	Inputs.Reset();
	Outputs.Reset();
	NoParent->GetInputsAndOutputs(Inputs, Outputs);
	CHECK(Inputs.IsEmpty());
	CHECK(Outputs.IsEmpty());
	CHECK(NoParent->Compile(nullptr, FFunctionExpressionOutput()) == INDEX_NONE);
	CHECK_FALSE(NoParent->ValidateFunctionUsage(nullptr, FFunctionExpressionOutput()));
}

TEST_CASE("MaterialBuild::FunctionInstance::LinksTheInputsOfItsBaseFunction", "[MaterialBuild][FunctionExpressions]")
{
	FFunctionInstanceChain Chain;
	UMaterialExpressionFunctionInput* Input = AddInstanceTestExpression<UMaterialExpressionFunctionInput>(*Chain.Function);
	Input->InputName = TEXT("Attributes");
	Input->InputType = FunctionInput_MaterialAttributes;
	Input->bUsePreviewValueAsDefault = false;
	Input->ConditionallyGenerateId(true);

	// The caller connects an expression that makes a Substrate material
	TStrongObjectPtr<UMaterialFunction> Caller(NewObject<UMaterialFunction>(GetTransientPackage(), NAME_None, RF_Transient));
	UMaterialExpressionFunctionInput* Substrate = AddInstanceTestExpression<UMaterialExpressionFunctionInput>(*Caller);
	Substrate->InputType = FunctionInput_Substrate;

	TArray<FFunctionExpressionInput> CallerInputs;
	TArray<FFunctionExpressionOutput> CallerOutputs;
	Chain.Child->GetInputsAndOutputs(CallerInputs, CallerOutputs);
	REQUIRE(CallerInputs.Num() == 1);
	CallerInputs[0].Input.Connect(0, Substrate);

	// An attributes input makes a Substrate material only while it is linked to an expression that does
	CHECK_FALSE(Input->IsResultSubstrateMaterial(0, {}));
	Chain.Child->LinkIntoCaller(CallerInputs);
	CHECK(Input->IsResultSubstrateMaterial(0, {}));
	Chain.Child->UnlinkFromCaller();
	CHECK_FALSE(Input->IsResultSubstrateMaterial(0, {}));
}

TEST_CASE("MaterialBuild::FunctionInstance::ValuesComeFromTheNearestInstance", "[MaterialBuild][FunctionExpressions]")
{
	FFunctionInstanceChain Chain;
	Chain.Parent->ScalarParameterValues.Emplace(FMaterialParameterInfo(TEXT("Both")), 1.0f);
	Chain.Parent->ScalarParameterValues.Emplace(FMaterialParameterInfo(TEXT("ParentOnly")), 2.0f);
	Chain.Child->ScalarParameterValues.Emplace(FMaterialParameterInfo(TEXT("Both")), 3.0f);

	FMaterialParameterMetadata Both;
	REQUIRE(Chain.Child->GetParameterOverrideValue(EMaterialParameterType::Scalar, TEXT("Both"), Both));
	CHECK(Both.Value.AsScalar() == 3.0f);

	FMaterialParameterMetadata ParentOnly;
	REQUIRE(Chain.Child->GetParameterOverrideValue(EMaterialParameterType::Scalar, TEXT("ParentOnly"), ParentOnly));
	CHECK(ParentOnly.Value.AsScalar() == 2.0f);

	FMaterialParameterMetadata Missing;
	CHECK_FALSE(Chain.Child->GetParameterOverrideValue(EMaterialParameterType::Scalar, TEXT("Missing"), Missing));
	CHECK_FALSE(Chain.Child->GetParameterOverrideValue(EMaterialParameterType::Vector, TEXT("Both"), Missing));

	// A parent loop ends the search instead of recursing forever
	Chain.Parent->Parent = Chain.Child.Get();
	CHECK_FALSE(Chain.Child->GetParameterOverrideValue(EMaterialParameterType::Scalar, TEXT("Missing"), Missing));
}

TEST_CASE("MaterialBuild::FunctionInstance::FinalAncestorStashesStaticOverrides", "[MaterialBuild][FunctionExpressions]")
{
	FFunctionInstanceChain Chain;
	const FGuid SwitchGuid(1, 2, 3, 4);
	UMaterialExpressionStaticSwitchParameter* Switch = AddInstanceTestExpression<UMaterialExpressionStaticSwitchParameter>(*Chain.Function);
	Switch->ParameterName = TEXT("Switch");
	Switch->ExpressionGUID = SwitchGuid;

	Chain.Child->StaticSwitchParameterValues.Emplace(FMaterialParameterInfo(TEXT("Switch")), true, true, SwitchGuid);
	Chain.Child->StaticSwitchParameterValues.Emplace(FMaterialParameterInfo(TEXT("NotOverridden")), true, false, FGuid(5, 6, 7, 8));
	FMaterialFunctionInstanceBuildData& ParentData = Chain.Parent->GetPartial<FMaterialFunctionInstanceBuildData>();
	FMaterialFunctionInstanceBuildData& ChildData = Chain.Child->GetPartial<FMaterialFunctionInstanceBuildData>();
	CHECK_FALSE(ChildData.EnforceFinal());

	Chain.Parent->bFinal = true;
	CHECK(Chain.Parent->IsFinal());
	CHECK(ParentData.EnforceFinalOnDescendants());
	CHECK(ChildData.FindFinalAncestor() == Chain.Parent.Get());
	CHECK_FALSE(ChildData.HasStaticPermutationOverrides());
	CHECK(Chain.Child->StaticSwitchParameterValues.Num() == 1);
	CHECK(ChildData.IsStaticParameterStashedForFinal(TEXT("Switch")));

	// Putting an override back also gives it the name its parameter got in the meantime
	Switch->ParameterName = TEXT("Renamed");
	Chain.Parent->bFinal = false;
	CHECK(ParentData.EnforceFinalOnDescendants());
	CHECK_FALSE(ChildData.HasStashedStaticPermutationOverrides());
	REQUIRE(Chain.Child->StaticSwitchParameterValues.Num() == 2);
	CHECK(ChildData.HasStaticPermutationOverrides());
	CHECK(Chain.Child->StaticSwitchParameterValues[1].ParameterInfo.Name == FName(TEXT("Renamed")));
}

} // namespace UE::MaterialBuild::Tests

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR
