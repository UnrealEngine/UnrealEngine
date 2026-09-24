// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "AsyncFunctionResult/AsyncFunctionResultString.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "LiveCodingToolset.generated.h"

struct LiveCodingToolsetTest;

/**
 * Live Coding compile toolset.
 *
 * Exposes an MCP tool that triggers a Live Coding compile from the running
 * editor, returning the compile status together with any captured
 * LogLiveCoding output and UBT compiler diagnostics once the compile
 * finishes.
 */
UCLASS(BlueprintType, MinimalAPI)
class ULiveCodingToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:

	/** Triggers a Live Coding compile and returns a pending result that resolves once the
	 * compile finishes. Live Coding must be enabled in Editor Preferences.
	 * @return An async result resolving to the compile status followed by any captured
	 * LogLiveCoding output and UBT compiler diagnostics. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Execute"), Category = "LiveCodingToolset")
	static LIVECODINGTOOLSET_API UAsyncFunctionResultString* CompileLiveCoding();

	/** Poll before calling CompileLiveCoding to avoid blocking on the Broker's initial module load. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "LiveCodingToolset")
	static LIVECODINGTOOLSET_API bool IsLiveCodingReady();

	/** Call before CompileLiveCoding on a session launched with Live Coding off; starts the Broker/Agent. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Execute"), Category = "LiveCodingToolset")
	static LIVECODINGTOOLSET_API void EnableLiveCoding();

	//~ Begin UToolsetDefinition Interface
	virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End UToolsetDefinition Interface
	
private:
	friend struct LiveCodingToolsetTest;

	/** Resolves AsyncResult with a timeout error unless it has already completed. Returns true if it
	 *  timed out. */
	static LIVECODINGTOOLSET_API bool TryTimeout(UAsyncFunctionResultString& AsyncResult);
};
