// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IMediaStreamSchemeHandler.h"
#include "Templates/SharedPointerFwd.h"

class SWidget;
class UMediaStream;

namespace UE::MediaStreamEditor
{

class FMediaStreamWidgets
{
public:
	/**
	 * Generates custom widgets for source scheme types.
	 */
	MEDIASTREAMEDITOR_API static IMediaStreamSchemeHandler::FCustomWidgets GenerateSourceSchemeRows(UMediaStream* InMediaStream);

	/**
	 * Creates a widget representing the details of the owned Media Texture.
	 */
	MEDIASTREAMEDITOR_API static TSharedRef<SWidget> CreateTextureDetailsWidget(UMediaStream* InMediaStream);

	/**
	 * Creates a widget allowing the user to scrub the media.
	 */
	MEDIASTREAMEDITOR_API static TSharedRef<SWidget> CreateTrackWidget(UMediaStream* InMediaStream);

	/**
	 * Creates a widget allowing the user to control the media playback.
	 */
	MEDIASTREAMEDITOR_API static TSharedRef<SWidget> CreateControlsWidget(UMediaStream* InMediaStream);
};

} // UE::MediaStreamEditor
