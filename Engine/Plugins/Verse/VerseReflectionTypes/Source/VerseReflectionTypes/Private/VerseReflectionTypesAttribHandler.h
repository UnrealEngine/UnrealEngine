// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "VerseVM/VVMCustomAttributeHandler.h"

/**
 * Verse custom attribute handler for the bare `@rpc_*` attributes (`rpc_server_reliable`, `rpc_client_unreliable`, ...)
 * declared in VerseReflectionTypes.native.verse. Each attribute names one direction/reliability combination; the handler
 * applies the matching Blueprint RPC flags (FUNC_Net plus a direction and optional FUNC_NetReliable) to the generated UFunction.
 */
class FVerseReflectionTypesAttribHandler : public Verse::ICustomAttributeHandler
{
public:
	void RegisterHandlerForAttributes();

	virtual bool ProcessAttribute(const Verse::CAttributeValue& Payload, const FFunctionDefinition& Definition, TArray<FString>& OutErrorMessages) override;
};
