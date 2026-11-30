// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "UObject/Object.h"
#include "MetaHumanConformPreviewAppearance.generated.h"

struct FConstStructView;
class UCharacterMaterialEditTool;
class UMetaHumanConformPreviewProperties;
class UMetaHumanConformTargetScene;

/** Applies shared conform preview settings without changing the character's committed appearance. */
UCLASS()
class UMetaHumanConformPreviewAppearance : public UObject
{
	GENERATED_BODY()

public:
	void Initialize(UMetaHumanConformPreviewProperties* InProperties, UCharacterMaterialEditTool* InMaterialTool, FName InGrayAppearanceName,
		FSimpleDelegate InOnPropertiesChanged);
	void Shutdown();
	void SetTargetScene(UMetaHumanConformTargetScene* InScene);
	bool HandlePropertyModified(FName PropertyName);
	void UpdateTargetAppearance();

private:
	void UpdateCharacterAppearance();
	void HandlePreviewAppearanceChanged(FConstStructView Payload);

	UPROPERTY()
	TWeakObjectPtr<UMetaHumanConformPreviewProperties> Properties;

	UPROPERTY()
	TWeakObjectPtr<UCharacterMaterialEditTool> MaterialTool;

	UPROPERTY()
	TWeakObjectPtr<UMetaHumanConformTargetScene> TargetScene;

	FName GrayAppearanceName;
	FDelegateHandle AppearanceChangedHandle;
	FSimpleDelegate OnPropertiesChanged;
};
