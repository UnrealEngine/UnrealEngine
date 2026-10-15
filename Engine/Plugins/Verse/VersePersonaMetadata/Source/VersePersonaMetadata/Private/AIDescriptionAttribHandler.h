// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IVerseCustomAttributeHandler.h"

class AUTORTFM_DISABLE FAIDescriptionAttribHandler : public IVerseCustomAttributeHandler
{
public:
	void RegisterHandlerForAttributes();

	virtual bool ProcessAttribute(const Verse::CAttributeValue& Payload, const Verse::FDataDefinition& Definition, TArray<FString>& OutErrorMessages) override;
};
