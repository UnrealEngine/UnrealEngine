// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/AnimBank.h"
#include "UObject/FrameworkObjectVersion.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/UObjectThreadContext.h"
#include "EngineUtils.h"
#include "AnimationUtils.h"
#include "Logging/MessageLog.h"
#include "DerivedDataCacheInterface.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimBank)

#define LOCTEXT_NAMESPACE "AnimBank"

CSV_DECLARE_CATEGORY_MODULE_EXTERN(ENGINE_API, Animation);

UAnimBank::UAnimBank(const FObjectInitializer& ObjectInitializer)
: Super(ObjectInitializer)
{
}

void UAnimBank::Serialize(FArchive& Ar)
{
	LLM_SCOPE(ELLMTag::Animation);
	
	Ar.UsingCustomVersion(FFrameworkObjectVersion::GUID);
	Ar.UsingCustomVersion(FUE5MainStreamObjectVersion::GUID);

	Super::Serialize(Ar);
}

void UAnimBank::PostLoad()
{
	Super::PostLoad();
}

void UAnimBank::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
	Super::PreSave(ObjectSaveContext);
}

#if WITH_EDITOR

void UAnimBank::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (!IsTemplate() && !FUObjectThreadContext::Get().IsRoutingPostLoad)
	{
		MarkPackageDirty();
	}

	if (PropertyChangedEvent.Property)
	{
		if (PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UAnimBank, Items))
		{
			// ...
		}
	}
}

bool UAnimBank::GetAllAnimationSequencesReferred(TArray<UAnimationAsset*>& AnimationAssets, bool bRecursive)
{
	Super::GetAllAnimationSequencesReferred(AnimationAssets, bRecursive);

	for (FAnimBankItem& BankItem : Items)
	{
		if (BankItem.Sequence && !AnimationAssets.Contains(BankItem.Sequence))
		{
			BankItem.Sequence->HandleAnimReferenceCollection(AnimationAssets, bRecursive);
		}
	}

	return AnimationAssets.Num() > 0;
}

template<class AssetType>
inline void HandleAnimBankReferenceReplacement(AssetType*& OriginalAsset, const TMap<UAnimationAsset*, UAnimationAsset*>& ReplacementMap)
{
	AssetType* CacheOriginalAsset = OriginalAsset;
	OriginalAsset = nullptr;

	if (UAnimationAsset* const* ReplacementAsset = ReplacementMap.Find(CacheOriginalAsset))
	{
		OriginalAsset = Cast<AssetType>(*ReplacementAsset);
	}
}

template<class AssetType>
inline void HandleAnimBankReferenceReplacement(TObjectPtr<AssetType>& OriginalAsset, const TMap<UAnimationAsset*, UAnimationAsset*>& ReplacementMap)
{
	HandleAnimBankReferenceReplacement(static_cast<AssetType*&>(OriginalAsset), ReplacementMap);
}

void UAnimBank::ReplaceReferredAnimations(const TMap<UAnimationAsset*, UAnimationAsset*>& ReplacementMap)
{
	Super::ReplaceReferredAnimations(ReplacementMap);

	for (FAnimBankItem& BankItem : Items)
	{
		HandleAnimBankReferenceReplacement(BankItem.Sequence, ReplacementMap);
	}
}

#endif

#undef LOCTEXT_NAMESPACE 