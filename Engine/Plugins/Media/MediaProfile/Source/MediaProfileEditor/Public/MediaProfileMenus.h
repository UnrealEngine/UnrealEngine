// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

#define UE_API MEDIAPROFILEEDITOR_API

class SWidget;
class UMediaProfile;

/** Delegate broadcast when a transient media profile is requested (e.g. in Live Link Hub). */
DECLARE_DELEGATE_RetVal(UMediaProfile*, FOnCreateTransientMediaProfile);

namespace UE::MediaProfile::Menus
{
	/**
	 * If there is an existing media profile set as the current profile, opens that media profile in the media profile editor.
	 * Otherwise, opens the asset creation dialog box to allow users to create a new media profile asset
	 */
	UE_API void OpenExistingOrCreateNewMediaProfile();
	
	/** Creates a dropdown menu widget populated with contents related to the current media profile */
	UE_API TSharedRef<SWidget> GenerateMediaProfileDropdownMenu();
	
	/** Creates a toolbar dropdown button widget populated with contents related to the current media profile */
	UE_API TSharedRef<SWidget> CreateMediaProfileToolBarButton(const FText& InToolTipText = FText::GetEmpty());

	/**
	 * Returns the delegate that is called when a transient media profile needs to be created.
	 * Subscribers (e.g. Live Link Hub) should bind to this to provide their own transient profile
	 * instead of letting the menu system create an unmanaged one.
	 *
	 * @see FLiveLinkHubMediaProfileHandler constructor for the LLH binding.
	 */
	UE_API FOnCreateTransientMediaProfile& OnCreateTransientMediaProfile();
}

#undef UE_API