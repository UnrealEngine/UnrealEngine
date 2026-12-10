// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Layout/Margin.h"
#include "Input/Reply.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class ITableRow;
class SButton;
class STableViewBase;
struct FSlateBrush;

/**
 * About screen contents widget                   
 */
class SAboutScreen : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS( SAboutScreen )
		{}
	SLATE_END_ARGS()

	/**
	 * Constructs the about screen widgets                   
	 */
	UNREALED_API void Construct(const FArguments& InArgs);

	/**
	 * Height the "Base:" line adds to the screen, to add to the window's client height.
	 * 0 when the line is hidden (no BaseEngineVersion, or it matches this build's changelist and branch) or Slate is not initialized.
	 */
	UNREALED_API static float GetBaseVersionLineHeight();

private:

	struct FLineDefinition
	{
	public:
		FText Text;
		int32 FontSize;
		FLinearColor TextColor;
		FMargin Margin;

		FLineDefinition( const FText& InText )
			: Text( InText )
			, FontSize( 9 )
			, TextColor( FLinearColor(0.5f, 0.5f, 0.5f) )
			, Margin( FMargin(6.f, 0.f, 0.f, 0.f) )
		{

		}

		FLineDefinition( const FText& InText, int32 InFontSize, const FLinearColor& InTextColor, const FMargin& InMargin )
			: Text( InText )
			, FontSize( InFontSize )
			, TextColor( InTextColor )
			, Margin( InMargin )
		{

		}
	};

	TArray< TSharedRef< FLineDefinition > > AboutLines;
	TSharedPtr<SButton> UEButton;
	TSharedPtr<SButton> EpicGamesButton;

	/** 
	 * Makes the widget for the checkbox items in the list view 
	 */
	TSharedRef<ITableRow> MakeAboutTextItemWidget(TSharedRef<FLineDefinition> Item, const TSharedRef<STableViewBase>& OwnerTable);

	FReply OnUEButtonClicked();
	FReply OnEpicGamesButtonClicked();
	FReply OnClose();
};

