// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"
#include "UObject/Interface.h"
#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"
#include "VerseTagAssetInterface.generated.h"

#define UE_API VERSETAGS_API

/** Interface for assets which contain tags */
UINTERFACE(BlueprintType, MinimalAPI, meta=(CannotImplementInterfaceInBlueprint))
class UVerseTagAssetInterface : public UInterface
{
	GENERATED_UINTERFACE_BODY()
};

class IVerseTagAssetInterface
{
	GENERATED_IINTERFACE_BODY()

	/**
	 * Get any owned tags on the asset
	 * 
	 * @param OutTags	[OUT] Set of tags on the asset
	 */
	UFUNCTION(Category = Tags)
	virtual void GetTagTypeInfos(FVerseTagTypeInfoContainer& TagTypeInfos) const=0;

	/**
	 * Check if the asset has a tag that matches against the specified tag (expands to include parents of asset tags)
	 * 
	 * @param TagTypeInfo	Tag to check for a match
	 * 
	 * @return True if the asset has a tag that matches, false if not
	 */
	UFUNCTION(Category=Tags)
	UE_API virtual bool HasMatchingTag(FVerseTagTypeInfo TagTypeInfo) const;

	/**
	 * Check if the asset has tags that matches against all of the specified tags (expands to include parents of asset tags)
	 * 
	 * @param TagTypeInfos			Tag container to check for a match
	 * 
	 * @return True if the asset has matches all of the tags, will be true if container is empty
	 */
	UFUNCTION(Category=Tags)
	UE_API virtual bool HasAllMatchingTags(const FVerseTagTypeInfoContainer& TagTypeInfos) const;

	/**
	 * Check if the asset has tags that matches against any of the specified tags (expands to include parents of asset tags)
	 * 
	 * @param TagTypeInfos			Tag container to check for a match
	 * 
	 * @return True if the asset has matches any of the tags, will be false if container is empty
	 */
	UFUNCTION(Category=Tags)
	UE_API virtual bool HasAnyMatchingTags(const FVerseTagTypeInfoContainer& TagTypeInfos) const;
};

#undef UE_API
