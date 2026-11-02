// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModelContextProtocolToolAsyncAction.h"

#include "ModelContextProtocolCancellationTestAction.generated.h"

UCLASS()
class UModelContextProtocolCancellationTestAction : public UModelContextProtocolToolAsyncAction
{
	GENERATED_BODY()

public:
	UModelContextProtocolCancellationTestAction();

	UFUNCTION()
	static UModelContextProtocolCancellationTestAction* StartTestAction();

	virtual FName GetToolFunctionName() const override { return GET_FUNCTION_NAME_CHECKED(UModelContextProtocolCancellationTestAction, StartTestAction); }
	virtual FName GetToolResultPropertyName() const override { return GET_MEMBER_NAME_CHECKED(UModelContextProtocolCancellationTestAction, Result); }
	virtual void Cancel() override;

	TSharedPtr<IModelContextProtocolTool> GetRegisteredTool() const { return Tool; }

	UPROPERTY()
	FString Result = TEXT("complete");

	bool bCancelled = false;
	bool bDeferCancellation = false;
	int32 CancellationCount = 0;
	static TArray<TWeakObjectPtr<UModelContextProtocolCancellationTestAction>> CreatedActions;
};
