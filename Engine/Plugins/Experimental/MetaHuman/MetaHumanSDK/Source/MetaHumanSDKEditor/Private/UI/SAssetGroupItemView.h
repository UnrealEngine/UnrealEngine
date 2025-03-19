// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Framework/SlateDelegates.h"
#include "Widgets/SCompoundWidget.h"


class FAssetThumbnailPool;
class SButton;
class STextBlock;
class SVerticalBox;
struct FMetaHumanAssetDescription;

namespace UE::MetaHuman
{

DECLARE_DELEGATE_OneParam(FOnVerify, TSharedPtr<FMetaHumanAssetDescription>);
DECLARE_DELEGATE_OneParam(FOnPackage, TSharedPtr<FMetaHumanAssetDescription>);

// Widget to display details of an AssetGroup: name, icon, contents, verification report etc.
class SAssetGroupItemView final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAssetGroupItemView)
	{
	}
		SLATE_EVENT(FOnVerify, OnVerify)
		SLATE_EVENT(FOnPackage, OnPackage)
	SLATE_END_ARGS()

	SAssetGroupItemView();
	void Construct(const FArguments& InArgs);

	void SetItem(const TSharedPtr<FMetaHumanAssetDescription> AssetDescription);
	void EnablePackageAction() const;
	void DisablePackageAction() const;

private:
	// UI Handlers
	FReply OnVerify() const;
	FReply OnPackage() const;

	// Data
	TSharedPtr<FMetaHumanAssetDescription> CurrentAssetGroup;

	// Dynamic UI elements
	TSharedPtr<SVerticalBox> AssetThumbnailContainer;
	TSharedPtr<STextBlock> Name;
	TSharedPtr<SButton> VerifyButton;
	TSharedPtr<SButton> PackageButton;
	TSharedPtr<FAssetThumbnailPool> ThumbnailPool;

	//Callbacks
	FOnVerify OnVerifyCallback;
	FOnPackage OnPackageCallback;
};
}
