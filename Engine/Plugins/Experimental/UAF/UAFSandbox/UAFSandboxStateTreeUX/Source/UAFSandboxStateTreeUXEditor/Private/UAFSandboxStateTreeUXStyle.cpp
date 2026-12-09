// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAFSandboxStateTreeUXStyle.h"

#include "Styling/SlateIconFinder.h"
#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateImageBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Layout/Geometry.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleRegistry.h"

namespace UE::UAF::StateTreeUX
{
namespace Private
{
	TUniquePtr<FStyle> StyleInstance;

	struct FColorToken
	{
		const TCHAR* Name;
		const TCHAR* Hex;
	};

	// Names match the design tokens so the two can be compared line by line
	constexpr FColorToken ColorTokens[] =
	{
		{ TEXT("Panel"), TEXT("242424") },
		{ TEXT("Column"), TEXT("1a1a1a") },
		{ TEXT("Card"), TEXT("2c2c2c") },
		{ TEXT("Input"), TEXT("151515") },
		{ TEXT("BorderCard"), TEXT("5a5a5a") },
		{ TEXT("BorderSoft"), TEXT("3d3d3d") },
		{ TEXT("Text"), TEXT("e6e6e6") },
		{ TEXT("TextDim"), TEXT("a2a2a2") },
		{ TEXT("TextFaint"), TEXT("767676") },
		{ TEXT("Group"), TEXT("d4761a") },
		{ TEXT("StateHi"), TEXT("8ad964") },
		{ TEXT("Conduit"), TEXT("ee45c8") },
		{ TEXT("ConduitHi"), TEXT("f867d6") },
		{ TEXT("ConduitText"), TEXT("ffffff") },
		{ TEXT("RootText"), TEXT("f3f3f3") },
		{ TEXT("Override"), TEXT("39c1e0") },
		{ TEXT("Unresolved"), TEXT("29251f") },
		{ TEXT("TypeFloat"), TEXT("8fd14f") },
		{ TEXT("TypeBool"), TEXT("e2453c") },
		{ TEXT("TypeInt"), TEXT("4fd6c0") },
		{ TEXT("TypeVector"), TEXT("e8c33b") },
		{ TEXT("TypeEnum"), TEXT("3d9ae0") },
		{ TEXT("Guide"), TEXT("5a5a5a") },
		{ TEXT("AddIcon"), TEXT("cfcfcf") },
		{ TEXT("RenameField"), TEXT("101010") },
		{ TEXT("PickerHover"), TEXT("3d6ea5") },
		{ TEXT("Nested"), TEXT("3d9ae0") },
		{ TEXT("GraphTileEdge"), TEXT("5c666f") },
		{ TEXT("BarHover"), TEXT("3a3a3a") },
		{ TEXT("BarEdge"), TEXT("0e0e0e") },
		{ TEXT("PrimaryFill"), TEXT("3a3a3a") },
		{ TEXT("PrimaryEdge"), TEXT("4e4e4e") },
		{ TEXT("PrimaryHover"), TEXT("484848") },
		{ TEXT("PickerHeading"), TEXT("e8e8e8") },
		{ TEXT("RowText"), TEXT("e2e2e2") },
		{ TEXT("RowSeparator"), TEXT("363636") },
		{ TEXT("BodyRow"), TEXT("303030") },
		{ TEXT("CardInnerEdge"), TEXT("3c3c3c") },
		{ TEXT("FamilyBand"), TEXT("2b2b2b") },
		{ TEXT("NamePill"), TEXT("4c4c4c") },
		{ TEXT("NamePillEdge"), TEXT("5c5c5c") },
		{ TEXT("ParentCardEdge"), TEXT("5a5a5a") },
		{ TEXT("ParentCondLine"), TEXT("333333") },
		{ TEXT("FamilyLine"), TEXT("232323") },
		{ TEXT("FamilyLabel"), TEXT("e8e8e8") },
		{ TEXT("StripLine"), TEXT("3d3d3d") },
		{ TEXT("PeekBox"), TEXT("232323") },
		{ TEXT("BodyRowLine"), TEXT("3a3a3a") },
		{ TEXT("Spine"), TEXT("3a3a3a") },
		{ TEXT("SpineEdge"), TEXT("4d4d4d") },
		{ TEXT("CondItem"), TEXT("333333") },
		{ TEXT("CondItemEdge"), TEXT("3f3f3f") },
		{ TEXT("PBadgeRing"), TEXT("6a6a6a") },
		{ TEXT("Chevron"), TEXT("c9c9c9") },
		{ TEXT("GroupHi"), TEXT("e8952c") },
		{ TEXT("GroupBar"), TEXT("7d4511") },
		{ TEXT("State"), TEXT("6fbf4a") },
		{ TEXT("StateBar"), TEXT("456b30") },
		{ TEXT("Root"), TEXT("8a8a8a") },
		{ TEXT("RootBar"), TEXT("4a4a4a") },
		{ TEXT("RootPill"), TEXT("4a4a4a") },
		{ TEXT("RootIcon"), TEXT("d4761a") },
		{ TEXT("StatePillBody"), TEXT("343434") },
		{ TEXT("StatePillHover"), TEXT("3d3d3d") },
		{ TEXT("StatePillEdge"), TEXT("4d4d4d") },
		{ TEXT("Task"), TEXT("8fd14f") },
		{ TEXT("Cond"), TEXT("e8c33b") },
		{ TEXT("Chip"), TEXT("3a3a3a") },
		{ TEXT("ChipText"), TEXT("dcdcdc") },
		{ TEXT("SelectRing"), TEXT("7fc0ff") },
		{ TEXT("SelectSeparator"), TEXT("10202e") },
		{ TEXT("SelectFill"), TEXT("3d6088") },
		{ TEXT("Focus"), TEXT("ff9f2e") },
		{ TEXT("Drop"), TEXT("2fb8cc") },
		{ TEXT("DropRefuse"), TEXT("c4433a") },
		{ TEXT("TickTrue"), TEXT("3fbf5f") },
		{ TEXT("TickFalse"), TEXT("e2453c") },
		{ TEXT("KindFunction"), TEXT("6fb8e8") },
		{ TEXT("KindVariable"), TEXT("b9b9b9") },
		{ TEXT("KindBranchWindow"), TEXT("3fc4d6") },
		{ TEXT("GroupHeader"), TEXT("212121") },
		{ TEXT("RegionFill"), TEXT("252525") },
		{ TEXT("SecBox"), TEXT("2e2e2e") },
		{ TEXT("SecBoxEdge"), TEXT("3f3f3f") },
		{ TEXT("SecLabel"), TEXT("383838") },
		{ TEXT("KidList"), TEXT("2a2a2a") },
		{ TEXT("Slot"), TEXT("2b2b2b") },
		{ TEXT("SlotEdge"), TEXT("4d4d4d") },
		{ TEXT("Thumb"), TEXT("d9dde2") },
		{ TEXT("ThumbEdge"), TEXT("7f8894") },
		{ TEXT("ThumbIcon"), TEXT("5d6773") },
		{ TEXT("Track"), TEXT("565656") },
		{ TEXT("TrackHover"), TEXT("646464") },
		{ TEXT("TrackSelected"), TEXT("5b86b4") },
		{ TEXT("TrackSelectedHover"), TEXT("6b93bd") },
		{ TEXT("TrackGlyph"), TEXT("f0f0f0") },
		{ TEXT("TrackBody"), TEXT("303030") },
		{ TEXT("PBadge"), TEXT("3f3f3f") },
		{ TEXT("PBadgeText"), TEXT("d8d8d8") },
		{ TEXT("P1Badge"), TEXT("4a3c28") },
		{ TEXT("P1BadgeText"), TEXT("ffd899") },
		{ TEXT("ParentPill"), TEXT("4c4c4c") },
		{ TEXT("ParentCond"), TEXT("242424") },
		{ TEXT("Parent"), TEXT("2b2b2b") },
		{ TEXT("GraphStage"), TEXT("191c20") },
		{ TEXT("GraphCard"), TEXT("2b3036") },
		{ TEXT("GraphStroke"), TEXT("56616b") },
		{ TEXT("GraphRootStroke"), TEXT("a5adb6") },
		{ TEXT("GraphHover"), TEXT("d9e6f1") },
		{ TEXT("GraphSelectBg"), TEXT("2a3a4d") },
		{ TEXT("GraphDepth0"), TEXT("1b1f24") },
		{ TEXT("GraphDepth1"), TEXT("22252d") },
		{ TEXT("GraphDepth2"), TEXT("292932") },
		{ TEXT("GraphDepth3"), TEXT("2d3039") },
		{ TEXT("GraphTile"), TEXT("12161a") },
		{ TEXT("GraphFoot"), TEXT("a1abb5") },
		{ TEXT("GraphSelfIcon"), TEXT("9fb2c4") },
		{ TEXT("GraphWire"), TEXT("8593a2") },
		{ TEXT("GraphWireRelated"), TEXT("b6c5d5") },
		{ TEXT("GraphPipFill"), TEXT("1a1f25") },
		{ TEXT("GraphPipText"), TEXT("cfdae6") },
	};

	// Corner radii the design uses for cards (6), containers (9), chips (3), tiles (5) and pips (6)
	constexpr float RoundedRadii[] = { 3.0f, 5.0f, 6.0f, 9.0f };
}

FStyle::FStyle()
	: FSlateStyleSet("UAFSandboxStateTreeUXStyle")
{
	for (const Private::FColorToken& Token : Private::ColorTokens)
	{
		Set(Token.Name, FLinearColor(FColor::FromHex(Token.Hex)));
	}

	Set("Solid", new FSlateColorBrush(FLinearColor::White));
	if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("UAFSandboxStateTreeUX")))
	{
		const FString IconFolder = Plugin->GetBaseDir() / TEXT("Resources/Icons");
		TArray<FString> IconFiles;
		IFileManager::Get().FindFiles(IconFiles, *(IconFolder / TEXT("*.svg")), true, false);
		for (const FString& IconFile : IconFiles)
		{
			Set(*(TEXT("Icon.") + FPaths::GetBaseFilename(IconFile)), new FSlateVectorImageBrush(IconFolder / IconFile, FVector2f(14.0f, 14.0f)));
		}

		// Tab glyphs from the design's panel list (lib/panels.js), in its colours
		const TTuple<const TCHAR*, const TCHAR*, const TCHAR*> TabIcons[] = {
			{ TEXT("SCV"), TEXT("group"), TEXT("State") },
			{ TEXT("Graph"), TEXT("branch"), TEXT("State") },
			{ TEXT("Outliner"), TEXT("circle"), TEXT("Group") },
			{ TEXT("AnimOps"), TEXT("kids"), TEXT("Nested") },
		};
		for (const TTuple<const TCHAR*, const TCHAR*, const TCHAR*>& TabIcon : TabIcons)
		{
			Set(*FString::Printf(TEXT("TabIcon.%s"), TabIcon.Get<0>()), new FSlateVectorImageBrush(IconFolder / (FString(TabIcon.Get<1>()) + TEXT(".svg")), FVector2f(16.0f, 16.0f), GetColor(TabIcon.Get<2>())));
		}

		// Menu rows that make a node wear its type's glyph in its colour, as the design's add menus do
		const TPair<const TCHAR*, const TCHAR*> TypeIcons[] = { { TEXT("State"), TEXT("state") }, { TEXT("Group"), TEXT("group") }, { TEXT("Conduit"), TEXT("conduit") } };
		for (const TPair<const TCHAR*, const TCHAR*>& TypeIcon : TypeIcons)
		{
			Set(*FString::Printf(TEXT("TypeIcon.%s"), TypeIcon.Key), new FSlateVectorImageBrush(IconFolder / (FString(TypeIcon.Value) + TEXT(".svg")), FVector2f(13.0f, 13.0f), GetColor(TypeIcon.Key)));
		}
	}
	if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("UAFSandboxStateTreeUX")))
	{
		// GenMedia art: the M that marks a pose modifier (white, tinted where used) and the Proxy Asset icon
		const FString ImageFolder = Plugin->GetBaseDir() / TEXT("Resources/Images");
		Set("Icon.modifier", new FSlateImageBrush(ImageFolder / TEXT("modifier_64.png"), FVector2f(14.0f, 14.0f)));
		Set("AssetIcon.ProxyAsset.Large", new FSlateImageBrush(ImageFolder / TEXT("ProxyAsset_128.png"), FVector2f(64.0f, 64.0f)));
		Set("AssetIcon.ProxyAsset.Small", new FSlateImageBrush(ImageFolder / TEXT("ProxyAsset_32.png"), FVector2f(16.0f, 16.0f)));
	}

	for (const float Radius : Private::RoundedRadii)
	{
		Set(*FString::Printf(TEXT("Rounded.%d"), FMath::RoundToInt32(Radius)), new FSlateRoundedBoxBrush(FLinearColor::White, Radius));
	}
	Set("DropOutline", new FSlateRoundedBoxBrush(FLinearColor::Transparent, 0.0f, FLinearColor::White, 2.0f));
	Set("RoundedTop.8", new FSlateRoundedBoxBrush(FLinearColor::White, FVector4(8.0f, 8.0f, 0.0f, 0.0f)));
	Set("OutlineCircle", new FSlateRoundedBoxBrush(FLinearColor::Transparent, 6.0f, FLinearColor::White, 1.4f));
	for (const Private::FColorToken& Token : Private::ColorTokens)
	{
		const FName OutlineName(*FString::Printf(TEXT("Outline.%s"), Token.Name));
		Set(OutlineName, new FSlateRoundedBoxBrush(FLinearColor::Transparent, 0.0f, FLinearColor(FColor::FromHex(Token.Hex)), 1.0f));
	}
}

void FStyle::Register()
{
	if (!Private::StyleInstance.IsValid())
	{
		Private::StyleInstance = TUniquePtr<FStyle>(new FStyle());
		FSlateStyleRegistry::RegisterSlateStyle(*Private::StyleInstance);
	}
}

void FStyle::Unregister()
{
	if (Private::StyleInstance.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*Private::StyleInstance);
		Private::StyleInstance.Reset();
	}
}

const FStyle& FStyle::Get()
{
	check(Private::StyleInstance.IsValid());
	return *Private::StyleInstance;
}

FLinearColor FStyle::Color(FName Name)
{
	return Get().GetColor(Name);
}

FSlateFontInfo FStyle::Tracked(FSlateFontInfo Font, int32 LetterSpacing)
{
	Font.LetterSpacing = LetterSpacing;
	return Font;
}

const FSlateBrush* FStyle::Icon(FName Name)
{
	return Get().GetBrush(*(TEXT("Icon.") + Name.ToString()));
}

const FSlateBrush* FStyle::AssetIcon(const UObject* Asset, bool bLarge)
{
	const UClass* AssetClass = Cast<UClass>(Asset) ? Cast<const UClass>(Asset) : (Asset ? Asset->GetClass() : nullptr);
	if (AssetClass == nullptr)
	{
		return nullptr;
	}
	// Proxy Assets get the plugin's own icon (one asset, a version per character); everything else its class icon
	for (const UClass* Class = AssetClass; Class; Class = Class->GetSuperClass())
	{
		if (Class->GetFName() == FName("ProxyAsset"))
		{
			return Get().GetBrush(bLarge ? "AssetIcon.ProxyAsset.Large" : "AssetIcon.ProxyAsset.Small");
		}
	}
	return FSlateIconFinder::FindIconForClass(AssetClass).GetIcon();
}

bool FStyle::HasOwnAssetIcon(const UObject* Asset)
{
	const FSlateBrush* Large = AssetIcon(Asset, true);
	return Large && Large == Get().GetBrush("AssetIcon.ProxyAsset.Large");
}

const FSlateBrush* FStyle::SolidBrush()
{
	return Get().GetBrush("Solid");
}

const FSlateBrush* FStyle::OutlineBrush(FName ColorName)
{
	return Get().GetBrush(*FString::Printf(TEXT("Outline.%s"), *ColorName.ToString()));
}

const FSlateBrush* FStyle::RoundedBrush(float Radius)
{
	return Get().GetBrush(*FString::Printf(TEXT("Rounded.%d"), FMath::RoundToInt32(Radius)));
}

const FSlateBrush* FStyle::DropOutlineBrush()
{
	return Get().GetBrush("DropOutline");
}

const FSlateBrush* FStyle::RoundedTopBrush()
{
	return Get().GetBrush("RoundedTop.8");
}

FLinearColor FStyle::Blend(const FLinearColor& Base, const FLinearColor& Top, float Alpha)
{
	const FColor BaseColor = Base.ToFColorSRGB();
	const FColor TopColor = Top.ToFColorSRGB();
	auto Mix = [Alpha](uint8 A, uint8 B) { return static_cast<uint8>(FMath::RoundToInt32(FMath::Lerp(static_cast<float>(A), static_cast<float>(B), Alpha))); };
	return FLinearColor(FColor(Mix(BaseColor.R, TopColor.R), Mix(BaseColor.G, TopColor.G), Mix(BaseColor.B, TopColor.B)));
}

const FEditableTextBoxStyle& FStyle::RenameTextBoxStyle()
{
	static FEditableTextBoxStyle RenameStyle = []()
	{
		const FSlateRoundedBoxBrush Field(Color("RenameField"), 0.0f, Color("Focus"), 1.0f);
		FEditableTextBoxStyle Style = FAppStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox");
		Style.SetBackgroundImageNormal(Field)
			.SetBackgroundImageHovered(Field)
			.SetBackgroundImageFocused(Field)
			.SetForegroundColor(FLinearColor::White)
			.SetFocusedForegroundColor(FLinearColor::White)
			.SetFont(FCoreStyle::GetDefaultFontStyle("Bold", 9))
			.SetPadding(FMargin(4.0f, 2.0f));
		return Style;
	}();
	return RenameStyle;
}

const FInlineEditableTextBlockStyle& FStyle::InlineRenameStyle()
{
	static FInlineEditableTextBlockStyle InlineStyle = []()
	{
		FInlineEditableTextBlockStyle Style = FAppStyle::Get().GetWidgetStyle<FInlineEditableTextBlockStyle>("InlineEditableTextBlockStyle");
		FEditableTextBoxStyle BoxStyle = RenameTextBoxStyle();
		BoxStyle.SetFont(FCoreStyle::GetDefaultFontStyle("Bold", 10));
		Style.SetEditableTextBoxStyle(BoxStyle);
		return Style;
	}();
	return InlineStyle;
}

const FButtonStyle& FStyle::FilterButtonStyle()
{
	static FButtonStyle FilterStyle = []()
	{
		FButtonStyle Style = FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton");
		Style.SetNormal(FSlateRoundedBoxBrush(FLinearColor::Transparent, 3.0f, Color("SelectRing"), 1.0f))
			.SetHovered(FSlateRoundedBoxBrush(Color("SelectRing").CopyWithNewOpacity(0.14f), 3.0f, Color("SelectRing"), 1.0f))
			.SetPressed(FSlateRoundedBoxBrush(Color("SelectFill"), 3.0f, Color("SelectRing"), 1.0f))
			.SetNormalPadding(FMargin(0.0f))
			.SetPressedPadding(FMargin(0.0f));
		return Style;
	}();
	return FilterStyle;
}

const FButtonStyle& FStyle::BarIconButtonStyle()
{
	static FButtonStyle BarStyle = []()
	{
		FButtonStyle Style = FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton");
		Style.SetNormal(FSlateNoResource())
			.SetHovered(FSlateRoundedBoxBrush(Color("BarHover"), 3.0f))
			.SetPressed(FSlateRoundedBoxBrush(Color("BarHover"), 3.0f))
			.SetDisabled(FSlateNoResource())
			.SetNormalPadding(FMargin(0.0f))
			.SetPressedPadding(FMargin(0.0f));
		return Style;
	}();
	return BarStyle;
}

const FButtonStyle& FStyle::PrimaryButtonStyle()
{
	static FButtonStyle PrimaryStyle = []()
	{
		FButtonStyle Style = FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton");
		Style.SetNormal(FSlateRoundedBoxBrush(Color("PrimaryFill"), 3.0f, Color("PrimaryEdge"), 1.0f))
			.SetHovered(FSlateRoundedBoxBrush(Color("PrimaryHover"), 3.0f, Color("PrimaryEdge"), 1.0f))
			.SetPressed(FSlateRoundedBoxBrush(Color("PrimaryHover"), 3.0f, Color("PrimaryEdge"), 1.0f))
			.SetNormalPadding(FMargin(0.0f))
			.SetPressedPadding(FMargin(0.0f));
		return Style;
	}();
	return PrimaryStyle;
}

const FEditableTextBoxStyle& FStyle::AssetNameTextBoxStyle()
{
	static FEditableTextBoxStyle NameStyle = []()
	{
		const FSlateRoundedBoxBrush Flat(FLinearColor::Transparent, 0.0f);
		const FSlateRoundedBoxBrush Focused(FLinearColor::Transparent, 0.0f, Color("Focus"), 1.0f);
		FEditableTextBoxStyle Style = FAppStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox");
		Style.SetBackgroundImageNormal(Flat)
			.SetBackgroundImageHovered(Flat)
			.SetBackgroundImageFocused(Focused)
			.SetBackgroundImageReadOnly(Flat)
			.SetForegroundColor(Color("Text"))
			.SetFocusedForegroundColor(FLinearColor::White)
			.SetFont(FCoreStyle::GetDefaultFontStyle("Regular", 11))
			.SetPadding(FMargin(6.0f, 3.0f));
		return Style;
	}();
	return NameStyle;
}

const FTableViewStyle& FStyle::OutlinerTreeStyle()
{
	static FTableViewStyle TreeStyle = []()
	{
		FTableViewStyle Style = FAppStyle::Get().GetWidgetStyle<FTableViewStyle>("TreeView");
		Style.SetBackgroundBrush(FSlateNoResource());
		return Style;
	}();
	return TreeStyle;
}

const FButtonStyle& FStyle::PickerRowStyle()
{
	static FButtonStyle RowStyle = []()
	{
		FButtonStyle Style = FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton");
		// White in every state: the picker tints it, so Up / Down highlighting and hover look the same
		Style.SetNormal(FSlateRoundedBoxBrush(FLinearColor::White, 3.0f))
			.SetHovered(FSlateRoundedBoxBrush(FLinearColor::White, 3.0f))
			.SetPressed(FSlateRoundedBoxBrush(FLinearColor(0.85f, 0.85f, 0.85f), 3.0f))
			.SetNormalForeground(FLinearColor::White)
			.SetHoveredForeground(FLinearColor::White)
			.SetPressedForeground(FLinearColor::White)
			.SetNormalPadding(FMargin(0.0f))
			.SetPressedPadding(FMargin(0.0f));
		return Style;
	}();
	return RowStyle;
}

const FTableRowStyle& FStyle::OutlinerRowStyle()
{
	// Built on first use: the editor's row style it starts from is only available once the editor style is up
	static FTableRowStyle RowStyle = []()
	{
		const FSlateNoResource None;
		const FSlateColorBrush Hover(Blend(Color("Panel"), FLinearColor::White, 0.06f));
		const FSlateColorBrush Selected(Color("SelectFill"));
		FTableRowStyle Style = FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row");
		Style.SetEvenRowBackgroundBrush(None)
			.SetOddRowBackgroundBrush(None)
			.SetEvenRowBackgroundHoveredBrush(Hover)
			.SetOddRowBackgroundHoveredBrush(Hover)
			.SetActiveBrush(Selected)
			.SetActiveHoveredBrush(Selected)
			.SetInactiveBrush(Selected)
			.SetInactiveHoveredBrush(Selected)
			.SetActiveHighlightedBrush(Selected)
			.SetInactiveHighlightedBrush(Selected)
			.SetSelectorFocusedBrush(None)
			.SetDropIndicator_Above(None)
			.SetDropIndicator_Onto(None)
			.SetDropIndicator_Below(None);
		return Style;
	}();
	return RowStyle;
}

const FSlateBrush* FStyle::RoundedOutlineBrush(float Radius, const FLinearColor& Color, float Width)
{
	static TMap<FString, TUniquePtr<FSlateRoundedBoxBrush>> Brushes;
	const FString Key = FString::Printf(TEXT("%s_%.1f_%.1f"), *Color.ToFColorSRGB().ToHex(), Radius, Width);
	TUniquePtr<FSlateRoundedBoxBrush>& Brush = Brushes.FindOrAdd(Key);
	if (!Brush.IsValid())
	{
		Brush = MakeUnique<FSlateRoundedBoxBrush>(FLinearColor::Transparent, Radius, Color, Width);
	}
	return Brush.Get();
}

void FStyle::PaintInsetFrame(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& AllottedGeometry, float Thickness, const FLinearColor& Color)
{
	const FVector2f Size = AllottedGeometry.GetLocalSize();
	const float SideHeight = FMath::Max(Size.Y - Thickness * 2.0f, 0.0f);
	auto PaintBox = [&OutDrawElements, LayerId, &AllottedGeometry, &Color](const FVector2f& Position, const FVector2f& BoxSize)
	{
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(BoxSize, FSlateLayoutTransform(Position)), SolidBrush(), ESlateDrawEffect::None, Color);
	};
	PaintBox(FVector2f(0.0f, 0.0f), FVector2f(Size.X, Thickness));
	PaintBox(FVector2f(0.0f, Size.Y - Thickness), FVector2f(Size.X, Thickness));
	PaintBox(FVector2f(0.0f, Thickness), FVector2f(Thickness, SideHeight));
	PaintBox(FVector2f(Size.X - Thickness, Thickness), FVector2f(Thickness, SideHeight));
}

const FSlateBrush* FStyle::OutlineCircleBrush()
{
	return Get().GetBrush("OutlineCircle");
}
}
