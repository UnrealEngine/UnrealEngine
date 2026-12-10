// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Guid.h"
#include "Relevancy/TakeRecorderRelevancyRuleSetDefinition.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "TakeRecorderRelevancyRuleSetTemplate.generated.h"

#define UE_API TAKESCORE_API

class FProperty;
struct FPropertyChangedEvent;

/** One evaluator of a rule set template. */
USTRUCT(meta = (DevelopmentStatus = "Experimental"))
struct UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FTakeRecorderRelevancyRuleSetTemplateEntry
{
	GENERATED_BODY()

	/**
	 * Identifies the entry to the actors placed from the template, so each of their evaluators, and the settings changed on it,
	 * follows its entry when entries are added, removed or reordered. Unique within the template. Pasting over an entry keeps that
	 * entry's id.
	 */
	UPROPERTY(meta = (IgnoreForMemberInitializationTest))
	FGuid Id = FGuid::NewGuid();

	/** Class of the evaluator and the settings evaluators created from this entry start with. */
	UPROPERTY(EditAnywhere, Category = "Relevancy", meta = (ShowOnlyInnerProperties))
	FTakeRecorderRelevancyEvaluatorDefinition Evaluator;
};

/**
 * Configuration of a rule set that can be placed as any number of rule set actors. Holds evaluator classes and settings only.
 * The evaluators are created by each actor placed from it.
 */
UCLASS(MinimalAPI, BlueprintType, Experimental)
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") UTakeRecorderRelevancyRuleSetTemplate : public UObject
{
	GENERATED_BODY()

public:
	//~ Begin UObject
#if WITH_EDITOR
	UE_API virtual void PostLoad() override;
	UE_API virtual void PreEditChange(FProperty* InPropertyAboutToChange) override;
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;
#endif // WITH_EDITOR
	//~ End UObject

	/** Evaluators each actor placed from this template gets. Changes apply to every placed actor, except settings changed on that actor. */
	UPROPERTY(EditAnywhere, Category = "Relevancy")
	TArray<FTakeRecorderRelevancyRuleSetTemplateEntry> Evaluators;

#if WITH_EDITORONLY_DATA
private:
	/** Entry ids before the edit in progress, so an edit that pastes over entries can give them their ids back. */
	TArray<FGuid> IdsBeforeEdit;
#endif // WITH_EDITORONLY_DATA
};

#undef UE_API
