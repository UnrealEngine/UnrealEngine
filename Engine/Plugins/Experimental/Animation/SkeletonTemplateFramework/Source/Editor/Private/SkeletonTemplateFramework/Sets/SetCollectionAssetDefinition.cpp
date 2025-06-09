// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletonTemplateFramework/Sets/SetCollectionAssetDefinition.h"

#include "SkeletonTemplateFramework/Sets/SetCollectionEditor.h"
#include "SkeletonTemplateFramework/AbstractSkeletonSetCollection.h"

#define LOCTEXT_NAMESPACE "UE::Anim::SkelTemplates"

FText UAssetDefinition_AbstractSkeletonSetCollection::GetAssetDisplayName() const
{
	return LOCTEXT("SetCollection", "UAF Set Collection");
}

FLinearColor UAssetDefinition_AbstractSkeletonSetCollection::GetAssetColor() const
{
	return FLinearColor(FColor(148, 148, 73));
}

TSoftClassPtr<UObject> UAssetDefinition_AbstractSkeletonSetCollection::GetAssetClass() const
{
	return UAbstractSkeletonSetCollection::StaticClass();
}

EAssetCommandResult UAssetDefinition_AbstractSkeletonSetCollection::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	if (OpenArgs.OpenMethod == EAssetOpenMethod::Edit)
	{
		TArray<UObject*> Assets = OpenArgs.LoadObjects<UObject>();
		MakeShared<UE::Anim::SkelTemplates::FSetCollectionEditorToolkit>()->InitEditor(Assets);
	}

	return EAssetCommandResult::Handled;
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_AbstractSkeletonSetCollection::GetAssetCategories() const
{
	static const auto Categories = { FAssetCategoryPath(EAssetCategoryPaths::Animation, LOCTEXT("UAFSubMenu", "Animation Framework")) };
	return Categories;
}

#undef LOCTEXT_NAMESPACE
