// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ActorFactories/ActorFactory.h"
#include "AssetDefinition.h"
#include "AssetDefinitionDefault.h"
#include "Containers/ArrayView.h"
#include "Factories/Factory.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Misc/CoreMiscDefines.h"
#include "Relevancy/TakeRecorderRelevancyRuleSetTemplate.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPtr.h"

#include "TakeRecorderRelevancyRuleSetTemplateFactories.generated.h"

struct FAssetData;

/** Content browser entry for relevancy rule set templates. */
UCLASS(Experimental)
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") UAssetDefinition_TakeRecorderRelevancyRuleSetTemplate : public UAssetDefinitionDefault
{
	GENERATED_BODY()

public:
	//~ Begin UAssetDefinition
	virtual FText GetAssetDisplayName() const override
	{
		return NSLOCTEXT("TakeRecorderRelevancyRuleSetTemplateFactories", "RuleSetTemplateDisplayName", "Relevancy Rule Set Template");
	}

	virtual FLinearColor GetAssetColor() const override
	{
		return FLinearColor(FColor(110, 190, 120));
	}

	virtual TSoftClassPtr<UObject> GetAssetClass() const override
	{
		return UTakeRecorderRelevancyRuleSetTemplate::StaticClass();
	}

	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override
	{
		static const FAssetCategoryPath Categories[] = { EAssetCategoryPaths::Cinematics };
		return Categories;
	}
	//~ End UAssetDefinition
};

/** Creates relevancy rule set templates from the content browser. */
UCLASS(Experimental)
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") UTakeRecorderRelevancyRuleSetTemplateFactory : public UFactory
{
	GENERATED_BODY()

public:
	/** Sets the factory up to create new templates and open them for editing. */
	UTakeRecorderRelevancyRuleSetTemplateFactory();

	//~ Begin UFactory
	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags InFlags, UObject* InContext, FFeedbackContext* InWarn) override;
	//~ End UFactory
};

/** Places a rule set actor when a relevancy rule set template is dropped into a level, creating its evaluators from the template. */
UCLASS(Experimental)
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") UActorFactoryTakeRecorderRelevancyRuleSet : public UActorFactory
{
	GENERATED_BODY()

public:
	/** Sets the actor class placed and the name shown when placing. */
	UActorFactoryTakeRecorderRelevancyRuleSet();

	//~ Begin UActorFactory
	virtual bool CanCreateActorFrom(const FAssetData& InAssetData, FText& OutErrorMsg) override;
	virtual void PostSpawnActor(UObject* InAsset, AActor* InNewActor) override;
	virtual UObject* GetAssetFromActorInstance(AActor* InActorInstance) override;
	//~ End UActorFactory
};
