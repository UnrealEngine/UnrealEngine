// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EnvironmentQuery/Contexts/EnvQueryContext_Querier.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Controller.h"
#include "AISystem.h"
#include "VisualLogger/VisualLogger.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_Actor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EnvQueryContext_Querier)

UEnvQueryContext_Querier::UEnvQueryContext_Querier(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
}

void UEnvQueryContext_Querier::ProvideContext(FEnvQueryInstance& QueryInstance, FEnvQueryContextData& ContextData) const
{
	UObject* Owner = QueryInstance.Owner.Get();
	AActor* QueryOwner = Cast<AActor>(Owner);
	UE_CVLOG(GET_AI_CONFIG_VAR(bAllowControllersAsEQSQuerier) == false && Cast<AController>(QueryOwner) != nullptr, QueryOwner, LogEQS, Warning, TEXT("Using Controller as query's owner is dangerous since Controller's location is usually not what you expect it to be!"));

	bool bContextFilled = false;
	if (const UEnvQueryItemType_ObjectBase* QuerierItemType = UEnvQueryManager::FindQuerierItemType(Owner))
	{
		ContextData.ValueType = nullptr;
		QuerierItemType->SetObjectContext(ContextData, Owner);
		bContextFilled = (ContextData.ValueType != nullptr);
	}

	// An item type that does not fill the context (e.g. one that keeps the base SetObjectContext) gets the
	// result this context gave before item types could describe queriers.
	if (!bContextFilled)
	{
		UEnvQueryItemType_Actor::SetContextHelper(ContextData, QueryOwner);
	}
}

