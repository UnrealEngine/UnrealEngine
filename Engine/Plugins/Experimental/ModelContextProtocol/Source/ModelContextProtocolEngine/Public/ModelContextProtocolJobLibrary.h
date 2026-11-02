// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 (MCP-10): lets a tool report partial output and progress to the MCP job that runs it. 5.9-only file (not in
// //UE6/Main). Python reaches it as unreal.ModelContextProtocolJobLibrary; toolset_registry.report_output and
// toolset_registry.report_progress wrap it.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "ModelContextProtocolJobLibrary.generated.h"

UCLASS(MinimalAPI)
class UModelContextProtocolJobLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** The MCP job whose tool call is starting on this thread right now (start_job), or empty. A tool reads it while it
	 *  starts and keeps it for its later reports. */
	UFUNCTION(BlueprintCallable, Category = "Model Context Protocol|Jobs")
	static MODELCONTEXTPROTOCOLENGINE_API FString GetCurrentJobId();

	/** Appends text to the job's output (get_job and wait_job return it while the job runs). False when no such job runs. */
	UFUNCTION(BlueprintCallable, Category = "Model Context Protocol|Jobs")
	static MODELCONTEXTPROTOCOLENGINE_API bool AppendJobOutput(const FString& JobId, const FString& Text);

	/** Sets the job's progress (Total <= 0 when unknown) and a short message. False when no such job runs. */
	UFUNCTION(BlueprintCallable, Category = "Model Context Protocol|Jobs")
	static MODELCONTEXTPROTOCOLENGINE_API bool SetJobProgress(const FString& JobId, double Progress, double Total, const FString& Message);
};
