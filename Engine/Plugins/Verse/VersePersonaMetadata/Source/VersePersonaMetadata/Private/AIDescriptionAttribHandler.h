// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IVerseCustomAttributeHandler.h"

class AUTORTFM_DISABLE FAIDescriptionAttribHandler : public IVerseCustomAttributeHandler
{
public:
	void RegisterHandlerForAttributes();

	virtual bool ProcessAttribute(const Verse::CAttributeValue& Payload, const Verse::FDataDefinition& Definition, TArray<FString>& OutErrorMessages) override;
};
