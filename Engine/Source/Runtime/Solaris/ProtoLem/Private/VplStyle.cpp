// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VplStyle.h"
#include "HAL/IConsoleManager.h"
#include "Styling/SlateStyleRegistry.h"

#define IMG_RESOURCE(RelativePath) (StyleSet->RootToContentDir(TEXT(RelativePath), TEXT(".png")))
#define ADD_RESOURCE(ResourceName) (StyleSet->Set(#ResourceName, VplStyleSet->ResourceName))
#define SVG_RESOURCE( RelativePath, ... ) ( StyleSet->RootToContentDir( RelativePath, TEXT(".svg") ), __VA_ARGS__ )

// TODO: (YiLiangSiew) This should probably just be a style default and allow for explicit font choices in the future.
// But for now, this allows for minimal customization.
static FAutoConsoleVariable CVarUseMonospaceTypeface(TEXT("VVUseMonospaceTypeface"), false, TEXT("Toggles between usage of a monospace typeface in Visual Verse."), EConsoleVariableFlags::ECVF_ReadOnly|EConsoleVariableFlags::ECVF_SetByCommandline);

TUniquePtr<FVplStyle> FVplStyle::VplStyleSet;
TSharedPtr< FSlateStyleSet > FVplStyle::StyleSet;
TSharedPtr<FStandaloneCompositeFont> FVplStyle::VplFont;
TSharedPtr< class ISlateStyle > FVplStyle::Get() { return StyleSet; }

FName FVplStyle::GetStyleSetName()
{
	static const FName VplStyleName(TEXT("ProtoLem"));
	return VplStyleName;
}

void FVplStyle::Initialize()
{
	const FVector2f Icon8x8(8.f, 8.f);
	const FVector2f Icon16x16(16.f, 16.f);
	const FVector2f Icon32x32(32.f, 32.f);

	// Only register once
	if (StyleSet.IsValid())
	{
		return;
	}

	VplStyleSet = MakeUnique<FVplStyle>();
	StyleSet = MakeShareable(new FSlateStyleSet(FVplStyle::GetStyleSetName()));
	StyleSet->SetContentRoot(FPaths::EngineDir() / TEXT("Restricted/NotForLicensees/Source/Editor/SolarisEditor/ProtoLemEditor/Content/VisualVerse"));
	StyleSet->SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

	{
		VplFont = MakeShared<FStandaloneCompositeFont>();
		VplFont->DefaultTypeface.AppendFont("Monospace", StyleSet->RootToCoreContentDir(TEXT("Fonts/DroidSansMono"), TEXT(".ttf")), EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
		VplFont->DefaultTypeface.AppendFont("Bold", StyleSet->RootToCoreContentDir(TEXT("Fonts/Roboto-Bold"), TEXT(".ttf")), EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
		VplFont->DefaultTypeface.AppendFont("Regular", StyleSet->RootToCoreContentDir(TEXT("Fonts/Roboto-Regular"), TEXT(".ttf")), EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
		if (CVarUseMonospaceTypeface->GetBool() == true)
		{
			VplStyleSet->CodeFont = FSlateFontInfo(VplFont, 10, "Monospace");
			VplStyleSet->CodeFontBold = FSlateFontInfo(VplFont, 10, "Monospace");
			VplStyleSet->CodeFontBold_Small = FSlateFontInfo(VplFont, 8, "Monospace");
			VplStyleSet->CodeFontLarge = FSlateFontInfo(VplFont, 20, "Monospace");
		}
		else
		{
			VplStyleSet->CodeFont = FSlateFontInfo(VplFont, 12, "Regular");
			VplStyleSet->CodeFontBold = FSlateFontInfo(VplFont, 12, "Bold");
			VplStyleSet->CodeFontBold_Small = FSlateFontInfo(VplFont, 10, "Bold");
			VplStyleSet->CodeFontLarge = FSlateFontInfo(VplFont, 20, "Bold");
		}
		VplStyleSet->MonospaceCodeFont = FSlateFontInfo(VplFont, 10, "Monospace");

		VplStyleSet->BoldTextBlock = FTextBlockStyle()
			.SetFont(VplStyleSet->CodeFontBold)
			.SetColorAndOpacity(FSlateColor::UseForeground())
			.SetShadowOffset(FVector2f::ZeroVector)
			.SetShadowColorAndOpacity(FLinearColor::Black)
			.SetHighlightColor(FLinearColor(0.02f, 0.3f, 0.0f));
		VplStyleSet->BoldTextBlock_Small = FTextBlockStyle()
			.SetFont(VplStyleSet->CodeFontBold_Small)
			.SetColorAndOpacity(FSlateColor::UseForeground())
			.SetShadowOffset(FVector2f::ZeroVector)
			.SetShadowColorAndOpacity(FLinearColor::Black)
			.SetHighlightColor(FLinearColor(0.02f, 0.3f, 0.0f));
	}

	{
		VplStyleSet->SolidWhite = new FSlateImageBrush(IMG_RESOURCE("SolidWhite"), Icon8x8);
		ADD_RESOURCE(SolidWhite);
	}

	{
		VplStyleSet->Blank = new FSlateImageBrush(IMG_RESOURCE("Blank"), Icon8x8);
		ADD_RESOURCE(Blank);
	}

	{
		VplStyleSet->ActionBox = new FSlateBoxBrush(IMG_RESOURCE("RoundedBoxBorder"), Icon8x8, FMargin(.45f));
		ADD_RESOURCE(ActionBox);
		VplStyleSet->Arrow_U = new FSlateImageBrush(IMG_RESOURCE("Arrow_U"), Icon8x8);
		ADD_RESOURCE(Arrow_U);
		VplStyleSet->Arrow_D = new FSlateImageBrush(IMG_RESOURCE("Arrow_D"), Icon8x8);
		ADD_RESOURCE(Arrow_D);
		VplStyleSet->Arrow_L = new FSlateImageBrush(IMG_RESOURCE("Arrow_L"), Icon8x8);
		ADD_RESOURCE(Arrow_L);
		VplStyleSet->Arrow_R = new FSlateImageBrush(IMG_RESOURCE("Arrow_R"), Icon8x8);
		ADD_RESOURCE(Arrow_R);
		VplStyleSet->SmallDot = new FSlateImageBrush(IMG_RESOURCE("SmallDot"), Icon8x8);
		ADD_RESOURCE(SmallDot);
	}

	{
		VplStyleSet->KeyBackground = new FSlateBoxBrush(IMG_RESOURCE("ActionMenuButtonBG"), Icon16x16, FMargin(0.45f));
		ADD_RESOURCE(KeyBackground);
	}

	{
		VplStyleSet->CodeBlock_Background_T = new FSlateBoxBrush(IMG_RESOURCE("CodeBlock_Outline"), Icon32x32, FMargin(0.25f));
		ADD_RESOURCE(CodeBlock_Background_T);
		VplStyleSet->CodeBlock_Background = new FSlateBoxBrush(IMG_RESOURCE("CodeBlock_Glow"), Icon32x32, FMargin(0.25f));
		ADD_RESOURCE(CodeBlock_Background);
		VplStyleSet->CodeBlock_Background_B = new FSlateBoxBrush(IMG_RESOURCE("CodeBlock_Background"), Icon32x32, FMargin(0.25f));
		ADD_RESOURCE(CodeBlock_Background_B);
	}

	{
		VplStyleSet->class_icon = new FSlateImageBrush(IMG_RESOURCE("TypeClass"), Icon16x16);
		ADD_RESOURCE(class_icon);
		VplStyleSet->enum_icon = new FSlateImageBrush(IMG_RESOURCE("TypeEnum"), Icon16x16);
		ADD_RESOURCE(enum_icon);
		VplStyleSet->enum_icon_list = new FSlateImageBrush(IMG_RESOURCE("TypeEnumerator"), Icon16x16);
		ADD_RESOURCE(enum_icon_list);
		VplStyleSet->fn_icon = new FSlateImageBrush(IMG_RESOURCE("TypeFunction"), Icon16x16);
		ADD_RESOURCE(fn_icon);
		VplStyleSet->module_icon = new FSlateImageBrush(IMG_RESOURCE("TypeModule"), Icon16x16);
		ADD_RESOURCE(module_icon);
		VplStyleSet->pkg_icon = new FSlateImageBrush(IMG_RESOURCE("TypePackage"), Icon16x16);
		ADD_RESOURCE(pkg_icon);
		VplStyleSet->var = new FSlateImageBrush(IMG_RESOURCE("TypeVariable"), Icon16x16);
		ADD_RESOURCE(var);
		VplStyleSet->val = new FSlateImageBrush(IMG_RESOURCE("TypeValue"), Icon16x16);
		ADD_RESOURCE(val);
		VplStyleSet->png_AlertSolid_ErrorAndWarningSymbol = new FSlateImageBrush(IMG_RESOURCE("AlertSolid"), Icon16x16);
		ADD_RESOURCE(png_AlertSolid_ErrorAndWarningSymbol);
		VplStyleSet->png_AlertOutline_ErrorAndWarningSymbol = new FSlateImageBrush(IMG_RESOURCE("AlertOutline"), Icon16x16);
		ADD_RESOURCE(png_AlertSolid_ErrorAndWarningSymbol);
		VplStyleSet->CheckOutIcon = new FSlateImageBrush(IMG_RESOURCE("CheckOut"), Icon32x32);
		ADD_RESOURCE(CheckOutIcon);
		VplStyleSet->LockIcon = new FSlateImageBrush(IMG_RESOURCE("Lock"), Icon32x32);
		ADD_RESOURCE(LockIcon);
		VplStyleSet->ClosedFolderIcon = new FSlateImageBrush(IMG_RESOURCE("ClosedFolder"), Icon16x16);
		ADD_RESOURCE(ClosedFolderIcon);
		VplStyleSet->FileIcon = new FSlateImageBrush(IMG_RESOURCE("TypeEnumerator"), Icon16x16);
		ADD_RESOURCE(FileIcon);
	}

	{
		VplStyleSet->CodeBlock_Background_Solid_L_T = new FSlateBoxBrush(IMG_RESOURCE("SquareBox_Solid_L_T"), Icon32x32, FMargin(0.25f));
		ADD_RESOURCE(CodeBlock_Background_Solid_L_T);
		VplStyleSet->CodeBlock_Background_Solid_L = new FSlateBoxBrush(IMG_RESOURCE("SquareBox_Solid_L"), Icon32x32, FMargin(0.25f));
		ADD_RESOURCE(CodeBlock_Background_Solid_L);
		VplStyleSet->CodeBlock_Background_Solid_L_B = new FSlateBoxBrush(IMG_RESOURCE("SquareBox_Solid_L_B"), Icon32x32, FMargin(0.25f));
		ADD_RESOURCE(CodeBlock_Background_Solid_L_B);
	}

	{
		VplStyleSet->CodeBlock_Dotted_Background_LR_T = new FSlateBoxBrush(IMG_RESOURCE("DottedSquareBox_LR_T"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_LR_T);
		VplStyleSet->CodeBlock_Dotted_Background_LR = new FSlateBoxBrush(IMG_RESOURCE("SquareBox_T"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_LR);
		VplStyleSet->CodeBlock_Dotted_Background_LR_B = new FSlateBoxBrush(IMG_RESOURCE("DottedSquareBox_LR_B"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_LR_B);
	}

	{
		VplStyleSet->CodeBlock_Dotted_Background_R_T = new FSlateBoxBrush(IMG_RESOURCE("DottedSquareBox_R_T"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_R_T);
		VplStyleSet->CodeBlock_Dotted_Background_R = new FSlateBoxBrush(IMG_RESOURCE("DottedSquareBox_R"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_R);
		VplStyleSet->CodeBlock_Dotted_Background_R_B = new FSlateBoxBrush(IMG_RESOURCE("DottedSquareBox_R_B"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_R_B);
	}

	{
		VplStyleSet->CodeBlock_Dotted_Background_L_T = new FSlateBoxBrush(IMG_RESOURCE("DottedSquareBox_L_T"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_L_T);
		VplStyleSet->CodeBlock_Dotted_Background_L = new FSlateBoxBrush(IMG_RESOURCE("DottedSquareBox_L"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_L);
		VplStyleSet->CodeBlock_Dotted_Background_L_B = new FSlateBoxBrush(IMG_RESOURCE("DottedSquareBox_L_B"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_L_B);
	}

	{
		VplStyleSet->CodeBlock_Dotted_Background_LR_E_T = new FSlateBoxBrush(IMG_RESOURCE("DottedSquareBox_LR_E_T"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_LR_E_T);
		VplStyleSet->CodeBlock_Dotted_Background_LR_E = new FSlateBoxBrush(IMG_RESOURCE("DottedSquareBox_LR_E"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_LR_E);
		VplStyleSet->CodeBlock_Dotted_Background_LR_E_B = new FSlateBoxBrush(IMG_RESOURCE("DottedSquareBox_LR_E_B"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_LR_E_B);
	}

	{
		VplStyleSet->CodeBlock_Dotted_Background_R_E_T = new FSlateBoxBrush(IMG_RESOURCE("DottedSquareBox_R_E_T"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_R_E_T);
		VplStyleSet->CodeBlock_Dotted_Background_R_E = new FSlateBoxBrush(IMG_RESOURCE("DottedSquareBox_R_E"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_R_E);
		VplStyleSet->CodeBlock_Dotted_Background_R_E_B = new FSlateBoxBrush(IMG_RESOURCE("DottedSquareBox_R_E_B"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_R_E_B);
	}

	{
		VplStyleSet->CodeBlock_Background_Rounded_T = new FSlateBoxBrush(IMG_RESOURCE("RoundedTile_Outline"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Background_Rounded_T);
		VplStyleSet->CodeBlock_Background_Rounded = new FSlateBoxBrush(IMG_RESOURCE("RoundedTile_Glow"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Background_Rounded);
		//VplStyleSet->CodeBlock_Background_Rounded_B = new FSlateVectorBoxBrush(SVG_RESOURCE("round"), Icon32x32, FMargin(.10f));
		VplStyleSet->CodeBlock_Background_Rounded_B = new FSlateBoxBrush(IMG_RESOURCE("RoundedTile_Background"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Background_Rounded_B);
	}

	{
		VplStyleSet->CodeBlock_Dotted_Background_Rounded_R_T = new FSlateBoxBrush(IMG_RESOURCE("DottedCircleBox_R_T"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_Rounded_R_T);
		VplStyleSet->CodeBlock_Dotted_Background_Rounded_R = new FSlateBoxBrush(IMG_RESOURCE("DottedCircleBox_R"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_Rounded_R);
		VplStyleSet->CodeBlock_Dotted_Background_Rounded_R_B = new FSlateBoxBrush(IMG_RESOURCE("DottedCircleBox_R_B"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_Rounded_R_B);
	}

	{
		VplStyleSet->CodeBlock_Dotted_Background_Rounded_L_T = new FSlateBoxBrush(IMG_RESOURCE("DottedCircleBox_L_T"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_Rounded_L_T);
		VplStyleSet->CodeBlock_Dotted_Background_Rounded_L = new FSlateBoxBrush(IMG_RESOURCE("DottedCircleBox_L"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_Rounded_L);
		VplStyleSet->CodeBlock_Dotted_Background_Rounded_L_B = new FSlateBoxBrush(IMG_RESOURCE("DottedCircleBox_L_B"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_Rounded_L_B);
	}

	{
		VplStyleSet->CodeBlock_Dotted_Background_Rounded_LR_T = new FSlateBoxBrush(IMG_RESOURCE("DottedCircleBox_LR_T"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_Rounded_LR_T);
		VplStyleSet->CodeBlock_Dotted_Background_Rounded_LR = new FSlateBoxBrush(IMG_RESOURCE("DottedCircleBox_LR"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_Rounded_LR);
		VplStyleSet->CodeBlock_Dotted_Background_Rounded_LR_B = new FSlateBoxBrush(IMG_RESOURCE("DottedCircleBox_LR_B"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_Rounded_LR_B);
	}

	{
		VplStyleSet->CodeBlock_Dotted_Background_Rounded_R_E_T = new FSlateBoxBrush(IMG_RESOURCE("DottedCircleBox_R_E_T"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_Rounded_R_E_T);
		VplStyleSet->CodeBlock_Dotted_Background_Rounded_R_E = new FSlateBoxBrush(IMG_RESOURCE("DottedCircleBox_R_E"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_Rounded_R_E);
		VplStyleSet->CodeBlock_Dotted_Background_Rounded_R_E_B = new FSlateBoxBrush(IMG_RESOURCE("DottedCircleBox_R_E_B"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_Rounded_R_E_B);
	}

	{
		VplStyleSet->CodeBlock_Dotted_Background_Rounded_LR_E = new FSlateBoxBrush(IMG_RESOURCE("DottedCircleBox_LR_E"), Icon32x32, FMargin(0.50f));
		ADD_RESOURCE(CodeBlock_Dotted_Background_Rounded_LR_E);
	}

	{
		VplStyleSet->PrePost_RoundedBox_T = new FSlateBoxBrush(IMG_RESOURCE("PrePost_RoundedBox_T"), Icon16x16, FMargin(0.25f));
		ADD_RESOURCE(PrePost_RoundedBox_T);
		VplStyleSet->PrePost_RoundedBox = new FSlateBoxBrush(IMG_RESOURCE("PrePost_RoundedBox"), Icon16x16, FMargin(0.25f));
		ADD_RESOURCE(PrePost_RoundedBox);
		VplStyleSet->PrePost_RoundedBox_B = new FSlateBoxBrush(IMG_RESOURCE("PrePost_RoundedBox_B"), Icon16x16, FMargin(0.25f));
		ADD_RESOURCE(PrePost_RoundedBox_B);
	}

	{
		VplStyleSet->PlaceholderTile_Border = new FSlateBorderBrush(IMG_RESOURCE("RoundedTileFaded"), FMargin(0.25f));
		ADD_RESOURCE(PlaceholderTile_Border);
	}

	{
		VplStyleSet->CodeBlock_BorderGlow = new FSlateBoxBrush(IMG_RESOURCE("BoxEdgeHighlight"), Icon16x16, FMargin(0.45f));
		ADD_RESOURCE(CodeBlock_BorderGlow);
		VplStyleSet->CodeBlock_BorderGlow_Inflate = 3.0f;
	}

	{
		VplStyleSet->Underline = new FSlateBoxBrush(IMG_RESOURCE("Underline"), Icon8x8, FMargin(0.45f));
		ADD_RESOURCE(Underline);
	}

	{
		VplStyleSet->Tile_Highlight = new FSlateBoxBrush(IMG_RESOURCE("Tile_Highlight"), Icon32x32, FMargin(7.0f/16));
		ADD_RESOURCE(Tile_Highlight);
		VplStyleSet->TileHighlight_Inflate = 8.0f;
	}

	//For when we update the selection bar
	FMargin SelectionBarMargin(.125f, .125f, 0.0f, .125f);
	{
		VplStyleSet->ulang_selectionbar_0 = new FSlateBoxBrush(IMG_RESOURCE("SelectionBar0"), Icon32x32, SelectionBarMargin);
		ADD_RESOURCE(ulang_selectionbar_0);
	}

	{
		VplStyleSet->ulang_selectionbar_1 = new FSlateBoxBrush(IMG_RESOURCE("SelectionBar1"), Icon32x32, SelectionBarMargin);
		ADD_RESOURCE(ulang_selectionbar_1);
	}

	{
		VplStyleSet->ulang_selectionbar_2 = new FSlateBoxBrush(IMG_RESOURCE("SelectionBar2"), Icon32x32, SelectionBarMargin);
		ADD_RESOURCE(ulang_selectionbar_2);
	}

	{
		VplStyleSet->CodeBlock_Background_Return_T = new FSlateBoxBrush(IMG_RESOURCE("ArrowBox_T"), Icon32x32, FMargin(7.0f / 16));
		ADD_RESOURCE(CodeBlock_Background_Return_T);
		VplStyleSet->CodeBlock_Background_Return = new FSlateBoxBrush(IMG_RESOURCE("ArrowBox"), Icon32x32, FMargin(7.0f / 16));
		ADD_RESOURCE(CodeBlock_Background_Return);
		VplStyleSet->CodeBlock_Background_Return_B = new FSlateBoxBrush(IMG_RESOURCE("ArrowBox_B"), Icon32x32, FMargin(7.0f / 16));
		ADD_RESOURCE(CodeBlock_Background_Return_B);
	}

	{
		VplStyleSet->CodeBlock_Background_Array_T = new FSlateBoxBrush(IMG_RESOURCE("SquigglyBox_T"), Icon32x32, FMargin(7.0f / 16));
		ADD_RESOURCE(CodeBlock_Background_Array_T);
		VplStyleSet->CodeBlock_Background_Array = new FSlateBoxBrush(IMG_RESOURCE("SquigglyBox"), Icon32x32, FMargin(7.0f / 16));
		ADD_RESOURCE(CodeBlock_Background_Array);
		VplStyleSet->CodeBlock_Background_Array_B = new FSlateBoxBrush(IMG_RESOURCE("SquigglyBox_B"), Icon32x32, FMargin(7.0f / 16));
		ADD_RESOURCE(CodeBlock_Background_Array_B);
	}

	{
		VplStyleSet->CodeBlock_Background_ScopedConditional_T = new FSlateBoxBrush(IMG_RESOURCE("CalloutOutline"), Icon32x32, FMargin(7.0f / 16));
		ADD_RESOURCE(CodeBlock_Background_ScopedConditional_T);
		VplStyleSet->CodeBlock_Background_ScopedConditional = new FSlateBoxBrush(IMG_RESOURCE("CalloutGlow"), Icon32x32, FMargin(7.0f / 16));
		ADD_RESOURCE(CodeBlock_Background_ScopedConditional);
		VplStyleSet->CodeBlock_Background_ScopedConditional_B = new FSlateBoxBrush(IMG_RESOURCE("CalloutBackground"), Icon32x32, FMargin(7.0f / 16));
		ADD_RESOURCE(CodeBlock_Background_ScopedConditional_B);
	}

	{
		VplStyleSet->CodeBlock_Background_Attribute_T = new FSlateBoxBrush(IMG_RESOURCE("DiamondBox_T"), Icon32x32, FMargin(7.0f / 16));
		ADD_RESOURCE(CodeBlock_Background_Attribute_T);
		VplStyleSet->CodeBlock_Background_Attribute = new FSlateBoxBrush(IMG_RESOURCE("DiamondBox"), Icon32x32, FMargin(7.0f / 16));
		ADD_RESOURCE(CodeBlock_Background_Attribute);
		VplStyleSet->CodeBlock_Background_Attribute_B = new FSlateBoxBrush(IMG_RESOURCE("DiamondBox_B"), Icon32x32, FMargin(7.0f / 16));
		ADD_RESOURCE(CodeBlock_Background_Attribute_B);
	}

	{
		VplStyleSet->PlaceholderTile_Border_Rounded = new FSlateBoxBrush(IMG_RESOURCE("RoundedBoxBorder"), Icon32x32, FMargin(7.0f / 16));
		ADD_RESOURCE(PlaceholderTile_Border_Rounded);
	}

	{
		VplStyleSet->CodeTile_RoundedDivider = new FSlateBoxBrush(IMG_RESOURCE("Blank"), Icon32x32, FMargin(7.0f / 16));
		ADD_RESOURCE(CodeTile_RoundedDivider);
	}

	{
		VplStyleSet->CodeBlock_Background_Program = new FSlateBoxBrush(IMG_RESOURCE("Blank"), Icon32x32, FMargin(7.0f / 16));
		ADD_RESOURCE(CodeBlock_Background_Program);
	}

	{
		VplStyleSet->TypeIdentifierSymbol = new FSlateBoxBrush(IMG_RESOURCE("AssignmentOperatorSymbolColonOnly"), Icon16x16, FMargin(7.0f / 16));
		ADD_RESOURCE(TypeIdentifierSymbol);
	}

	{
		VplStyleSet->PointerSymbol = new FSlateBoxBrush(IMG_RESOURCE("Pointer"), Icon16x16, FMargin(7.0f / 16));
		ADD_RESOURCE(PointerSymbol);
	}

	{
		VplStyleSet->OptionalSymbol = new FSlateBoxBrush(IMG_RESOURCE("Optional"), Icon16x16, FMargin(7.0f / 16));
		ADD_RESOURCE(OptionalSymbol);
	}
	
	{
		VplStyleSet->InsertElementSymbol = new FSlateBoxBrush(IMG_RESOURCE("InsertElementSymbol"), Icon16x16, FMargin(7.0f / 16));
		ADD_RESOURCE(InsertElementSymbol);
	}

	{
		VplStyleSet->MemberAccessDot = new FSlateBoxBrush(IMG_RESOURCE("BigDot"), Icon16x16, FMargin(0.0f));
		ADD_RESOURCE(MemberAccessDot);
	}

	static const FVector2f PinImageSize(43.0f, 56.0f);

	{
		VplStyleSet->Pin = new FSlateImageBrush(IMG_RESOURCE("Pin"), PinImageSize);
		ADD_RESOURCE(Pin);
	}

	{
		VplStyleSet->Pin_Glow = new FSlateImageBrush(IMG_RESOURCE("PinGlow"), PinImageSize);
		ADD_RESOURCE(Pin_Glow);
	}

	{
		VplStyleSet->Pin_Highlight = new FSlateImageBrush(IMG_RESOURCE("PinHighlight"), PinImageSize);
		ADD_RESOURCE(Pin_Highlight);
	}

	{
		VplStyleSet->Pin_Shadow = new FSlateImageBrush(IMG_RESOURCE("PinShadow"), PinImageSize);
		ADD_RESOURCE(Pin_Shadow);
	}

	{
		VplStyleSet->Ping = new FSlateImageBrush(IMG_RESOURCE("Ping"), FVector2f(128.0f, 128.0f));
		ADD_RESOURCE(Ping);
	}

	FSlateStyleRegistry::RegisterSlateStyle(*StyleSet.Get());
};

#undef IMG_RESOURCE

void FVplStyle::Shutdown()
{
	VplStyleSet.Reset();
	if (StyleSet.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*StyleSet.Get());
		ensure(StyleSet.IsUnique());
		StyleSet.Reset();
	}
}

const FVplStyle& VplStyle()
{
	return *static_cast<FVplStyle*>(FVplStyle::VplStyleSet.Get());
}
