// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetTypeActions/AssetTypeActions_ClassTypeBase.h"

DECLARE_LOG_CATEGORY_EXTERN(LogAssetTypeActions_VerseClass, Log, All);

class UVerseClass;
enum class EAssetTypeActivationOpenedMethod : uint8;

class FAssetTypeActions_VerseClass : public FAssetTypeActions_ClassTypeBase
{
public:
	//~ IAssetTypeActions
	virtual FText GetName() const override { return NSLOCTEXT("AssetTypeActions", "AssetTypeActions_VerseClass", "Verse Class"); }
	virtual FColor GetTypeColor() const override { return FColor(201, 185, 29); }
	virtual UClass* GetSupportedClass() const override;
	virtual uint32 GetCategories() override { return EAssetTypeCategories::Gameplay; }
	virtual bool HasActions(const TArray<UObject*>& InObjects) const override;
	virtual void GetActions(const TArray<UObject*>& InObjects, struct FToolMenuSection& Section) override;
	virtual const TArray<FText>& GetSubMenus() const override;
	virtual void OpenAssetEditor(const TArray<UObject*>& InObjects, TSharedPtr<IToolkitHost> EditWithinLevelEditor) override;
	virtual void OpenAssetEditor(const TArray<UObject*>& InObjects, const EAssetTypeActivationOpenedMethod OpenedMethod, TSharedPtr<IToolkitHost> EditWithinLevelEditor = TSharedPtr<IToolkitHost>()) override;
	virtual bool SupportsOpenedMethod(const EAssetTypeActivationOpenedMethod OpenedMethod) const override;

	//~ FAssetTypeActions_ClassTypeBase
	virtual TWeakPtr<IClassTypeActions> GetClassTypeActions(const FAssetData& AssetData) const override;
};
