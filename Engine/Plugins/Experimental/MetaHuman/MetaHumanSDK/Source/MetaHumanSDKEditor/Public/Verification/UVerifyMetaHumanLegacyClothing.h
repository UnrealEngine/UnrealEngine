// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "MetaHumanVerificationRuleCollection.h"

#include "UVerifyMetaHumanLegacyClothing.generated.h"

/**
 * Verifies that a piece of clothing confirms to the standard for legacy clothing packages
 */
UCLASS()
class METAHUMANSDKEDITOR_API UUVerifyMetaHumanLegacyClothing : public UMetaHumanVerificationRuleBase
{
	GENERATED_BODY()

public:
	virtual void Verify_Implementation(const UObject* ToVerify, UMetaHumanAssetReport* Report, const FMetaHumansVerificationOptions& Options) const override;
};
