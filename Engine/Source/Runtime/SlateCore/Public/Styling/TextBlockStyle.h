// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Containers/ContainersFwd.h"
#include "CoreFwd.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/Class.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "Layout/Margin.h"
#include "Sound/SlateSound.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateWidgetStyle.h"
#include "Types/SlateVector2.h"
#include "Math/Color.h"
#include "Math/MathFwd.h"
#include "Math/Vector2D.h"
#include "UObject/UnrealNames.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/SlateFontInfo.h"
#include "UObject/StructOpsTypeTraits.h"
#include "TextBlockStyle.generated.h"

/**
 * The different methods that can be used to determine what happens to text when it is longer than its allowed length
 */
UENUM(BlueprintType)
enum class ETextOverflowPolicy : uint8
{
	/** Overflowing text will be clipped */
	Clip = 0,

	/** Overflowing text will be replaced with an ellipsis */
	Ellipsis,

	/** Overflowing text will be replaced with an ellipsis. A partially clipped line on the vertical axis will be totally clipped, and ellipsis displayed on previous line */
	MultilineEllipsis,

	/** Overflowing text will be replaced with an ellipsis starting from the center\n
	 * Current Limits:
	 * - Multiline is not supported
	 * - RichText is not fully supported
	 * - Highlight text is not supported
	 * - Arabic mix with western character is not supported
	 */
	MiddleEllipsis
};

/**
 * Text transformation policy that can be applied to the text before displaying it.
 */
UENUM(BlueprintType)
enum class ETextTransformPolicy : uint8
{
	/** No transform, just use the given text as-is */
	None = 0,

	/** Convert the text to lowercase for display */
	ToLower,

	/** Convert the text to uppercase for display */
	ToUpper,
};

/**
 * Represents the appearance of an STextBlock
 */
USTRUCT(BlueprintType)
struct FTextBlockStyle : public FSlateWidgetStyle
{
	GENERATED_USTRUCT_BODY()

	SLATECORE_API FTextBlockStyle();
	SLATECORE_API FTextBlockStyle(const FTextBlockStyle&);
	SLATECORE_API virtual ~FTextBlockStyle();

	SLATECORE_API virtual void GetResources( TArray< const FSlateBrush* >& OutBrushes ) const override;

	static SLATECORE_API const FName TypeName;
	virtual const FName GetTypeName() const override { return TypeName; };

	static SLATECORE_API const FTextBlockStyle& GetDefault();

	/** Font family and size to be used when displaying this text. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance)
	FSlateFontInfo Font;
	FTextBlockStyle& SetFont(const FSlateFontInfo& InFont) { Font = InFont; return *this; }
	FTextBlockStyle& SetFont(TSharedPtr<const FCompositeFont> InCompositeFont, const float InSize, const FName& InTypefaceFontName = NAME_None) { Font = FSlateFontInfo(InCompositeFont, InSize, InTypefaceFontName); return *this; }
	FTextBlockStyle& SetFont(const UObject* InFontObject, const float InSize, const FName& InTypefaceFontName = NAME_None) { Font = FSlateFontInfo(InFontObject, InSize, InTypefaceFontName); return *this; }
	
	UE_DEPRECATED(5.6, "Use SetFont using FCompositeFont instead. FSlateFontInfo's constructors using a FontName are deprecated.")
	FTextBlockStyle& SetFont(const FName& InFontName, float InSize);
	UE_DEPRECATED(5.6, "Use SetFont using FCompositeFont instead. FSlateFontInfo's constructors using a FontName are deprecated.")
	FTextBlockStyle& SetFont(const FString& InFontName, float InSize);
	UE_DEPRECATED(5.6, "Use SetFont using FCompositeFont instead. FSlateFontInfo's constructors using a FontName are deprecated.")
	FTextBlockStyle& SetFont(const WIDECHAR* InFontName, float InSize);
	UE_DEPRECATED(5.6, "Use SetFont using FCompositeFont instead. FSlateFontInfo's constructors using a FontName are deprecated.")
	FTextBlockStyle& SetFont(const ANSICHAR* InFontName, float InSize);
	UE_DEPRECATED(5.6, "Use SetFont using FCompositeFont instead. FSlateFontInfo's constructors using a FontName are deprecated.")
	FTextBlockStyle& SetFontName(const FName& InFontName);
	UE_DEPRECATED(5.6, "Use SetFont using FCompositeFont instead. FSlateFontInfo's constructors using a FontName are deprecated.")
	FTextBlockStyle& SetFontName(const FString& InFontName);
	UE_DEPRECATED(5.6, "Use SetFont using FCompositeFont instead. FSlateFontInfo's constructors using a FontName are deprecated.")
	FTextBlockStyle& SetFontName(const WIDECHAR* InFontName);
	UE_DEPRECATED(5.6, "Use SetFont using FCompositeFont instead. FSlateFontInfo's constructors using a FontName are deprecated.")
	FTextBlockStyle& SetFontName(const ANSICHAR* InFontName);

	FTextBlockStyle& SetFontSize(float InSize) { Font.Size = InSize; return *this; }
	FTextBlockStyle& SetTypefaceFontName(const FName& InTypefaceFontName) { Font.TypefaceFontName = InTypefaceFontName; return *this; }
	FTextBlockStyle& SetFontMaterial(UObject* InMaterial) { Font.FontMaterial = InMaterial; return *this; }
	FTextBlockStyle& SetFontOutlineMaterial(UObject* InMaterial) { Font.OutlineSettings.OutlineMaterial = InMaterial; return *this; }

	/** The color and opacity of this text */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance, meta=(DisplayName="Color"))
	FSlateColor ColorAndOpacity;
	FTextBlockStyle& SetColorAndOpacity(const FSlateColor& InColorAndOpacity) { ColorAndOpacity = InColorAndOpacity; return *this; }

	/** How much should the shadow be offset? An offset of 0 implies no shadow. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance)
	FDeprecateSlateVector2D ShadowOffset;
	FTextBlockStyle& SetShadowOffset(const FVector2f& InShadowOffset) { ShadowOffset = InShadowOffset; return *this; }

	/** The color and opacity of the shadow */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance)
	FLinearColor ShadowColorAndOpacity;
	FTextBlockStyle& SetShadowColorAndOpacity(const FLinearColor& InShadowColorAndOpacity) { ShadowColorAndOpacity = InShadowColorAndOpacity; return *this; }

	/** The background color of selected text */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FSlateColor SelectedBackgroundColor;
	FTextBlockStyle& SetSelectedBackgroundColor(const FSlateColor& InSelectedBackgroundColor) { SelectedBackgroundColor = InSelectedBackgroundColor; return *this; }

	/** The color of highlighted text */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance, AdvancedDisplay)
	FSlateColor HighlightColor;
	FTextBlockStyle& SetHighlightColor(const FSlateColor& InHighlightColor) { HighlightColor = InHighlightColor; return *this; }

	/** The shape of highlighted text */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance, AdvancedDisplay)
	FSlateBrush HighlightShape;
	FTextBlockStyle& SetHighlightShape( const FSlateBrush& InHighlightShape ){ HighlightShape = InHighlightShape; return *this; }

	/** The brush used to draw an strike through the text (if any) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance, AdvancedDisplay)
	FSlateBrush StrikeBrush;
	FTextBlockStyle& SetStrikeBrush( const FSlateBrush& InStrikeBrush){ StrikeBrush = InStrikeBrush; return *this; }

	/** The brush used to draw an underline under the text (if any) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance, AdvancedDisplay)
	FSlateBrush UnderlineBrush;
	FTextBlockStyle& SetUnderlineBrush( const FSlateBrush& InUnderlineBrush ){ UnderlineBrush = InUnderlineBrush; return *this; }

	/** The Text Transform Policy (defaults to None) */ 
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance, AdvancedDisplay)
	ETextTransformPolicy TransformPolicy;
	FTextBlockStyle& SetTransformPolicy( const ETextTransformPolicy& InTransformPolicy ){ TransformPolicy = InTransformPolicy; return *this; }

	/** Determines what happens to text that is clipped and doesn't fit within the clip rect of a text widget */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Appearance, AdvancedDisplay)
	ETextOverflowPolicy OverflowPolicy;
	FTextBlockStyle& SetOverflowPolicy(const ETextOverflowPolicy& InOverflowPolicy) { OverflowPolicy = InOverflowPolicy; return *this; }

	/**
	 * Checks to see whether this style is identical to another.
	 */
	bool IsIdenticalTo(const FTextBlockStyle& InOther) const
	{
		return Font.IsIdenticalTo(InOther.Font)
			&& ColorAndOpacity == InOther.ColorAndOpacity
			&& ShadowOffset == InOther.ShadowOffset
			&& ShadowColorAndOpacity == InOther.ShadowColorAndOpacity
			&& SelectedBackgroundColor == InOther.SelectedBackgroundColor
			&& HighlightColor == InOther.HighlightColor
			&& HighlightShape == InOther.HighlightShape
			&& StrikeBrush == InOther.StrikeBrush
			&& UnderlineBrush == InOther.UnderlineBrush
			&& TransformPolicy == InOther.TransformPolicy
			&& OverflowPolicy == InOther.OverflowPolicy;
	}


	/** Helper struct to compare two text styles without constructing a temporary text style */
	struct CompareParams
	{
		CompareParams(const FTextBlockStyle& InStyleBase
					, const FSlateFontInfo& InFont
					, const FSlateColor& InColorAndOpacity
					, const FVector2f InShadowOffset
					, const FLinearColor& InShadowColorAndOpacity
					, const FSlateColor InHighlightColor
					, const FSlateBrush* InHighlightShape
					, const FSlateBrush* InStrikeBrush)
			: StyleBase(InStyleBase)
			, Font(InFont)
			, ColorAndOpacity(InColorAndOpacity)
			, ShadowOffset(InShadowOffset)
			, ShadowColorAndOpacity(InShadowColorAndOpacity)
			, HighlightColor(InHighlightColor)
			, HighlightShape(InHighlightShape)
			, StrikeBrush(InStrikeBrush)
		{}

		const FTextBlockStyle& StyleBase;
		const FSlateFontInfo& Font;
		const FSlateColor& ColorAndOpacity;
		const FVector2f ShadowOffset;
		const FLinearColor& ShadowColorAndOpacity;
		const FSlateColor HighlightColor;
		const FSlateBrush* HighlightShape;
		const FSlateBrush* StrikeBrush;
	};

	/**
	 * Checks to see whether this style is identical to another.
	 */
	bool IsIdenticalTo(const FTextBlockStyle::CompareParams& InNewStyleParams) const
	{
		const FSlateBrush& NewStrikeBrush = InNewStyleParams.StrikeBrush ? *InNewStyleParams.StrikeBrush : InNewStyleParams.StyleBase.StrikeBrush;
		const FSlateBrush& NewHighlightShape = InNewStyleParams.HighlightShape ? *InNewStyleParams.HighlightShape : InNewStyleParams.StyleBase.HighlightShape;

		return Font.IsIdenticalTo(InNewStyleParams.Font)
			&& ColorAndOpacity == InNewStyleParams.ColorAndOpacity
			&& ShadowOffset == InNewStyleParams.ShadowOffset
			&& ShadowColorAndOpacity == InNewStyleParams.ShadowColorAndOpacity
			&& SelectedBackgroundColor == InNewStyleParams.StyleBase.SelectedBackgroundColor
			&& HighlightColor == InNewStyleParams.HighlightColor
			&& HighlightShape == NewHighlightShape
			&& StrikeBrush == NewStrikeBrush
			&& UnderlineBrush == InNewStyleParams.StyleBase.UnderlineBrush
			&& TransformPolicy == InNewStyleParams.StyleBase.TransformPolicy
			&& OverflowPolicy == InNewStyleParams.StyleBase.OverflowPolicy;
	}

	/**
	 * Unlinks all colors in this style.
	 * @see FSlateColor::Unlink
	 */
	void UnlinkColors()
	{
		ColorAndOpacity.Unlink();
		SelectedBackgroundColor.Unlink();
		HighlightShape.UnlinkColors();
		StrikeBrush.UnlinkColors();
		UnderlineBrush.UnlinkColors();
	}
};

/**
 * Represents the appearance of an SButton
 */
USTRUCT(BlueprintType)
struct FButtonStyle : public FSlateWidgetStyle
{
	GENERATED_USTRUCT_BODY()

	SLATECORE_API FButtonStyle();
	SLATECORE_API FButtonStyle(const FButtonStyle&);

	SLATECORE_API virtual ~FButtonStyle();

	SLATECORE_API virtual void GetResources( TArray< const FSlateBrush* >& OutBrushes ) const override;

	static SLATECORE_API const FName TypeName;
	virtual const FName GetTypeName() const override { return TypeName; };

	static SLATECORE_API const FButtonStyle& GetDefault();

	/** Button appearance when the button is not hovered or pressed */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance)
	FSlateBrush Normal;
	FButtonStyle& SetNormal( const FSlateBrush& InNormal ){ Normal = InNormal; return *this; }

	/** Button appearance when hovered */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance)
	FSlateBrush Hovered;
	FButtonStyle& SetHovered( const FSlateBrush& InHovered){ Hovered = InHovered; return *this; }

	/** Button appearance when pressed */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance)
	FSlateBrush Pressed;
	FButtonStyle& SetPressed( const FSlateBrush& InPressed ){ Pressed = InPressed; return *this; }

	/** Button appearance when disabled, by default this is set to an invalid resource when that is the case default disabled drawing is used. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance)
	FSlateBrush Disabled;
	FButtonStyle& SetDisabled( const FSlateBrush& InDisabled ){ Disabled = InDisabled; return *this; }

	/** Foreground Color when the button is not hovered or pressed */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category=Appearance)
	FSlateColor NormalForeground;
	FButtonStyle& SetNormalForeground( const FSlateColor& InNormalForeground ){ NormalForeground = InNormalForeground; return *this; }

	/** Foreground Color when hovered */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category=Appearance)
	FSlateColor HoveredForeground;
	FButtonStyle& SetHoveredForeground( const FSlateColor& InHoveredForeground){ HoveredForeground = InHoveredForeground; return *this; }

	/** Foreground Color when pressed */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category=Appearance)
	FSlateColor PressedForeground;
	FButtonStyle& SetPressedForeground( const FSlateColor& InPressedForeground ){ PressedForeground = InPressedForeground; return *this; }

	/** Foreground Color when disabled */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, AdvancedDisplay, Category=Appearance)
	FSlateColor DisabledForeground;
	FButtonStyle& SetDisabledForeground( const FSlateColor& InDisabledForeground ){ DisabledForeground = InDisabledForeground; return *this; }


	/**
	 * Padding that accounts for the border in the button's background image.
	 * When this is applied, the content of the button should appear flush
	 * with the button's border. Use this padding when the button is not pressed.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance)
	FMargin NormalPadding;
	FButtonStyle& SetNormalPadding( const FMargin& InNormalPadding){ NormalPadding = InNormalPadding; return *this; }

	/**
	 * Same as NormalPadding but used when the button is pressed. Allows for moving the content to match
	 * any "movement" in the button's border image.
	 */	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance)
	FMargin PressedPadding;
	FButtonStyle& SetPressedPadding( const FMargin& InPressedPadding){ PressedPadding = InPressedPadding; return *this; }

	/**
	 * The sound the button should play when pressed
	 */	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Sound, meta=( DisplayName="Pressed Sound" ))
	FSlateSound PressedSlateSound;
	FButtonStyle& SetPressedSound( const FSlateSound& InPressedSound ){ PressedSlateSound = InPressedSound; return *this; }

	/**
	 * The sound the button should play when clicked
	 */	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Sound, meta=( DisplayName="Clicked Sound" ))
	FSlateSound ClickedSlateSound;
	FButtonStyle& SetClickedSound( const FSlateSound& InClickedSound ){ ClickedSlateSound = InClickedSound; return *this; }

	/**
	 * The sound the button should play when initially hovered over
	 */	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Sound, meta=( DisplayName="Hovered Sound" ))
	FSlateSound HoveredSlateSound;
	FButtonStyle& SetHoveredSound( const FSlateSound& InHoveredSound ){ HoveredSlateSound = InHoveredSound; return *this; }

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	FName PressedSound_DEPRECATED;
	UPROPERTY()
	FName HoveredSound_DEPRECATED;

	/**
	 * Used to upgrade the deprecated FName sound properties into the new-style FSlateSound properties
	 */	
	SLATECORE_API void PostSerialize(const FArchive& Ar);
#endif

	/**
	 * Unlinks all colors in this style.
	 * @see FSlateColor::Unlink
	 */
	void UnlinkColors()
	{
		Normal.UnlinkColors();
		Hovered.UnlinkColors();
		Pressed.UnlinkColors();
		Disabled.UnlinkColors();
	}
};

template<>
struct TStructOpsTypeTraits<FButtonStyle> : public TStructOpsTypeTraitsBase2<FButtonStyle>
{
	enum 
	{
#if WITH_EDITORONLY_DATA
		WithPostSerialize = true,
#endif
		WithCopy = true,
	};
};

/**
 * Represents the appearance of an SDockTab
 */
USTRUCT()
struct FDockTabStyle : public FSlateWidgetStyle
{
	GENERATED_USTRUCT_BODY()

	SLATECORE_API FDockTabStyle();

	SLATECORE_API virtual ~FDockTabStyle();

	SLATECORE_API virtual void GetResources( TArray< const FSlateBrush* >& OutBrushes ) const override;

	static SLATECORE_API const FName TypeName;
	virtual const FName GetTypeName() const override { return TypeName; };

	static SLATECORE_API const FDockTabStyle& GetDefault();

	/** Style used for the close button */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FButtonStyle CloseButtonStyle;
	FDockTabStyle& SetCloseButtonStyle( const FButtonStyle& InCloseButtonStyle ){ CloseButtonStyle = InCloseButtonStyle; return *this; }

	/** Brush used when this tab is in its normal state */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FSlateBrush NormalBrush;
	FDockTabStyle& SetNormalBrush( const FSlateBrush& InNormalBrush ){ NormalBrush = InNormalBrush; return *this; }

	/** Brush used to overlay a given color onto this tab */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FSlateBrush ColorOverlayTabBrush;
	FDockTabStyle& SetColorOverlayTabBrush( const FSlateBrush& InColorOverlayBrush ){ ColorOverlayTabBrush = InColorOverlayBrush; return *this; }

	/** Brush used to overlay a given color onto this tab's icon */
	UPROPERTY(EditAnywhere, Category = Appearance)
	FSlateBrush ColorOverlayIconBrush;
	FDockTabStyle& SetColorOverlayIconBrush(const FSlateBrush& InColorOverlayBrush) { ColorOverlayIconBrush = InColorOverlayBrush; return *this; }

	/** Brush used when this tab is in the foreground */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FSlateBrush ForegroundBrush;
	FDockTabStyle& SetForegroundBrush( const FSlateBrush& InForegroundBrush ){ ForegroundBrush = InForegroundBrush; return *this; }

	/** Brush used when this tab is hovered over */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FSlateBrush HoveredBrush;
	FDockTabStyle& SetHoveredBrush( const FSlateBrush& InHoveredBrush ){ HoveredBrush = InHoveredBrush; return *this; }

	/** Brush used by the SDockingTabStack to draw the content associated with this tab; Documents, Apps, and Tool Panels have different backgrounds */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FSlateBrush ContentAreaBrush;
	FDockTabStyle& SetContentAreaBrush( const FSlateBrush& InContentAreaBrush ){ ContentAreaBrush = InContentAreaBrush; return *this; }

	/** Brush used by the SDockingTabStack to draw the tab well (the area behind the row of tabs) when this tab is the foreground tab */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FSlateBrush TabWellBrush;
	FDockTabStyle& SetTabWellBrush( const FSlateBrush& InTabWellBrush ){ TabWellBrush = InTabWellBrush; return *this; }

	/** Tab Text Style */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FTextBlockStyle TabTextStyle;
	FDockTabStyle& SetTabTextStyle( const FTextBlockStyle& InTabTextStyle ){ TabTextStyle = InTabTextStyle; return *this; }

	/** Padding used around this tab */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FMargin TabPadding;
	FDockTabStyle& SetTabPadding( const FMargin& InTabPadding ){ TabPadding = InTabPadding; return *this; }

	/** Icon size for icons in this tab */
	UPROPERTY(EditAnywhere, Category = Appearance)
	FDeprecateSlateVector2D IconSize;
	FDockTabStyle& SetIconSize(const FVector2f& InIconSize) { IconSize = InIconSize; return *this; }

	/** The width that this tab will overlap with side-by-side tabs */
	UPROPERTY(EditAnywhere, Category=Appearance)
	float OverlapWidth;
	FDockTabStyle& SetOverlapWidth( const float InOverlapWidth ){ OverlapWidth = InOverlapWidth; return *this; }
		
	/** Color used when flashing this tab */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FSlateColor FlashColor;
	FDockTabStyle& SetFlashColor( const FSlateColor& InFlashColor ){ FlashColor = InFlashColor; return *this; }

	/** Foreground Color when the tab is not hovered, pressed, active or in the foreground */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category=Appearance)
	FSlateColor NormalForegroundColor;
	FDockTabStyle& SetNormalForegroundColor( const FSlateColor& InNormalForegroundColor ){ NormalForegroundColor = InNormalForegroundColor; return *this; }

	/** Foreground Color when hovered */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category=Appearance)
	FSlateColor HoveredForegroundColor;
	FDockTabStyle& SetHoveredForegroundColor( const FSlateColor& InHoveredForegroundColor){ HoveredForegroundColor = InHoveredForegroundColor; return *this; }

	/** Foreground Color when Active */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category=Appearance)
	FSlateColor ActiveForegroundColor;
	FDockTabStyle& SetActiveForegroundColor( const FSlateColor& InActiveForegroundColor ){ ActiveForegroundColor = InActiveForegroundColor; return *this; }

	/** Foreground Color when this tab is the Foreground tab */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category=Appearance)
	FSlateColor ForegroundForegroundColor;
	FDockTabStyle& SetForegroundForegroundColor( const FSlateColor& InForegroundForegroundColor ){ ForegroundForegroundColor = InForegroundForegroundColor; return *this; }

	/** The padding applied to the border around the tab icon */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = Appearance)
	float IconBorderPadding;
	FDockTabStyle& SetIconBorderPadding(const float InIconBorderPadding) { IconBorderPadding = InIconBorderPadding; return *this; }

};
