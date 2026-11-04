// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Pipeline/PipelineData.h"
#include "AsyncFunctionResult/AsyncFunctionResult.h"

#include "MetaHumanAnimatorPerformanceTypes.h"

#include "MetaHumanAnimatorPerformanceAsyncResult.generated.h"

class UFootageCaptureData;
class UMetaHumanPerformance;
class FMetaHumanPerformanceNotifier;

/** Async result envelope for generation. The framework resolves the complete Value or a terminal classified error in the same model call. */
//~ Retains target/config UObject references and owns stage-event subscription lifetime. Subscribe before StartPipeline; tear down on success and on failure.
UCLASS(BlueprintType)
class UMetaHumanPerformanceGenerationAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	/** Complete generation result. Terminal failures are represented by the inherited error channel. */
	UPROPERTY(BlueprintReadOnly, Category = "MetaHuman Performance Result")
	FMetaHumanPerformanceGenerationResult Value;

	/** Internal retained target footage for the operation lifetime. */
	UPROPERTY()
	TObjectPtr<UFootageCaptureData> Footage;

	/** Internal retained Performance asset for the operation lifetime. */
	UPROPERTY()
	TObjectPtr<UMetaHumanPerformance> Performance;

	void Complete(FMetaHumanPerformanceGenerationResult InValue);

	/**
	 * Terminally fail the call with a classified error, composing the [Label] prefix from InErrorCode.
	 *
	 * The label is derived from the enumerator name rather than written out by the caller, so the documented
	 * error contract and the text the model actually receives cannot drift apart.
	 *
	 * InNextAction is folded into the composed message rather than stored on Value: the tool call transport
	 * discards Value entirely once the base Error string is set (UAsyncFunctionResult::GetValueAsJson returns
	 * null while Error is non-empty), so anything written to Value here would never reach the caller.
	 *
	 * @param InErrorCode  Classified cause; supplies the bracket label.
	 * @param InDetail     What went wrong, in one sentence.
	 * @param InNextAction The concrete correction the caller should make.
	 * @param InFieldName  Offending parameter name for InvalidParams, producing [InvalidParams:FieldName]. Empty for every other code.
	 */
	void Fail(EPerformanceErrorCode InErrorCode, const FString& InDetail, const FString& InNextAction, const FString& InFieldName = FString());
	void AttachPerformance(UMetaHumanPerformance* InPerformance);
	void AttachNotifier(TSharedRef<FMetaHumanPerformanceNotifier> InNotifier);
	void ResetNotifier();
	void StartNotifier();
	void HandleStageFinished(int32 InStage);
	void HandleProcessingFinished(TSharedPtr<const UE::MetaHuman::Pipeline::FPipelineData> InPipelineData);
	void SetStartTimeSeconds(double InStartTimeSeconds);
	void SetStageStartTimeSeconds(double InStageStartTimeSeconds);

private:

	void CancelPerformance();

	TSharedPtr<FMetaHumanPerformanceNotifier> Notifier;
	bool bFinished = false;
	double StartTimeSeconds = 0.0;
	double StageStartTimeSeconds = 0.0;
};
