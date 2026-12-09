// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Widgets/SCompoundWidget.h"

namespace verse
{
	class component;
}

/** A details panel row for asset components to provide thumbnail and navigation */
class SVerseAssetComponentDetailsRow : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_OneParam(FOnNewAssetComponentTypeSelected, const TSubclassOf<verse::component> /* NewAssetComponentType */)
	
	SLATE_BEGIN_ARGS(SVerseAssetComponentDetailsRow) {}
		SLATE_ATTRIBUTE(TWeakObjectPtr<UClass>, AssetComponentBaseClass)
		SLATE_EVENT(FOnNewAssetComponentTypeSelected, OnNewAssetComponentTypeSelected)
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs);
private:
	// TSlateAttribute<TWeakObjectPtr<UClass>>
};