// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorSysConfigAssistantStyle.h"

#include "Brushes/SlateImageBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/SlateFontInfo.h"
#include "Math/Vector4.h"
#include "Misc/Paths.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"

FEditorSysConfigAssistantStyle::FEditorSysConfigAssistantStyle()
	: FSlateStyleSet(TEXT("EditorSysConfigAssistantStyle"))
{
	SetContentRoot( FPaths::EngineContentDir() / TEXT("Editor/Slate") );
	SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

	const FVector2f Icon14x14(14.f, 14.f);
	const FVector2f Icon16x16(16.f, 16.f);

	// Each band is rounded only on its outer corners, so the title and content read as one card.
	const float CornerRadius = 4.0f;
	Set("SysConfig.Card.TitleBackground", new FSlateRoundedBoxBrush(FStyleColors::Header, FVector4(CornerRadius, CornerRadius, 0.f, 0.f)));
	Set("SysConfig.Card.ContentBackground", new FSlateRoundedBoxBrush(FStyleColors::Panel, FVector4(0.f, 0.f, CornerRadius, CornerRadius)));

	// Size 14, not 16, so the Fix and Refresh glyphs match the visual weight of the status icon, whose SVGs leave more internal padding.
	Set("SysConfig.Icons.Fix", new IMAGE_BRUSH("Icons/GeneralTools/Fix_40x", Icon14x14));
	Set("SysConfig.Icons.Refresh", new CORE_IMAGE_BRUSH_SVG("Starship/Common/refresh", Icon14x14));
	Set("SysConfig.Icons.Pending", new CORE_IMAGE_BRUSH_SVG("Starship/Common/ellipsis-horizontal-narrow", Icon16x16));
	// The engine's Icons.InfoWithColor is tinted Foreground, so it reads as the grey ignored icon rather than as a status.
	Set("SysConfig.Icons.Info", new CORE_IMAGE_BRUSH_SVG("Starship/Common/Info", Icon16x16, FStyleColors::AccentBlue));

	FTextBlockStyle StatusTextStyle = FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText");
	StatusTextStyle.SetFont(FCoreStyle::GetDefaultFontStyle("Italic", 9));
	StatusTextStyle.SetColorAndOpacity(FStyleColors::Foreground);
	Set("SysConfig.Text.Status", StatusTextStyle);

	FTextBlockStyle DescriptionTextStyle = FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText");
	FSlateFontInfo DescriptionFont = DescriptionTextStyle.Font;
	DescriptionFont.TypefaceFontName = "Italic";
	DescriptionTextStyle.SetFont(DescriptionFont);
	DescriptionTextStyle.SetColorAndOpacity(FStyleColors::Foreground);
	Set("SysConfig.Text.Description", DescriptionTextStyle);

	// The default Hyperlink style is grey text with a white underline. Tint both blue so the ignore links read as links.
	FHyperlinkStyle LinkStyle = FAppStyle::Get().GetWidgetStyle<FHyperlinkStyle>("Hyperlink");
	FTextBlockStyle LinkText = LinkStyle.TextStyle;
	LinkText.SetColorAndOpacity(FStyleColors::AccentBlue);
	LinkStyle.SetTextStyle(LinkText);
	FButtonStyle LinkUnderline = LinkStyle.UnderlineStyle;
	FSlateBrush LinkUnderlineNormal = LinkUnderline.Normal;
	LinkUnderlineNormal.TintColor = FStyleColors::AccentBlue;
	LinkUnderline.SetNormal(LinkUnderlineNormal);
	FSlateBrush LinkUnderlineHovered = LinkUnderline.Hovered;
	LinkUnderlineHovered.TintColor = FStyleColors::AccentBlue;
	LinkUnderline.SetHovered(LinkUnderlineHovered);
	LinkStyle.SetUnderlineStyle(LinkUnderline);
	Set("SysConfig.Hyperlink", LinkStyle);

	FSlateStyleRegistry::RegisterSlateStyle(*this);
}

FEditorSysConfigAssistantStyle::~FEditorSysConfigAssistantStyle()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*this);
}
