// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Abilities/Tasks/AbilityTask_WaitGameplayEffectApplied.h"
#include "AbilitySystemGlobals.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AbilityTask_WaitGameplayEffectApplied)

UAbilityTask_WaitGameplayEffectApplied::UAbilityTask_WaitGameplayEffectApplied(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UAbilityTask_WaitGameplayEffectApplied::Activate()
{
	if (GetASC())
	{
		RegisterDelegate();
	}
}

void UAbilityTask_WaitGameplayEffectApplied::OnApplyGameplayEffectCallback(UAbilitySystemComponent* Target, const FGameplayEffectSpec& SpecApplied, FActiveGameplayEffectHandle ActiveHandle)
{
	bool PassedComparison = false;

	AActor* AvatarActor = Target ? Target->GetAvatarActor_Direct() : nullptr;

	if (!Filter.FilterPassesForActor(AvatarActor))
	{
		return;
	}

	// Check tag queries if the ability task was created using with tag requirement params.
	if (!SourceTagRequirements.RequirementsMet(*SpecApplied.CapturedSourceTags.GetAggregatedTags()))
	{
		ABILITY_LOGF(Verbose, "WaitGameplayEffectApplied in Ability '%ls': Not triggering for Applied Spec: %ls, SourceTagRequirements not passed: %ls", *GetNameSafe(Ability), *SpecApplied.ToSimpleString(), *SourceTagRequirements.ToString());
		return;
	}

	if (!TargetTagRequirements.RequirementsMet(*SpecApplied.CapturedTargetTags.GetAggregatedTags()))
	{
		ABILITY_LOGF(Verbose, "WaitGameplayEffectApplied in Ability '%ls': Not triggering for Applied Spec: %ls, TargetTagRequirements not passed: %ls", *GetNameSafe(Ability), *SpecApplied.ToSimpleString(), *TargetTagRequirements.ToString());
		return;
	}

	FGameplayTagContainer AllAssetTags;
	SpecApplied.GetAllAssetTags(AllAssetTags);
	if (!AssetTagRequirements.RequirementsMet(AllAssetTags))
	{
		ABILITY_LOGF(Verbose, "WaitGameplayEffectApplied in Ability '%ls': Not triggering for Applied Spec: %ls, AssetTagRequirements not passed: %ls", *GetNameSafe(Ability), *SpecApplied.ToSimpleString(), *AssetTagRequirements.ToString());
		return;
	}

	FGameplayTagContainer AllGrantedTags;
	SpecApplied.GetAllGrantedTags(AllGrantedTags);
	if (!GrantedTagRequirements.RequirementsMet(AllGrantedTags))
	{
		ABILITY_LOGF(Verbose, "WaitGameplayEffectApplied in Ability '%ls': Not triggering for Applied Spec: %ls, GrantedTagRequirements not passed: %ls", *GetNameSafe(Ability), *SpecApplied.ToSimpleString(), *GrantedTagRequirements.ToString());
		return;
	}

	// Check tag queries if the ability task was created using with tag query params.
	if (!SourceTagQuery.IsEmpty() && !SourceTagQuery.Matches(*SpecApplied.CapturedSourceTags.GetAggregatedTags()))
	{
		ABILITY_LOGF(Verbose, "WaitGameplayEffectApplied in Ability '%ls': Not triggering for Applied Spec: %ls, SourceTagQuery not passed: %ls", *GetNameSafe(Ability), *SpecApplied.ToSimpleString(), *SourceTagQuery.GetDescription());
		return;
	}

	if (!TargetTagQuery.IsEmpty() && !TargetTagQuery.Matches(*SpecApplied.CapturedTargetTags.GetAggregatedTags()))
	{
		ABILITY_LOGF(Verbose, "WaitGameplayEffectApplied in Ability '%ls': Not triggering for Applied Spec: %ls, TargetTagQuery not passed: %ls", *GetNameSafe(Ability), *SpecApplied.ToSimpleString(), *TargetTagQuery.GetDescription());
		return;
	}

	if (!AssetTagQuery.IsEmpty() && !AssetTagQuery.Matches(AllAssetTags))
	{
		ABILITY_LOGF(Verbose, "WaitGameplayEffectApplied in Ability '%ls': Not triggering for Applied Spec: %ls, AssetTagQuery not passed: %ls", *GetNameSafe(Ability), *SpecApplied.ToSimpleString(), *AssetTagQuery.GetDescription());
		return;
	}

	if (!GrantedTagQuery.IsEmpty() && !GrantedTagQuery.Matches(AllGrantedTags))
	{
		ABILITY_LOGF(Verbose, "WaitGameplayEffectApplied in Ability '%ls': Not triggering for Applied Spec: %ls, GrantedTagQuery not passed: %ls", *GetNameSafe(Ability), *SpecApplied.ToSimpleString(), *GrantedTagQuery.GetDescription());
		return;
	}

	// We allow GameplayEffect application to trigger other GameplayEffect application (as of UE 5.7). However, in order to prevent infinite recursions, 
	// we don't allow any effect class to be applied recursively. Keep track of effect classes as this function is entered recursively and abort if the
	// current applied effect class is already being applied higher in the callstack.
	const TSubclassOf<UGameplayEffect> EffectClass = SpecApplied.Def ? SpecApplied.Def->GetClass() : nullptr;
	if (BroadcastingEffectStack.Contains(EffectClass))
	{
		ABILITY_LOGF(Error, "WaitGameplayEffectApplied in Ability '%ls': recursive application of '%ls' detected. This could cause an infinite loop, ignoring broadcast. Current stack: %ls", *GetNameSafe(Ability), *GetNameSafe(EffectClass), *GetBroadcastingEffectStackString());
		return;
	}
	else if (UE_LOG_ACTIVE(LogAbilitySystem, VeryVerbose) && !BroadcastingEffectStack.IsEmpty())
	{
		ABILITY_LOGF(VeryVerbose, "WaitGameplayEffectApplied in Ability '%ls': application of '%ls' causes no recursion. Current stack: %ls", *GetNameSafe(Ability), *GetNameSafe(EffectClass), *GetBroadcastingEffectStackString());
	}
	
	FGameplayEffectSpecHandle	SpecHandle(new FGameplayEffectSpec(SpecApplied));
	{
		BroadcastingEffectStack.Add(EffectClass);
		BroadcastDelegate(AvatarActor, SpecHandle, ActiveHandle);
		BroadcastingEffectStack.RemoveSingle(EffectClass);
	}

	if (TriggerOnce)
	{
		EndTask();
	}
}

FString UAbilityTask_WaitGameplayEffectApplied::GetBroadcastingEffectStackString() const
{
	TArray<FString> AllEffectNames;
	for (const TSubclassOf<UGameplayEffect>& ExistingEffectClass : BroadcastingEffectStack)
	{
		AllEffectNames.Add(GetNameSafe(ExistingEffectClass));

	}
	return FString::Join(AllEffectNames, TEXT(","));
}

void UAbilityTask_WaitGameplayEffectApplied::OnDestroy(bool AbilityEnded)
{
	if (GetASC())
	{
		RemoveDelegate();
	}

	Super::OnDestroy(AbilityEnded);
}

void UAbilityTask_WaitGameplayEffectApplied::SetExternalActor(AActor* InActor)
{
	if (InActor)
	{
		UseExternalOwner = true;
		ExternalOwner  = UAbilitySystemGlobals::GetAbilitySystemComponentFromActor(InActor);
	}
}

UAbilitySystemComponent* UAbilityTask_WaitGameplayEffectApplied::GetASC()
{
	if (UseExternalOwner)
	{
		return ExternalOwner;
	}
	return AbilitySystemComponent.Get();
}

