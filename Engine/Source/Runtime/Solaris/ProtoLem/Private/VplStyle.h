// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateTypes.h"

class FVplStyle
{
public:

	static void Initialize();
	static void Shutdown();

	static TSharedPtr< class ISlateStyle > Get();

	static FName GetStyleSetName();

public:

	friend const FVplStyle& VplStyle();
	FSlateFontInfo  CodeFont;
	FSlateFontInfo  CodeFontBold;
	FSlateFontInfo  CodeFontBold_Small;
	FSlateFontInfo  CodeFontLarge;
	FSlateFontInfo  MonospaceCodeFont;

	FTextBlockStyle BoldTextBlock;
	FTextBlockStyle BoldTextBlock_Small;

	FSlateImageBrush* SolidWhite;
	FSlateImageBrush* Blank;

	// IDE
	FSlateImageBrush* class_icon;
	FSlateImageBrush* enum_icon;
	FSlateImageBrush* enum_icon_list;
	FSlateImageBrush* fn_icon;
	FSlateImageBrush* module_icon;
	FSlateImageBrush* pkg_icon;
	FSlateImageBrush* val;
	FSlateImageBrush* var;
	FSlateImageBrush* png_AlertSolid_ErrorAndWarningSymbol;
	FSlateImageBrush* png_AlertOutline_ErrorAndWarningSymbol;
	FSlateImageBrush* CheckOutIcon;
	FSlateImageBrush* LockIcon;
	FSlateImageBrush* ClosedFolderIcon;
	FSlateImageBrush* FileIcon;

	// action menu
	FSlateBrush* ActionBox;
	FSlateImageBrush* Arrow_L;
	FSlateImageBrush* Arrow_R;
	FSlateImageBrush* Arrow_U;
	FSlateImageBrush* Arrow_D;
	FSlateImageBrush* SmallDot;
	FSlateBrush* KeyBackground;

	// basic tiles 
	FSlateBrush* CodeBlock_Background;
	FSlateBrush* CodeBlock_Background_T;
	FSlateBrush* CodeBlock_Background_B;
	FSlateBrush* CodeBlock_Background_Solid_L;
	FSlateBrush* CodeBlock_Background_Solid_L_T;
	FSlateBrush* CodeBlock_Background_Solid_L_B;
	FSlateBrush* CodeBlock_Dotted_Background_LR;
	FSlateBrush* CodeBlock_Dotted_Background_LR_T;
	FSlateBrush* CodeBlock_Dotted_Background_LR_B;
	FSlateBrush* CodeBlock_Dotted_Background_R;
	FSlateBrush* CodeBlock_Dotted_Background_R_T;
	FSlateBrush* CodeBlock_Dotted_Background_R_B;
	FSlateBrush* CodeBlock_Dotted_Background_L;
	FSlateBrush* CodeBlock_Dotted_Background_L_T;
	FSlateBrush* CodeBlock_Dotted_Background_L_B;
	FSlateBrush* CodeBlock_Dotted_Background_LR_E;
	FSlateBrush* CodeBlock_Dotted_Background_LR_E_T;
	FSlateBrush* CodeBlock_Dotted_Background_LR_E_B;
	FSlateBrush* CodeBlock_Dotted_Background_R_E;
	FSlateBrush* CodeBlock_Dotted_Background_R_E_T;
	FSlateBrush* CodeBlock_Dotted_Background_R_E_B;

	FSlateBrush* CodeBlock_Background_Rounded;
	FSlateBrush* CodeBlock_Background_Rounded_T;
	FSlateBrush* CodeBlock_Background_Rounded_B;
	FSlateBrush* CodeBlock_Dotted_Background_Rounded_R;
	FSlateBrush* CodeBlock_Dotted_Background_Rounded_R_T;
	FSlateBrush* CodeBlock_Dotted_Background_Rounded_R_B;
	FSlateBrush* CodeBlock_Dotted_Background_Rounded_L;
	FSlateBrush* CodeBlock_Dotted_Background_Rounded_L_T;
	FSlateBrush* CodeBlock_Dotted_Background_Rounded_L_B;
	FSlateBrush* CodeBlock_Dotted_Background_Rounded_LR;
	FSlateBrush* CodeBlock_Dotted_Background_Rounded_LR_T;
	FSlateBrush* CodeBlock_Dotted_Background_Rounded_LR_B;
	FSlateBrush* CodeBlock_Dotted_Background_Rounded_R_E;
	FSlateBrush* CodeBlock_Dotted_Background_Rounded_R_E_T;
	FSlateBrush* CodeBlock_Dotted_Background_Rounded_R_E_B;
	FSlateBrush* CodeBlock_Dotted_Background_Rounded_LR_E;

	FSlateBrush* PrePost_RoundedBox;
	FSlateBrush* PrePost_RoundedBox_T;
	FSlateBrush* PrePost_RoundedBox_B;

	// attribute tiles
	FSlateBrush* CodeBlock_Background_Attribute;
	FSlateBrush* CodeBlock_Background_Attribute_T;
	FSlateBrush* CodeBlock_Background_Attribute_B;

	// tile effects 
	FSlateBrush* CodeBlock_Border;
	FSlateBrush* PlaceholderTile_Border;
	FSlateBrush* CodeBlock_BorderGlow;
	FSlateBrush* Underline;
	FSlateBrush* Tile_Highlight;
	float CodeBlock_BorderGlow_Inflate;
	float TileHighlight_Inflate;

	// selection bar
	FSlateBrush* ulang_selectionbar_0;
	FSlateBrush* ulang_selectionbar_1;
	FSlateBrush* ulang_selectionbar_2;

	// ast specific tiles
	FSlateBrush* CodeBlock_Background_Return;
	FSlateBrush* CodeBlock_Background_Return_T;
	FSlateBrush* CodeBlock_Background_Return_B;
	FSlateBrush* CodeBlock_Background_Array;
	FSlateBrush* CodeBlock_Background_Array_T;
	FSlateBrush* CodeBlock_Background_Array_B;
	FSlateBrush* CodeBlock_Background_ScopedConditional;
	FSlateBrush* CodeBlock_Background_ScopedConditional_T;
	FSlateBrush* CodeBlock_Background_ScopedConditional_B;
	FSlateBrush* CodeBlock_Background_Program;
	FSlateBrush* PlaceholderTile_Border_Rounded;
	FSlateBrush* CodeTile_RoundedDivider;

	// special tiles 
	FSlateBrush* TypeIdentifierSymbol;
	FSlateBrush* MemberAccessDot;
	FSlateBrush* OptionalSymbol;
	FSlateBrush* PointerSymbol;
	FSlateBrush* InsertElementSymbol;

	// pin 
	FVector2D PinPoint{ 22.0f, 45.0f };
	FSlateImageBrush* Pin;
	FSlateImageBrush* Pin_Glow;
	FSlateImageBrush* Pin_Highlight;
	FSlateImageBrush* Pin_Shadow;
    FSlateImageBrush* Ping;

private:
	static TSharedPtr<FStandaloneCompositeFont> VplFont;
	static TUniquePtr<FVplStyle> VplStyleSet;
	static TSharedPtr< class FSlateStyleSet > StyleSet;
};


const class FVplStyle& VplStyle();
