// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanIdentityAutoRigTypes.h"
#include "Engine/DeveloperSettings.h"

#include "MetaHumanIdentityAutoRigSettings.generated.h"

UCLASS(config = EditorPerProjectUserSettings)
class UMetaHumanIdentityAutoRigSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UPROPERTY(config)
	EMetaHumanAutoRigType RigType = EMetaHumanAutoRigType::JointsOnly;

	UPROPERTY(config)
	bool bRefineExpressions = false;
};
