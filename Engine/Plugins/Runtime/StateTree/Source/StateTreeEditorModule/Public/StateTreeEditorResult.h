// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Logging/TokenizedMessage.h"
#include "StateTreeCompilerLogMessage.h"
#include "StateTreePropertyBindings.h"
#include "StateTreeEditorResult.generated.h"

#define UE_API STATETREEEDITORMODULE_API

class UStateTreeState;
struct FStateTreeCompilerLog;

/** Diagnostics shared by StateTree editor operation and query results. */
USTRUCT(BlueprintType)
struct FStateTreeEditorDiagnostics
{
	GENERATED_BODY()

	/** @return diagnostics with severity and state/item context, joined into a single line. */
	[[nodiscard]] UE_API FString ToString() const;

	/** Diagnostics reported by the operation. */
	UPROPERTY(BlueprintReadOnly, Category = "StateTree")
	TArray<FStateTreeCompilerLogMessage> Messages;
};

/** Outcome of a StateTree editor operation and its diagnostics. */
USTRUCT(BlueprintType)
struct FStateTreeEditorResult : public FStateTreeEditorDiagnostics
{
	GENERATED_BODY()

	FStateTreeEditorResult() = default;

	[[nodiscard]] static FStateTreeEditorResult MakeSuccess()
	{
		FStateTreeEditorResult Result;
		Result.bSuccess = true;
		return Result;
	}

	[[nodiscard]] static FStateTreeEditorResult MakeFailure(const FText& InMessage, const UStateTreeState* InState = nullptr)
	{
		return MakeFailure(FStateTreeBindableStructDesc(), InMessage, InState);
	}

	[[nodiscard]] static FStateTreeEditorResult MakeFailure(const FStateTreeBindableStructDesc& InItem, const FText& InMessage, const UStateTreeState* InState = nullptr)
	{
		FStateTreeEditorResult Result;
		Result.Messages.Emplace(EMessageSeverity::Error, InState, InItem, InMessage);
		return Result;
	}

	/** Preserves the compiler's verdict, independently of message severity. Empty failures receive a diagnostic. */
	[[nodiscard]] static UE_API FStateTreeEditorResult MakeFromLog(bool bSuccess, const FStateTreeCompilerLog& InLog);

	/** The operation's verdict, not inferred from message severity. */
	UPROPERTY(BlueprintReadOnly, Category = "StateTree")
	bool bSuccess = false;
};

#undef UE_API
