// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaStreamWidgets.h"

#include "DetailsPanel/MediaStreamSourceCustomization.h"
#include "DetailsPanel/SMediaStreamMediaDetails.h"
#include "DetailsPanel/SMediaStreamMediaTrack.h"
#include "DetailsPanel/SMediaStreamPlaybackControls.h"
#include "Templates/SharedPointer.h"

namespace UE::MediaStreamEditor
{

IMediaStreamSchemeHandler::FCustomWidgets FMediaStreamWidgets::GenerateSourceSchemeRows(UMediaStream* InMediaStream)
{
	return FMediaStreamSourceCustomization().Customize(InMediaStream);
}

TSharedRef<SWidget> FMediaStreamWidgets::CreateTextureDetailsWidget(UMediaStream* InMediaStream)
{
	return SNew(SMediaStreamMediaDetails, InMediaStream);
}

TSharedRef<SWidget> FMediaStreamWidgets::CreateTrackWidget(UMediaStream* InMediaStream)
{
	return SNew(SMediaStreamMediaTrack, InMediaStream);
}

TSharedRef<SWidget> FMediaStreamWidgets::CreateControlsWidget(UMediaStream* InMediaStream)
{
	return SNew(SMediaStreamPlaybackControls, InMediaStream);
}

}; // UE::MediaStreamEditor
