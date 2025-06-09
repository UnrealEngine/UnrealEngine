// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletonTemplateFramework/Labels/LabelCollectionAssetDefinition.h"

#include "SkeletonTemplateFramework/AbstractSkeletonLabelCollection.h"
#include "SkeletonTemplateFramework/Labels/LabelCollectionEditor.h"

#define LOCTEXT_NAMESPACE "UE::Anim::SkelTemplates"

FText UAssetDefinition_AbstractSkeletonLabelCollection::GetAssetDisplayName() const
{
	return LOCTEXT("LabelCollection", "UAF Label Collection");
}

FLinearColor UAssetDefinition_AbstractSkeletonLabelCollection::GetAssetColor() const
{
	return FLinearColor(FColor(73, 148, 98));
}

TSoftClassPtr<UObject> UAssetDefinition_AbstractSkeletonLabelCollection::GetAssetClass() const
{
	return UAbstractSkeletonLabelCollection::StaticClass();
}

EAssetCommandResult UAssetDefinition_AbstractSkeletonLabelCollection::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	if (OpenArgs.OpenMethod == EAssetOpenMethod::Edit)
	{
		TArray<UObject*> Assets = OpenArgs.LoadObjects<UObject>();
		
		MakeShared<UE::Anim::SkelTemplates::Labels::FLabelCollectionEditorToolkit>()->InitEditor(Assets);
	}

	return EAssetCommandResult::Handled;
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_AbstractSkeletonLabelCollection::GetAssetCategories() const
{
	static const auto Categories = { FAssetCategoryPath(EAssetCategoryPaths::Animation, LOCTEXT("UAFSubMenu", "Animation Framework")) };
	return Categories;
}

#undef LOCTEXT_NAMESPACE
