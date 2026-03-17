// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PropertyCustomizationHelpers.h"

class UMediaProfile;

/**
 * A SObjectPropertyEntryBox for picking a texture that adds a dropdown for picking the media texture from a media source in the active media profile
 */
class MEDIAFRAMEWORKUTILITIESEDITOR_API SMediaProfileSourceTexturePicker : public SObjectPropertyEntryBox
{
public:
	DECLARE_DELEGATE_TwoParams(FOnMediaSourceSelected, UMediaProfile* /* InMediaProfile */, int32 /* InMediaSourceIndex */);
	
public:
	SLATE_BEGIN_ARGS(SMediaProfileSourceTexturePicker) { }
		SLATE_ARGUMENT(TSharedPtr<IPropertyHandle>, TexturePropertyHandle)
		SLATE_ARGUMENT(TSharedPtr<FAssetThumbnailPool>, ThumbnailPool)
		SLATE_EVENT(FOnMediaSourceSelected, OnMediaSourceSelected)
	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs);

private:
	/** Constructs the dropdown menu that shows all the media sources in the active media profile */
	TSharedRef<SWidget> GetMediaProfileSourceSelectorMenu();
	
	/** Gets whether there is a valid active media profile */
	bool HasActiveMediaProfile() const;
	
	/** Raised when the user has selected a media source whose media texture should be used from the media sources dropdown */
	void SetTextureToMediaProfileSource(int32 InMediaSourceIndex);
	
	/** Opens the active media profile in the media profile editor */
	void OpenMediaProfile();

private:
	/** The property handle to store the texture in */
	TSharedPtr<IPropertyHandle> TexturePropertyHandle;

	/** Raised when a media source is selected */
	FOnMediaSourceSelected OnMediaSourceSelected;
};
