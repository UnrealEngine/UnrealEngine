// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Relevancy/TakeRecorderRelevancyRuleSetActor.h"

#include "Components/SceneComponent.h"
#include "Containers/Map.h"
#include "EngineDefines.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Guid.h"
#include "Relevancy/TakeRecorderRelevancyEvaluator.h"
#include "Relevancy/TakeRecorderRelevancyEvaluatorSettings.h"
#include "Relevancy/TakeRecorderRelevancyRuleSetDefinition.h"
#include "Relevancy/TakeRecorderRelevancyRuleSetTemplate.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/PropertyPortFlags.h"

#if WITH_EDITORONLY_DATA
#include "Components/BillboardComponent.h"
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
#include "Misc/AssertionMacros.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/UnrealType.h"
#endif // WITH_EDITOR

#if UE_ENABLE_DEBUG_DRAWING
#include "Debug/DebugDrawService.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "SceneInterface.h"
#include "SceneView.h"
#endif // UE_ENABLE_DEBUG_DRAWING

#include UE_INLINE_GENERATED_CPP_BY_NAME(TakeRecorderRelevancyRuleSetActor)

ATakeRecorderRelevancyRuleSetActor::ATakeRecorderRelevancyRuleSetActor(const FObjectInitializer& InObjectInitializer)
	: Super(InObjectInitializer)
{
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

#if WITH_EDITORONLY_DATA
	if (UBillboardComponent* Sprite = CreateEditorOnlyDefaultSubobject<UBillboardComponent>(TEXT("Sprite")))
	{
		Sprite->SetupAttachment(RootComponent);
	}
#endif // WITH_EDITORONLY_DATA
}

void ATakeRecorderRelevancyRuleSetActor::PostRegisterAllComponents()
{
	Super::PostRegisterAllComponents();

#if WITH_EDITOR
	// Levels are not re-saved when their template changes, so an actor loaded in any world catches up here, without marking it dirty.
	if (!bSyncedAfterRegister && !Template.IsNull())
	{
		bSyncedAfterRegister = true;
		SyncWithTemplate(false);
	}
#endif // WITH_EDITOR

#if UE_ENABLE_DEBUG_DRAWING
	if (!DebugDrawHandle.IsValid())
	{
		DebugDrawHandle = UDebugDrawService::Register(UTakeRecorderRelevancyEvaluator::DebugShowFlagName, FDebugDrawDelegate::CreateUObject(this, &ATakeRecorderRelevancyRuleSetActor::OnDebugDraw));
	}
#endif // UE_ENABLE_DEBUG_DRAWING
}

void ATakeRecorderRelevancyRuleSetActor::PostUnregisterAllComponents()
{
#if UE_ENABLE_DEBUG_DRAWING
	if (DebugDrawHandle.IsValid())
	{
		UDebugDrawService::Unregister(DebugDrawHandle);
		DebugDrawHandle.Reset();
	}
#endif // UE_ENABLE_DEBUG_DRAWING

	Super::PostUnregisterAllComponents();
}

#if WITH_EDITOR
void ATakeRecorderRelevancyRuleSetActor::PreSave(FObjectPreSaveContext InObjectSaveContext)
{
	Super::PreSave(InObjectSaveContext);

	// Levels are not re-saved when their template changes, so cooked data is brought in line with the template here.
	if (InObjectSaveContext.IsCooking() && !Template.IsNull())
	{
		SyncWithTemplate(false);
	}
}

void ATakeRecorderRelevancyRuleSetActor::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	const FName MemberPropertyName = InPropertyChangedEvent.GetMemberPropertyName();
	if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(ATakeRecorderRelevancyRuleSetActor, Template))
	{
		if (UTakeRecorderRelevancyRuleSetTemplate* LoadedTemplate = Template.LoadSynchronous())
		{
			BuildFromTemplate(*LoadedTemplate);
		}
		else
		{
			Evaluators.Reset();
			++Revision;
		}
	}
	// Edits that cannot change the evaluators, such as moving the actor, keep the revision so previews are not rebuilt. An unknown
	// property, as after undo, may have changed them.
	else if (MemberPropertyName.IsNone() || MemberPropertyName == GET_MEMBER_NAME_CHECKED(ATakeRecorderRelevancyRuleSetActor, Evaluators))
	{
		++Revision;
	}
}
#endif // WITH_EDITOR

void ATakeRecorderRelevancyRuleSetActor::BuildFromTemplate(UTakeRecorderRelevancyRuleSetTemplate& InTemplate)
{
	Modify();

	Template = &InTemplate;
	Evaluators.Reset();
	SyncWithTemplate(false);

	// The sync sees no change when the old and new templates both have no evaluators.
	++Revision;
}

void ATakeRecorderRelevancyRuleSetActor::SyncWithTemplate(bool bInMarkDirty)
{
	const UTakeRecorderRelevancyRuleSetTemplate* LoadedTemplate = Template.LoadSynchronous();
	if (!LoadedTemplate)
	{
		return;
	}

	if (bInMarkDirty)
	{
		Modify();
	}

	if (Evaluators.SyncWithTemplate(*LoadedTemplate, this, bInMarkDirty))
	{
		++Revision;
	}
}

FTakeRecorderRelevancyRuleSet ATakeRecorderRelevancyRuleSetActor::ToRuleSet() const
{
	FTakeRecorderRelevancyRuleSet RuleSet;
	RuleSet.Evaluators = TArray<TObjectPtr<UTakeRecorderRelevancyEvaluator>>(Evaluators.GetEvaluators());
	return RuleSet;
}

bool FTakeRecorderRelevancyRuleSetActorEvaluators::SyncWithTemplate(const UTakeRecorderRelevancyRuleSetTemplate& InTemplate, UObject* InOuter, bool bInMarkDirty)
{
	// Each evaluator is found by the entry it was created from, so it follows its entry when entries are added, removed or
	// reordered. Taken at most once, so entries that share an id never share an evaluator.
	TMap<FGuid, int32> PreviousIndexByEntryId;
	const int32 NumPrevious = FMath::Min(Evaluators.Num(), SyncStates.Num());
	PreviousIndexByEntryId.Reserve(NumPrevious);
	for (int32 Index = 0; Index < NumPrevious; ++Index)
	{
		PreviousIndexByEntryId.FindOrAdd(SyncStates[Index].EntryId, Index);
	}

	TArray<TObjectPtr<UTakeRecorderRelevancyEvaluator>> UpdatedEvaluators;
	TArray<FTakeRecorderRelevancyRuleSetActorSyncState> UpdatedSyncStates;
	UpdatedEvaluators.Reserve(InTemplate.Evaluators.Num());
	UpdatedSyncStates.Reserve(InTemplate.Evaluators.Num());

	for (const FTakeRecorderRelevancyRuleSetTemplateEntry& Entry : InTemplate.Evaluators)
	{
		const FTakeRecorderRelevancyEvaluatorDefinition& EvaluatorDefinition = Entry.Evaluator;
		const UClass* EvaluatorClass = EvaluatorDefinition.EvaluatorClass.LoadSynchronous();

		UTakeRecorderRelevancyEvaluator* Evaluator = nullptr;
		const FInstancedPropertyBag* PreviousSyncedSettings = nullptr;
		int32 PreviousIndex = INDEX_NONE;
		if (PreviousIndexByEntryId.RemoveAndCopyValue(Entry.Id, PreviousIndex))
		{
			Evaluator = Evaluators[PreviousIndex].Get();
			PreviousSyncedSettings = &SyncStates[PreviousIndex].Settings;
		}

		FTakeRecorderRelevancyRuleSetActorSyncState& SyncState = UpdatedSyncStates.AddDefaulted_GetRef();
		SyncState.EntryId = Entry.Id;

		const bool bEvaluatorClassSetButUnloaded = !EvaluatorClass && !EvaluatorDefinition.EvaluatorClass.IsNull();
		if (bEvaluatorClassSetButUnloaded && ::IsValid(Evaluator))
		{
			// A class that is set but fails to load, like a broken redirector, should not lose its evaluator.
			UpdatedEvaluators.Add(Evaluator);
			if (PreviousSyncedSettings)
			{
				SyncState.Settings = *PreviousSyncedSettings;
			}
			continue;
		}

		// Explicit null test of Evaluator to avoid analyze issues on ::IsValid if it is unannotated.
		if (Evaluator && ::IsValid(Evaluator) && EvaluatorClass && Evaluator->GetClass() == EvaluatorClass)
		{
			// Updated in place, so takes in progress see the change.
			if (bInMarkDirty)
			{
				Evaluator->Modify();
			}

			UE::TakesCore::ApplyEvaluatorSettings(EvaluatorDefinition.Settings, *Evaluator, PreviousSyncedSettings);
		}
		else
		{
			Evaluator = EvaluatorDefinition.CreateEvaluator(InOuter);
		}

		// Kept even when null, so evaluators stay in step with the template entries.
		UpdatedEvaluators.Add(Evaluator);
		SyncState.Settings = EvaluatorDefinition.Settings;
	}

	// Unchanged synced settings mean every setting applied in place already held its value.
	bool bChanged = UpdatedEvaluators != Evaluators || UpdatedSyncStates.Num() != SyncStates.Num();
	for (int32 Index = 0; !bChanged && Index < UpdatedSyncStates.Num(); ++Index)
	{
		bChanged = UpdatedSyncStates[Index].EntryId != SyncStates[Index].EntryId
			|| !UpdatedSyncStates[Index].Settings.Identical(&SyncStates[Index].Settings, PPF_None);
	}

	if (bChanged)
	{
		Evaluators = MoveTemp(UpdatedEvaluators);
		SyncStates = MoveTemp(UpdatedSyncStates);
	}

	return bChanged;
}

#if UE_ENABLE_DEBUG_DRAWING
void ATakeRecorderRelevancyRuleSetActor::OnDebugDraw(UCanvas* InCanvas, APlayerController* InPlayerController)
{
	UWorld* World = GetWorld();
	const FSceneInterface* Scene = InCanvas && InCanvas->SceneView && InCanvas->SceneView->Family ? InCanvas->SceneView->Family->Scene : nullptr;
	if (!World || !Scene || Scene->GetWorld() != World)
	{
		return;
	}

	for (const TObjectPtr<UTakeRecorderRelevancyEvaluator>& Evaluator : Evaluators.GetEvaluators())
	{
		if (::IsValid(Evaluator))
		{
			Evaluator->DrawDebug(*World);
		}
	}
}
#endif // UE_ENABLE_DEBUG_DRAWING
