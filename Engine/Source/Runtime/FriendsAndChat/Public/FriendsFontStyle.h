// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"
#include "Math/Color.h"
#include "Styling/SlateWidgetStyle.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "FriendsFontStyle.generated.h"

struct FSlateBrush;

/**
 * Interface for the services manager.
 */
USTRUCT(MinimalAPI)
struct FFriendsFontStyle
	: public FSlateWidgetStyle
{
	GENERATED_USTRUCT_BODY()

	// Default Constructor
	FFriendsFontStyle() { }

	// Default Destructor
	virtual ~FFriendsFontStyle() { }

	/**
	 * Override widget style function.
	 */
	virtual void GetResources( TArray< const FSlateBrush* >& OutBrushes ) const override { }

	// Holds the widget type name
	static FRIENDSANDCHAT_API const FName TypeName;

	/**
	 * Get the type name.
	 * @return the type name
	 */
	virtual const FName GetTypeName() const override { return TypeName; };

	/**
	 * Get the default style.
	 * @return the default style
	 */
	static FRIENDSANDCHAT_API const FFriendsFontStyle& GetDefault();

	/** Font Style */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FSlateFontInfo FriendsFontSmall;
	FRIENDSANDCHAT_API FFriendsFontStyle& SetFontSmall(const FSlateFontInfo& InFontStyle);

	/** Font Style */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FSlateFontInfo FriendsFontSmallBold;
	FRIENDSANDCHAT_API FFriendsFontStyle& SetFontSmallBold(const FSlateFontInfo& InFontStyle);

	/** Font Style */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FSlateFontInfo FriendsFontNormal;
	FRIENDSANDCHAT_API FFriendsFontStyle& SetFontNormal(const FSlateFontInfo& InFontStyle);

	/** Font Style */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FSlateFontInfo FriendsFontNormalBold;
	FRIENDSANDCHAT_API FFriendsFontStyle& SetFontNormalBold(const FSlateFontInfo& InFontStyle);

	/** Font Style */
	UPROPERTY(EditAnywhere, Category = Appearance)
	FSlateFontInfo FriendsFontLarge;
	FRIENDSANDCHAT_API FFriendsFontStyle& SetFontLarge(const FSlateFontInfo& InFontStyle);

	/** Font Style */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FSlateFontInfo FriendsFontLargeBold;
	FRIENDSANDCHAT_API FFriendsFontStyle& SetFontLargeBold(const FSlateFontInfo& InFontStyle);

	/** Font Style */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FSlateFontInfo FriendsChatFont;
	FRIENDSANDCHAT_API FFriendsFontStyle& SetChatFont(const FSlateFontInfo& InFontStyle);

	/** Default Font Color */
	UPROPERTY(EditAnywhere, Category=Appearance)
	FLinearColor DefaultFontColor;
	FRIENDSANDCHAT_API FFriendsFontStyle& SetDefaultFontColor(const FLinearColor& InFontColor);

	UPROPERTY(EditAnywhere, Category=Appearance)
	FLinearColor InvertedFontColor;
	FRIENDSANDCHAT_API FFriendsFontStyle& SetInvertedFontColor(const FLinearColor& InFontColor);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FLinearColor DefaultDullFontColor;
	FRIENDSANDCHAT_API FFriendsFontStyle& SetDefaultDullFontColor(const FLinearColor& InFontColor);
};

