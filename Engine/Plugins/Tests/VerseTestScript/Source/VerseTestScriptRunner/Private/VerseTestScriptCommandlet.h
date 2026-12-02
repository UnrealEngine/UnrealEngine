// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Commandlets/Commandlet.h"
#include "VerseTestScriptCommandlet.generated.h"

UCLASS()
class UVerseTestScriptCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UVerseTestScriptCommandlet();

	virtual int32 Main(const FString& Params) override;
};
