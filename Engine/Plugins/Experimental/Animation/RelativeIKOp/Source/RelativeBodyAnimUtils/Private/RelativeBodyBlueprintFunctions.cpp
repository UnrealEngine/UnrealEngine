// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativeBodyBlueprintFunctions.h"
#include "AnimationModifiersAssetUserData.h"
#include "RelativeBodyAnimNotifies.h"
#include "Animation/AnimSequence.h"
#include "Misc/ScopedSlowTask.h"

#define LOCTEXT_NAMESPACE "RelativeBodyBlueprintFunctions"

template <typename TRelativeBodyClass>
TRelativeBodyClass* FindRelativeBodyModifier(UAnimationModifiersAssetUserData* AssetUserData)
{
	const TArray<UAnimationModifier*>& ModifierInstances = AssetUserData->GetAnimationModifierInstances();
	for (UAnimationModifier* Modifier : ModifierInstances)
	{
		if (TRelativeBodyClass* CheckInst = Cast<TRelativeBodyClass>(Modifier))
		{
			return CheckInst;
		}
	}

	return nullptr;
}

template <typename TRelativeBodyClass>
TRelativeBodyClass* FindExactTypeBodyModifier(UAnimationModifiersAssetUserData* AssetUserData)
{
	const TArray<UAnimationModifier*>& ModifierInstances = AssetUserData->GetAnimationModifierInstances();
	for (UAnimationModifier* Modifier : ModifierInstances)
	{
		if (TRelativeBodyClass* CheckInst = ExactCast<TRelativeBodyClass>(Modifier))
		{
			return CheckInst;
		}
	}

	return nullptr;
}

void URelativeBodyAnimBlueprintFunctions::BulkUpdateRelativeBodyModifiers(TArray<UAnimSequenceBase*>& AnimationList, const FRelativeBodyAnimModifierOptions& Options)
{
	FScopedSlowTask ApplyModifiersTask(static_cast<float>(AnimationList.Num()), LOCTEXT("BulkUpdateProgress", "Updating and applying modifier to animation list"));
	ApplyModifiersTask.MakeDialog();
	for (UAnimSequenceBase* Anim : AnimationList)
	{
		ApplyModifiersTask.EnterProgressFrame(1.0f, FText::FromString(Anim->GetName()));
		UAnimationModifiersAssetUserData* AssetUserData = Anim->GetAssetUserData<UAnimationModifiersAssetUserData>();
		if (!AssetUserData)
		{
			UE_LOG(LogAnimation, Warning, TEXT("Unable to find modifier user data for anim: %s"), *Anim->GetName());
			continue;
		}

		TObjectPtr<URelativeBodyAnimModifier> UpdateModifierInst = FindRelativeBodyModifier<URelativeBodyAnimModifier>(AssetUserData);
		if (!UpdateModifierInst)
		{
			if (!AssetUserData->AddAnimationModifierOfClass(Anim, URelativeBodyAnimModifier::StaticClass()))
			{
				UE_LOG(LogAnimation, Warning, TEXT("Unable to create new modifier for anim: %s"), *Anim->GetName());
				continue;
			}

			UpdateModifierInst = FindRelativeBodyModifier<URelativeBodyAnimModifier>(AssetUserData);
		}

		if (!UpdateModifierInst)
		{
			continue;
		}

		UpdateModifierInst->SampleRate = Options.SampleRate;
		UpdateModifierInst->ContactThreshold = Options.ContactThreshold;
		UpdateModifierInst->SkeletalMeshAsset = Options.SkeletalMeshAsset;
		UpdateModifierInst->PhysicsAssetOverride = Options.PhysicsAssetOverride;
		UpdateModifierInst->DomainBodyNames = Options.DomainBodyNames;
		UpdateModifierInst->ContactBodyNames = Options.ContactBodyNames;
		UpdateModifierInst->NotifyClass = Options.NotifyClass;

		UAnimSequence* AnimSeq = Cast<UAnimSequence>(Anim);
		if (AnimSeq)
		{
			UpdateModifierInst->ApplyToAnimationSequence(AnimSeq);
		}
	}
}

void URelativeBodyAnimBlueprintFunctions::BulkUpdatePropBodyModifiers(UPARAM(ref) TArray<UAnimSequenceBase*>& AnimationList, const FPropBodyAnimModifierOptions& Options)
{
	// Just run body mod update if the options don't contain prop info
	if (Options.PropNotifyClass == nullptr || Options.PropMeshSettings.IsEmpty())
	{
		BulkUpdateRelativeBodyModifiers(AnimationList, Options);
		return;
	}
	
	FScopedSlowTask ApplyModifiersTask(static_cast<float>(AnimationList.Num()), LOCTEXT("BulkUpdateProgress", "Updating and applying prop/body modifiers to animation list"));
	ApplyModifiersTask.MakeDialog();
	for (UAnimSequenceBase* Anim : AnimationList)
	{
		ApplyModifiersTask.EnterProgressFrame(1.0f, FText::FromString(Anim->GetName()));
		UAnimationModifiersAssetUserData* AssetUserData = Anim->GetAssetUserData<UAnimationModifiersAssetUserData>();
		if (!AssetUserData)
		{
			UE_LOG(LogAnimation, Warning, TEXT("Unable to find modifier user data for anim: %s"), *Anim->GetName());
			continue;
		}

		TObjectPtr<URelativePropsAnimModifier> UpdateModifierInst = FindRelativeBodyModifier<URelativePropsAnimModifier>(AssetUserData);
		if (!UpdateModifierInst)
		{
			if (!AssetUserData->AddAnimationModifierOfClass(Anim, URelativePropsAnimModifier::StaticClass()))
			{
				UE_LOG(LogAnimation, Warning, TEXT("Unable to create new modifier for anim: %s"), *Anim->GetName());
				continue;
			}

			UpdateModifierInst = FindRelativeBodyModifier<URelativePropsAnimModifier>(AssetUserData);
		}

		if (!UpdateModifierInst)
		{
			continue;
		}
		
		UpdateModifierInst->PropsStaticMeshs.Empty(Options.PropMeshSettings.Num());
		UpdateModifierInst->PropsAttachBones.Empty(Options.PropMeshSettings.Num());
		UpdateModifierInst->PropsOffsetTransforms.Empty(Options.PropMeshSettings.Num());
		for (const FPropMeshSettings& PropSettings : Options.PropMeshSettings)
		{
			UpdateModifierInst->PropsStaticMeshs.Add(PropSettings.StaticMesh);
			UpdateModifierInst->PropsAttachBones.Add(PropSettings.AttachBoneName);
			UpdateModifierInst->PropsOffsetTransforms.Add(PropSettings.AttachTransform);
		}
		UpdateModifierInst->bPropsFloorInfoBaking = Options.bPropsFloorInfoBaking;
		UpdateModifierInst->PropsNotifyClass = Options.PropNotifyClass;
		
		// Always set these
		UpdateModifierInst->SampleRate = Options.SampleRate;
		UpdateModifierInst->ContactThreshold = Options.ContactThreshold;
		UpdateModifierInst->SkeletalMeshAsset = Options.SkeletalMeshAsset;
		UpdateModifierInst->PhysicsAssetOverride = Options.PhysicsAssetOverride;
		UpdateModifierInst->DomainBodyNames = Options.DomainBodyNames;
		UpdateModifierInst->ContactBodyNames = Options.ContactBodyNames;
		UpdateModifierInst->NotifyClass = nullptr;
		
		// TODO: Ideally we would just delete the old body modifier in this case
		bool bUpdateSeparateBodyModifier = false;
		TObjectPtr<URelativeBodyAnimModifier> BodyModifierInst = FindExactTypeBodyModifier<URelativeBodyAnimModifier>(AssetUserData);
		if (Options.NotifyClass != nullptr && BodyModifierInst != nullptr)
		{
			// Update body modifier to generate the 
			bUpdateSeparateBodyModifier = true;
			BodyModifierInst->SampleRate = Options.SampleRate;
			BodyModifierInst->ContactThreshold = Options.ContactThreshold;
			BodyModifierInst->SkeletalMeshAsset = Options.SkeletalMeshAsset;
			BodyModifierInst->PhysicsAssetOverride = Options.PhysicsAssetOverride;
			BodyModifierInst->DomainBodyNames = Options.DomainBodyNames;
			BodyModifierInst->ContactBodyNames = Options.ContactBodyNames;
			BodyModifierInst->NotifyClass = Options.NotifyClass;
		}
		else
		{
			UpdateModifierInst->NotifyClass = Options.NotifyClass;
		}

		UAnimSequence* AnimSeq = Cast<UAnimSequence>(Anim);
		if (AnimSeq)
		{
			UpdateModifierInst->ApplyToAnimationSequence(AnimSeq);
			if (bUpdateSeparateBodyModifier)
			{
				BodyModifierInst->ApplyToAnimationSequence(AnimSeq);
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
