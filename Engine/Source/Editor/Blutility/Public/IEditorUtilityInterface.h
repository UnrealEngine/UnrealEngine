// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Interface.h"
#include "UObject/SoftObjectPtr.h"

#include "IEditorUtilityInterface.generated.h"

USTRUCT()
struct FAssetActionSupportCondition
{
	GENERATED_BODY()

	/**
	 * This is a content browser styled filter.  For example, ..._N AND VirtualTextureStreaming=FALSE, would require that
	 * asset tag VirtualTextureStreaming be false, and the asset name end in _N.
	 *
	 * You can learn more about the content browser search syntax in the "Advanced Search Syntax" documentation.
	 */
	UPROPERTY(EditAnywhere, Category=Condition)
	FString Filter;

	/**
	 * This is the failure reason to reply to the user with if the condition above fails.
	 * If you fill in the reason, it will override the default failure text in the tooltip for the function menu option.
	 */
	UPROPERTY(EditAnywhere, Category=Condition, meta=(MultiLine=true))
	FString FailureReason;

	/**
	 * If this filter does not pass, show the corresponding functions from the menu anyways.
	 * If true, the menu option will display with the error tooltip, but be disabled.
	 * If false, the menu options will be removed entirely.
	 */
	UPROPERTY(EditDefaultsOnly, Category = "Asset Support")
	bool bShowInMenuIfFilterFails = true;
};

UINTERFACE(MinimalAPI, BlueprintType)
class UEditorUtilityInterface : public UInterface
{
	GENERATED_UINTERFACE_BODY()
};

class IEditorUtilityInterface
{
	GENERATED_IINTERFACE_BODY()

public:
	/** Gets the statically determined supported classes, used as a first pass filter when determining if this action can be used on a given asset/actor. */
	virtual const TArray<TSoftClassPtr<UObject>>& GetSupportedClasses() const = 0;

	/** Whether this action's implementation is up to date (i.e. hasn't overridden deprecated members). Each implementer computes this independently — see its GetAssetRegistryTags(). */
	virtual bool IsLatestVersion() const = 0;

	/**
	 * Whether SupportedClasses should be treated as a filter against a Blueprint asset's parent class.
	 * Asset-only concept; actor actions have no equivalent, so this defaults to false.
	 */
	virtual bool IsActionForBlueprints() const { return false; }

	/**
	 * The supported conditions gating this action, evaluated using content-browser filter syntax.
	 * Asset-only concept; actor actions have no equivalent, so this defaults to empty.
	 */
	virtual const TArray<FAssetActionSupportCondition>& GetSupportedConditions() const
	{
		static const TArray<FAssetActionSupportCondition> Empty;
		return Empty;
	}
};
