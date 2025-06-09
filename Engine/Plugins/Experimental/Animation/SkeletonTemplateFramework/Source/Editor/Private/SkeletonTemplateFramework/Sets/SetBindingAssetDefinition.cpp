// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletonTemplateFramework/Sets/SetBindingAssetDefinition.h"

#include "SkeletonTemplateFramework/AbstractSkeletonEditor.h"
#include "SkeletonTemplateFramework/AbstractSkeletonSetBinding.h"

#define LOCTEXT_NAMESPACE "UE::Anim::SkelTemplates"

FText UAssetDefinition_AbstractSkeletonSetBinding::GetAssetDisplayName() const
{
	return LOCTEXT("SetBinding", "UAF Set Binding");
}

FLinearColor UAssetDefinition_AbstractSkeletonSetBinding::GetAssetColor() const
{
	return FLinearColor(FColor(119, 119, 21));
}

TSoftClassPtr<UObject> UAssetDefinition_AbstractSkeletonSetBinding::GetAssetClass() const
{
	return UAbstractSkeletonSetBinding::StaticClass();
}

EAssetCommandResult UAssetDefinition_AbstractSkeletonSetBinding::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	if (OpenArgs.OpenMethod == EAssetOpenMethod::Edit)
	{
		TArray<UObject*> Assets = OpenArgs.LoadObjects<UObject>();
		
		MakeShared<UE::Anim::SkelTemplates::FAbstractSkeletonEditor>()->InitEditor(Assets, OpenArgs.ToolkitHost);
	}

	return EAssetCommandResult::Handled;
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_AbstractSkeletonSetBinding::GetAssetCategories() const
{
	static const auto Categories = { FAssetCategoryPath(EAssetCategoryPaths::Animation, LOCTEXT("UAFSubMenu", "Animation Framework")) };
	return Categories;
}

#undef LOCTEXT_NAMESPACE
