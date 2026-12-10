// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
