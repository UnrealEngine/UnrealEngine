// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The walk over the expressions of a material and of what it uses.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

#include "MaterialTranslationTestHelpers.h"
#include "Materials/MaterialEditorBuildData.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionThinTranslucentMaterialOutput.h"
#include "TestHarness.h"

namespace UE::MaterialBuild::Tests::Translation
{

// Catches a walk that goes on after the predicate stopped it inside a called function, so that a check for a type of node
// misses an output node that a material function holds.
TEST_CASE("MaterialBuild::GraphWalk::A walk stopped inside a called function stops the whole walk", "[MaterialBuild][GraphWalk]")
{
	const TStrongObjectPtr<UMaterialFunction> Function = NewFunction(TEXT("MF_TestWalk"));
	UMaterialExpression* InFunction = AddExpression<UMaterialExpressionThinTranslucentMaterialOutput>(*Function);
	AddExpression<UMaterialExpressionConstant>(*Function);

	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpressionMaterialFunctionCall* Call = AddExpression<UMaterialExpressionMaterialFunctionCall>(*Material);
	Call->SetMaterialFunction(Function.Get());
	// Comes after the call, so a walk that goes on reaches it.
	AddExpression<UMaterialExpressionConstant>(*Material);
	const FMaterialBuildData& BuildData = Material->GetPartial<FMaterialBuildData>();

	CHECK(BuildData.HasAnyExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionThinTranslucentMaterialOutput>());

	TArray<UMaterialExpression*> Visited;
	const bool bVisitedAll = BuildData.ForEachExpressionInMaterialAndFunctions([&Visited, InFunction](UMaterialExpression* Expression)
	{
		Visited.Add(Expression);
		return Expression != InFunction;
	});
	CHECK_FALSE(bVisitedAll);
	REQUIRE(Visited.Num() == 2);
	CHECK(Visited[0] == Call);
	CHECK(Visited[1] == InFunction);
}

} // namespace UE::MaterialBuild::Tests::Translation

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR
