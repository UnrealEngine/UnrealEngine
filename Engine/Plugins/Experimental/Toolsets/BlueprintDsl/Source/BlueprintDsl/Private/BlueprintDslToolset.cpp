// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintDslToolset.h"

#include "BlueprintDslDomain.h"
#include "GraphDsl/DslTextEdits.h"
#include "GraphDsl/GraphDslDocs.h"
#include "GraphDsl/GraphDslService.h"
#include "Kismet/KismetSystemLibrary.h"

namespace
{
	// Converts the reflected tool input to the core edit type.
	TArray<UE::GraphDsl::FDslTextEdit> ToCoreEdits(const TArray<FGraphDslTextReplacement>& BoundaryEdits)
	{
		TArray<UE::GraphDsl::FDslTextEdit> Out;
		Out.Reserve(BoundaryEdits.Num());
		for (const FGraphDslTextReplacement& E : BoundaryEdits)
		{
			UE::GraphDsl::FDslTextEdit CoreEdit;
			CoreEdit.OldString  = E.OldString;
			CoreEdit.NewString  = E.NewString;
			CoreEdit.bReplaceAll = E.bReplaceAll;
			Out.Add(MoveTemp(CoreEdit));
		}
		return Out;
	}

	// Omits a canonical payload the caller can already reproduce byte-for-byte.
	FGraphDslWriteResult ToWriteResult(UE::GraphDsl::FGraphDslResult&& CoreResult)
	{
		FGraphDslWriteResult Out;
		Out.bDslOmitted = CoreResult.bDslMatchesInput;
		if (!Out.bDslOmitted)
		{
			Out.Dsl = MoveTemp(CoreResult.Dsl);
		}
		Out.Revision = MoveTemp(CoreResult.Revision);
		Out.Warnings = MoveTemp(CoreResult.Warnings);
		return Out;
	}

	UE::GraphDsl::BlueprintDsl::FBlueprintDslDomain& BlueprintDomain()
	{
		return UE::GraphDsl::BlueprintDsl::FBlueprintDslDomain::Get();
	}
}  // namespace

FGraphDslReadResult UBlueprintDslToolset::Read(const FString& AssetPath, const FString& Scope, bool bIncludePositions)
{
	using namespace UE::GraphDsl;

	TValueOrError<FGraphDslResult, FGraphDslError> Result =
		FGraphDslService::Get().Read(BlueprintDomain(), AssetPath, Scope, bIncludePositions);

	if (Result.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(Result.GetError().FormatForModel());
		return FGraphDslReadResult();
	}

	FGraphDslResult CoreResult = Result.StealValue();
	FGraphDslReadResult Out;
	Out.Dsl      = MoveTemp(CoreResult.Dsl);
	Out.Revision = MoveTemp(CoreResult.Revision);
	return Out;
}

FGraphDslWriteResult UBlueprintDslToolset::Write(const FString& AssetPath, const FString& Dsl, const FString& Scope)
{
	using namespace UE::GraphDsl;

	TValueOrError<FGraphDslResult, FGraphDslError> Result =
		FGraphDslService::Get().Write(BlueprintDomain(), AssetPath, Dsl, Scope);

	if (Result.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(Result.GetError().FormatForModel());
		return FGraphDslWriteResult();
	}

	return ToWriteResult(Result.StealValue());
}

FGraphDslWriteResult UBlueprintDslToolset::Edit(
	const FString& AssetPath,
	const TArray<FGraphDslTextReplacement>& Edits,
	const FString& Revision,
	const FString& Scope)
{
	TArray<UE::GraphDsl::FDslTextEdit> CoreEdits = ToCoreEdits(Edits);

	TValueOrError<UE::GraphDsl::FGraphDslResult, UE::GraphDsl::FGraphDslError> Result =
		UE::GraphDsl::FGraphDslService::Get().Edit(BlueprintDomain(), AssetPath, CoreEdits, Revision, Scope);

	if (Result.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(Result.GetError().FormatForModel());
		return FGraphDslWriteResult();
	}

	return ToWriteResult(Result.StealValue());
}

FString UBlueprintDslToolset::Docs()
{
	using namespace UE::GraphDsl;

	return GetCommonGrammarDocs() + TEXT("\n") + DialectDocsFor(BlueprintDomain());
}

FString UBlueprintDslToolset::Schema(const FString& AssetPath, const FString& NodeType)
{
	using namespace UE::GraphDsl;

	TValueOrError<FString, FGraphDslError> Result =
		FGraphDslService::Get().NodeSchema(BlueprintDomain(), AssetPath, NodeType);
	if (Result.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(Result.GetError().FormatForModel());
		return FString();
	}
	return Result.StealValue();
}
