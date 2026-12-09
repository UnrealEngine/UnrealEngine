// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tools/MetaHumanTargetPreviewLoader.h"

#include "MetaHumanConformPreview.generated.h"

class UContextObjectStore;
class UWorld;
class UCharacterMaterialEditTool;
class UMetaHumanConformPreviewProperties;
class UMetaHumanConformPreviewAppearance;
class UMetaHumanConformTargetScene;

/** Owns one conform tool's preview resources; geometry caching is shared through the context store. */
UCLASS()
class UMetaHumanConformPreview : public UObject
{
	GENERATED_BODY()

public:
	void Initialize(UWorld* World, UContextObjectStore* ContextStore, UMetaHumanConformPreviewProperties* Properties,
		UCharacterMaterialEditTool* MaterialTool, FName GrayAppearanceName, FSimpleDelegate OnPropertiesChanged);
	void Tick();
	void SetSelections(TArray<FMetaHumanTargetPreviewSelection> Selections);
	void Cancel();
	/** Stops callbacks before the owner tears down mechanics that reference the scene. */
	void StopLoading();
	void Shutdown();
	bool IsBusy() const;
	FText GetStatus() const;
	UMetaHumanConformTargetScene* GetScene() const;
	bool HandlePropertyModified(FName PropertyName);
	void UpdatePlacement();

	/** Optional validation and interaction cancellation before installing a completed target. */
	DECLARE_DELEGATE_RetVal_TwoParams(bool, FPrepareTarget, FName, UObject*);
	FPrepareTarget PrepareTarget;
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnTargetInstalled, FName, UObject*);
	FOnTargetInstalled OnTargetInstalled;
	/** Runs while the old geometry is still available, before a slot is removed. */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnTargetRemoving, FName);
	FOnTargetRemoving OnTargetRemoving;

private:
	void HandleReady(FName Slot, UObject* Asset, UMaterialInterface* Material, UMetaHumanTargetPreviewLoader::FResultPtr Result);
	void HandleRemoved(FName Slot);

	UPROPERTY()
	TWeakObjectPtr<UMetaHumanConformPreviewProperties> Properties;

	UPROPERTY()
	TObjectPtr<UMetaHumanConformTargetScene> Scene;

	UPROPERTY()
	TObjectPtr<UMetaHumanTargetPreviewLoader> Loader;

	UPROPERTY()
	TObjectPtr<UMetaHumanConformPreviewAppearance> Appearance;

	uint64 Revision = 0;
};
