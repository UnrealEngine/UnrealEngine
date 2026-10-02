// Copyright Epic Games, Inc. All Rights Reserved.

#include "NDIMediaSubsystem.h"

#include "IMediaPlayer.h"
#include "MediaPlayer.h"
#include "MediaPlayerFacade.h"
#include "Misc/App.h"
#include "NDIMediaModule.h"
#include "NDITimecode.h"
#include "Player/NDIMediaStreamPlayer.h"
#include "Player/NDIMetadataFrame.h"
#include "Player/NDIStreamReceiver.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NDIMediaSubsystem)

namespace UE::NDIMediaSubsystem::Private
{
	TSharedPtr<FNDIStreamReceiver> FindReceiver(const UMediaPlayer* InMediaPlayer)
	{
		if (!InMediaPlayer)
		{
			return nullptr;
		}

		const TSharedPtr<IMediaPlayer, ESPMode::ThreadSafe> Player = InMediaPlayer->GetPlayerFacade()->GetPlayer();

		// The plugin GUID identifies the implementation, which is what makes the downcast safe.
		if (!Player || Player->GetPlayerPluginGUID() != FNDIMediaModule::PlayerPluginGUID)
		{
			return nullptr;
		}

		return StaticCastSharedPtr<FNDIMediaStreamPlayer>(Player)->GetReceiver();
	}
}

bool UNDIMediaSubsystem::SendMetadataToSender(UMediaPlayer* MediaPlayer, const FString& Data)
{
	// The same clock UNDIMediaCapture stamps on the video frames it sends.
	return SendMetadataToSenderAtTimecode(MediaPlayer, Data, FApp::GetTimecode(), FApp::GetTimecodeFrameRate());
}

bool UNDIMediaSubsystem::SendMetadataToSenderAtTimecode(UMediaPlayer* MediaPlayer, const FString& Data, const FTimecode& Timecode, const FFrameRate& FrameRate)
{
	// The conversion divides by the rate, and drop-frame counting is only defined for the rates that use it.
	if (!FrameRate.IsValid() || FrameRate.Numerator <= 0
		|| (Timecode.bDropFrameFormat && !FTimecode::IsDropFormatTimecodeSupported(FrameRate)))
	{
		return false;
	}

	const TSharedPtr<FNDIStreamReceiver> Receiver = UE::NDIMediaSubsystem::Private::FindReceiver(MediaPlayer);
	return Receiver && Receiver->SendMetadataFrame(Data, UE::NDIMedia::ToNDITimecode(Timecode, FrameRate));
}

FString UNDIMediaSubsystem::MakeMetadataElement(const FString& Element, const FString& ElementData)
{
	return UE::NDIMedia::Metadata::BuildElement(Element, ElementData);
}

FString UNDIMediaSubsystem::MakeMetadataElementWithAttributes(const FString& Element, const TMap<FString, FString>& Attributes)
{
	return UE::NDIMedia::Metadata::BuildElement(Element, Attributes);
}
