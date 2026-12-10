// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/NameTypes.h"
#include "Math/Color.h"
#include "UObject/ObjectMacros.h"
#include "Layout/Margin.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateWidgetStyle.h"
#include "FriendsChatChromeStyle.generated.h"

/**
 * Interface for the services manager.
 */
USTRUCT(MinimalAPI)
struct FFriendsChatChromeStyle
	: public FSlateWidgetStyle
{
	GENERATED_USTRUCT_BODY()

	// Default Constructor
	FFriendsChatChromeStyle() { }

	// Default Destructor
	virtual ~FFriendsChatChromeStyle() { }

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
	static FRIENDSANDCHAT_API const FFriendsChatChromeStyle& GetDefault();

	UPROPERTY(EditAnywhere, Category = Appearance)
	FSlateBrush ChatBackgroundBrush;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetChatBackgroundBrush(const FSlateBrush& InChatBackgroundBrush);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FSlateBrush ChatEntryBackgroundBrush;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetChatEntryBackgroundBrush(const FSlateBrush& InChatBackgroundBrush);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FSlateBrush ChannelBackgroundBrush;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetChannelBackgroundBrush(const FSlateBrush& Value);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FLinearColor ChatEntryBackgroundColor;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetChatEntryBackgroundColor(const FLinearColor& Value);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FSlateBrush TabBackgroundBrush;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetTabBackgroundBrush(const FSlateBrush& InTabBackgroundBrush);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FLinearColor NoneActiveTabColor;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetNoneActiveTabColor(const FLinearColor& Value);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FLinearColor TabFontColor;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetTabFontColor(const FLinearColor& Value);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FLinearColor TabFontColorInverted;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetTabFontColorInverted(const FLinearColor& Value);

	UPROPERTY(EditAnywhere, Category = Appearance)
	float TabWidth;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetTabWidth(float Value);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FMargin TabPadding;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetTabPadding(const FMargin& Value);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FMargin ChatWindowPadding;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetChatWindowPadding(const FMargin& Value);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FMargin ChatWindowToEntryMargin;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetChatWindowToEntryMargin(const FMargin& Value);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FMargin ChatChannelPadding;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetChatChannelPadding(const FMargin& Value);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FMargin ChatEntryPadding;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetChatEntryPadding(const FMargin& Value);

	UPROPERTY(EditAnywhere, Category=Appearance)
	FLinearColor ChatBackgroundColor;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetChatBackgroundColor(const FLinearColor& Value);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FSlateBrush ChatMenuBackgroundBrush;
	FRIENDSANDCHAT_API FFriendsChatChromeStyle& SetChatMenuBackgroundBrush(const FSlateBrush& InChatMenuBackgroundBrush);
};

