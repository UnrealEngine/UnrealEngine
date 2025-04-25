// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Experimental/BuildServerInterface.h"
#include "Experimental/ZenServerInterface.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWidget.h"

class STORAGESERVERWIDGETS_API SBuildActivity : public SCompoundWidget
{
	SLATE_BEGIN_ARGS(SBuildActivity)
		: _ZenServiceInstance(nullptr)
		, _BuildServiceInstance(nullptr)
	{ }

	SLATE_ATTRIBUTE(TSharedPtr<UE::Zen::FZenServiceInstance>, ZenServiceInstance);
	SLATE_ATTRIBUTE(TSharedPtr<UE::Zen::Build::FBuildServiceInstance>, BuildServiceInstance);

	SLATE_END_ARGS()

	struct FBuildActivityItem : public TSharedFromThis<FBuildActivityItem, ESPMode::ThreadSafe>
	{
	};

	void Construct(const FArguments& InArgs);

private:
	TSharedRef<SWidget> GetGridPanel();

	SVerticalBox::FSlot* GridSlot = nullptr;
	TAttribute<TSharedPtr<UE::Zen::FZenServiceInstance>> ZenServiceInstance;
	TAttribute<TSharedPtr<UE::Zen::Build::FBuildServiceInstance>> BuildServiceInstance;
};

typedef TSharedPtr<SBuildActivity::FBuildActivityItem, ESPMode::ThreadSafe> FBuildActivityItemPtr;