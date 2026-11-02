// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 (MCP-10). 5.9-only file (not in //UE6/Main).

#include "ModelContextProtocolJobLibrary.h"

#include "ModelContextProtocolUE59Access.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ModelContextProtocolJobLibrary)

FString UModelContextProtocolJobLibrary::GetCurrentJobId()
{
	return UE::ModelContextProtocol::UE59::GetCurrentJobId();
}

bool UModelContextProtocolJobLibrary::AppendJobOutput(const FString& JobId, const FString& Text)
{
	return !JobId.IsEmpty() && UE::ModelContextProtocol::UE59::AppendJobOutput(JobId, Text);
}

bool UModelContextProtocolJobLibrary::SetJobProgress(const FString& JobId, double Progress, double Total, const FString& Message)
{
	return !JobId.IsEmpty() && UE::ModelContextProtocol::UE59::SetJobProgress(JobId, Progress, Total, Message);
}
