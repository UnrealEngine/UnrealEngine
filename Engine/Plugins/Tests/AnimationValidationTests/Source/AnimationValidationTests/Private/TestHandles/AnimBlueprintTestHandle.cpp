// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestHandles/AnimBlueprintTestHandle.h"

#include "EdGraphSchema_K2.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AssertionMacros.h"

namespace UE::AnimationValidation::Tests
{
	UEdGraph& TTestHandle<UAnimBlueprint>::AnimGraph()
	{
		const TObjectPtr<UEdGraph>* Graph = Object->FunctionGraphs.FindByPredicate([](const TObjectPtr<UEdGraph>& Candidate)
		{
			return Candidate && Candidate->GetFName() == UEdGraphSchema_K2::GN_AnimGraph;
		});
		check(Graph);

		return **Graph;
	}

	bool TTestHandle<UAnimBlueprint>::Compile()
	{
		FCompilerResultsLog Results;
		Results.bSilentMode = true;
		FKismetEditorUtilities::CompileBlueprint(Object, EBlueprintCompileOptions::SkipGarbageCollection, &Results);

		return Results.NumErrors == 0 && Object->Status != BS_Error;
	}
}
