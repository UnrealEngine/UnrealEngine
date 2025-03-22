// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ScopedTransaction.h"
#include "Templates/UniquePtr.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"
#include "Widgets/Images/SImage.h"

namespace UE::Sequencer::NavigationTool
{

class FNavigationToolRevisionControlColumn;
class INavigationToolView;
class SNavigationToolTreeRow;
enum class EItemRevisionControlState;

class SNavigationToolRevisionControl : public SImage
{
public:
	SLATE_BEGIN_ARGS(SNavigationToolRevisionControl) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs
		, const TSharedRef<FNavigationToolRevisionControlColumn>& InColumn
		, const FNavigationToolItemPtr& InItem
		, const TSharedRef<INavigationToolView>& InView
		, const TSharedRef<SNavigationToolTreeRow>& InRowWidget);

private:
	virtual FSlateColor GetForegroundColor() const override;
	
	virtual const FSlateBrush* GetBrush() const;
	virtual FText GetToolTipText() const;
	
	virtual void OnSetIsRevisionControlled(const FNavigationToolItemPtr& InItem, const bool bInIsRevisionControlled);

	EItemRevisionControlState GetRevisionControlState() const;
	void SetIsRevisionControlled(const bool bInRevisionControlled);

	TWeakPtr<FNavigationToolRevisionControlColumn> WeakColumn;

	FNavigationToolItemWeakPtr WeakItem;

	TWeakPtr<INavigationToolView> WeakView;

	TWeakPtr<SNavigationToolTreeRow> WeakRowWidget;
};

}
