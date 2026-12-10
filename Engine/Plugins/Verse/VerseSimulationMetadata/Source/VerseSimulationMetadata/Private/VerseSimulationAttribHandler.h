// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IVerseCustomAttributeHandler.h"

/**
 * Verse Custom Attribute for simulation attributes like editable
 */
class FVerseSimulationAttribHandler : public IVerseCustomAttributeHandler
{
public:
	void RegisterHandlerForAttributes();

	virtual bool ProcessAttribute(const CAttributeValue& Payload, const FClassDefinition& Definition, TArray<FString>& OutErrorMessages) override;
	virtual bool ProcessAttribute(const CAttributeValue& Payload, const FDataDefinition& Definition, TArray<FString>& OutErrorMessages) override;
	virtual bool ProcessAttribute(const CAttributeValue& Payload, const FFunctionDefinition& Definition, TArray<FString>& OutErrorMessages) override;
	virtual bool ProcessAttribute(const CAttributeValue& Payload, const FEnumDefinition& Definition, TArray<FString>& OutErrorMessages) override;
};
