// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "Styling/SlateWidgetStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateTypes.h"
#include "FriendsFontStyle.h"
#include "FriendsListStyle.h"
#include "FriendsChatStyle.h"
#include "FriendsChatChromeStyle.h"
#include "FriendsMarkupStyle.h"

#include "FriendsAndChatStyle.generated.h"

class ISlateStyle;
struct FSlateBrush;

/**
 * Interface for the services manager.
 */
USTRUCT(MinimalAPI)
struct FFriendsAndChatStyle
	: public FSlateWidgetStyle
{
	GENERATED_USTRUCT_BODY()

	// Default Constructor
	FFriendsAndChatStyle() { }

	// Default Destructor
	virtual ~FFriendsAndChatStyle() { }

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
	static FRIENDSANDCHAT_API const FFriendsAndChatStyle& GetDefault();

	// Common Style

	UPROPERTY(EditAnywhere, Category = Appearance)
	FScrollBarStyle ScrollBarStyle;
	FRIENDSANDCHAT_API FFriendsAndChatStyle& SetScrollbarStyle(const FScrollBarStyle& InScrollBarStyle);

	/** SFriendActions Action Button style */
	UPROPERTY( EditAnywhere, Category = Appearance )
	FButtonStyle ActionButtonStyle;
	FRIENDSANDCHAT_API FFriendsAndChatStyle& SetActionButtonStyle(const FButtonStyle& ButtonStyle);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FFriendsFontStyle FriendsSmallFontStyle;
	FRIENDSANDCHAT_API FFriendsAndChatStyle& SetSmallFriendsFontStyle(const FFriendsFontStyle& FontStyle);

	UPROPERTY( EditAnywhere, Category = Appearance )
	FFriendsFontStyle FriendsNormalFontStyle;
	FRIENDSANDCHAT_API FFriendsAndChatStyle& SetNormalFriendsFontStyle(const FFriendsFontStyle& FontStyle);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FFriendsFontStyle FriendsLargeFontStyle;
	FRIENDSANDCHAT_API FFriendsAndChatStyle& SetLargeFriendsFontStyle(const FFriendsFontStyle& FontStyle);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FFriendsFontStyle ChatFontStyle;
	FRIENDSANDCHAT_API FFriendsAndChatStyle& SetChatFontStyle(const FFriendsFontStyle& FontStyle);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FCheckBoxStyle CheckBoxStyle;
	FRIENDSANDCHAT_API FFriendsAndChatStyle& SetCheckBoxStyle(const FCheckBoxStyle& InCheckBoxStyle);

	UPROPERTY(EditAnywhere, Category = Appearance)
	FCheckBoxStyle RadioBoxStyle;
	FRIENDSANDCHAT_API FFriendsAndChatStyle& SetRadioBoxStyle(const FCheckBoxStyle& InRadioBoxStyle);


	UPROPERTY( EditAnywhere, Category = Appearance )
	FFriendsListStyle FriendsListStyle;
	FRIENDSANDCHAT_API FFriendsAndChatStyle& SetFriendsListStyle(const FFriendsListStyle& InFriendsListStyle);

	UPROPERTY( EditAnywhere, Category = Appearance )
	FFriendsChatStyle FriendsChatStyle;
	FRIENDSANDCHAT_API FFriendsAndChatStyle& SetFriendsChatStyle(const FFriendsChatStyle& InFriendsChatStyle);

	UPROPERTY( EditAnywhere, Category = Appearance )
	FFriendsChatChromeStyle FriendsChatChromeStyle;
	FRIENDSANDCHAT_API FFriendsAndChatStyle& SetFriendsChatChromeStyle(const FFriendsChatChromeStyle& InFriendsChatChromeStyle);

	UPROPERTY( EditAnywhere, Category = Appearance )
	FFriendsMarkupStyle FriendsMarkupStyle;
	FRIENDSANDCHAT_API FFriendsAndChatStyle& SetFriendsMarkupStyle(const FFriendsMarkupStyle& InFriendsMarkupStyle);
};

/** Manages the style which provides resources for the rich text widget. */
class FFriendsAndChatModuleStyle
{
public:

	static FRIENDSANDCHAT_API void Initialize(FFriendsAndChatStyle FriendStyle);

	static FRIENDSANDCHAT_API void Shutdown();

	/** reloads textures used by slate renderer */
	static FRIENDSANDCHAT_API void ReloadTextures();

	/** @return The Slate style set for the Friends and chat module */
	static FRIENDSANDCHAT_API const ISlateStyle& Get();

	static FRIENDSANDCHAT_API FName GetStyleSetName();

private:

	static TSharedRef< class FSlateStyleSet > Create(FFriendsAndChatStyle FriendStyle);

private:

	static TSharedPtr< class FSlateStyleSet > FriendsAndChatModuleStyleInstance;
};
