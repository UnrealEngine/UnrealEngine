// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Relevancy/TakeRecorderRelevancyRuleSetTemplateFactories.h"

#include "AssetRegistry/AssetData.h"
#include "Internationalization/Internationalization.h"
#include "Relevancy/TakeRecorderRelevancyRuleSetActor.h"
#include "Templates/Casts.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TakeRecorderRelevancyRuleSetTemplateFactories)

#define LOCTEXT_NAMESPACE "TakeRecorderRelevancyRuleSetTemplateFactories"

UTakeRecorderRelevancyRuleSetTemplateFactory::UTakeRecorderRelevancyRuleSetTemplateFactory()
{
	SupportedClass = UTakeRecorderRelevancyRuleSetTemplate::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UTakeRecorderRelevancyRuleSetTemplateFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags InFlags, UObject* InContext, FFeedbackContext* InWarn)
{
	return NewObject<UTakeRecorderRelevancyRuleSetTemplate>(InParent, InClass, InName, InFlags | RF_Transactional);
}

UActorFactoryTakeRecorderRelevancyRuleSet::UActorFactoryTakeRecorderRelevancyRuleSet()
{
	DisplayName = LOCTEXT("DisplayName", "Relevancy Rule Set");
	NewActorClass = ATakeRecorderRelevancyRuleSetActor::StaticClass();
}

bool UActorFactoryTakeRecorderRelevancyRuleSet::CanCreateActorFrom(const FAssetData& InAssetData, FText& OutErrorMsg)
{
	if (InAssetData.IsValid() && InAssetData.IsInstanceOf(UTakeRecorderRelevancyRuleSetTemplate::StaticClass()))
	{
		return true;
	}

	OutErrorMsg = LOCTEXT("NoTemplate", "A relevancy rule set template must be specified.");
	return false;
}

void UActorFactoryTakeRecorderRelevancyRuleSet::PostSpawnActor(UObject* InAsset, AActor* InNewActor)
{
	Super::PostSpawnActor(InAsset, InNewActor);

	ATakeRecorderRelevancyRuleSetActor* RuleSetActor = Cast<ATakeRecorderRelevancyRuleSetActor>(InNewActor);
	UTakeRecorderRelevancyRuleSetTemplate* Template = Cast<UTakeRecorderRelevancyRuleSetTemplate>(InAsset);
	if (RuleSetActor && Template)
	{
		RuleSetActor->BuildFromTemplate(*Template);
	}
}

UObject* UActorFactoryTakeRecorderRelevancyRuleSet::GetAssetFromActorInstance(AActor* InActorInstance)
{
	const ATakeRecorderRelevancyRuleSetActor* RuleSetActor = Cast<ATakeRecorderRelevancyRuleSetActor>(InActorInstance);
	return RuleSetActor ? RuleSetActor->GetTemplate().LoadSynchronous() : nullptr;
}

#undef LOCTEXT_NAMESPACE // "TakeRecorderRelevancyRuleSetTemplateFactories"
