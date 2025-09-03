// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassProcessor.h"
#include "MassEnvQueryProcessorBase.generated.h"

class UEnvQueryNode;

/** Processor for completing MassEQSSubsystem Requests sent from UMassEnvQueryTest_MassEntityTags */
UCLASS(Abstract, meta = (DisplayName = "Mass EQS Processor Base"))
class MASSEQS_API UMassEnvQueryProcessorBase : public UMassProcessor
{
	GENERATED_BODY()

protected:
	virtual void InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager);
	
	TSubclassOf<UEnvQueryNode> CorrespondingRequestClass;
	int32 CachedRequestQueryIndex = -1;
};
