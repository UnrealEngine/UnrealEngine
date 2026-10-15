// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IVerseCustomAttributeHandler.h"

/**
 * Verse Custom Attribute handler for @replicated
 */
class AUTORTFM_DISABLE FEpicGamesEngineRestrictedAttribHandler : public IVerseCustomAttributeHandler
{
public:
	void RegisterHandlerForAttributes();

	virtual bool ProcessAttribute(const CAttributeValue& Payload, const FDataDefinition& Definition, TArray<FString>& OutErrorMessages) override;
};
