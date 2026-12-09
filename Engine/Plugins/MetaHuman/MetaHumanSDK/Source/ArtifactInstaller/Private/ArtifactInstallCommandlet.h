// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Commandlets/Commandlet.h"
#include "ArtifactInstallCommandlet.generated.h"

UCLASS()
class UArtifactInstallCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	UArtifactInstallCommandlet();

	virtual int32 Main(const FString& InParams) override;
};
