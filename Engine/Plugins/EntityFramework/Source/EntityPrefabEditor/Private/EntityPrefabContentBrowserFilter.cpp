// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabContentBrowserFilter.h"

#include "Blueprint/BlueprintSupport.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Entity.h"
#include "FrontendFilterBase.h"
#include "Misc/PackageName.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityPrefabContentBrowserFilter)

#define LOCTEXT_NAMESPACE "EntityPrefabContentBrowserFilter"

class FFrontendFilter_CompiledEntityPrefab : public FFrontendFilter
{
public:
	FFrontendFilter_CompiledEntityPrefab(TSharedPtr<FFrontendFilterCategory> InCategory)
		: FFrontendFilter(InCategory)
	{
	}

	virtual FString GetName() const override
	{
		return TEXT("CompiledEntityPrefab");
	}

	virtual FText GetDisplayName() const override
	{
		return LOCTEXT("CompiledEntityPrefabDisplayName", "Compiled Entity Prefab");
	}

	virtual FText GetToolTipText() const override
	{
		return LOCTEXT("CompiledEntityPrefabFilterToolTip", "Compiled Entity Prefab.");
	}

	virtual FLinearColor GetColor() const override
	{
		return FLinearColor(0.4f, 0.8f, 0.4f);
	}

	virtual bool PassesFilter(FAssetFilterType InItem) const override
	{
		FAssetData AssetData;
		if (!InItem.Legacy_TryGetAssetData(AssetData))
		{
			return false;
		}

		// Filter out assets that are not BPGC
		if (!AssetData.IsInstanceOf<UBlueprintGeneratedClass>())
		{
			return false;
		}

		// Prefer the real class hierarchy when the asset is already loaded
		if (const UClass* NativeClass = Cast<UClass>(AssetData.FastGetAsset(false)))
		{
			return NativeClass->IsChildOf(verse::entity::StaticClass());
		}

		FString ParentClassName;
		if (!AssetData.GetTagValue(FBlueprintTags::NativeParentClassPath, ParentClassName))
		{
			AssetData.GetTagValue(FBlueprintTags::ParentClassPath, ParentClassName);
		}

		const UClass* ParentClass = ParentClassName.IsEmpty() ? nullptr : UClass::TryFindTypeSlow<UClass>(FPackageName::ExportTextPathToObjectPath(ParentClassName));
		return ParentClass && ParentClass->IsChildOf(verse::entity::StaticClass());
	}
};

void UEntityPrefabContentBrowserFilter::AddFrontEndFilterExtensions(TSharedPtr<FFrontendFilterCategory> DefaultCategory, TArray<TSharedRef<FFrontendFilter>>& InOutFilterList) const
{
	static const TSharedRef<FFrontendFilterCategory> EntityCategory = MakeShared<FFrontendFilterCategory>(LOCTEXT("EntityFilterCategory", "Entity"), LOCTEXT("EntityFilterCategoryTooltip", "Filter by entity assets."));
	InOutFilterList.Add(MakeShared<FFrontendFilter_CompiledEntityPrefab>(EntityCategory));
}

#undef LOCTEXT_NAMESPACE
