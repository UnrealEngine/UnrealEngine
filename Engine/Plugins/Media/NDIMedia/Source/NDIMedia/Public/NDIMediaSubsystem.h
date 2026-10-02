// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Misc/FrameRate.h"
#include "Misc/Timecode.h"
#include "Subsystems/EngineSubsystem.h"

#include "NDIMediaSubsystem.generated.h"

class UMediaPlayer;

/**
 * Sends NDI metadata from a media player upstream to the sender it is connected to.
 *
 * Media players only carry metadata from the source to the player, so this subsystem covers the other
 * direction, which NDI uses for messages such as tally and PTZ control.
 */
UCLASS(MinimalAPI, meta = (DisplayName = "NDI Media Subsystem"))
class UNDIMediaSubsystem : public UEngineSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Sends an XML metadata frame to the NDI sender the media player is connected to, stamped with the
	 * engine's current timecode.
	 * @param MediaPlayer Player opened on an NDI source.
	 * @param Data Sent verbatim, so it must be well-formed XML.
	 * @return false if the player is not playing an NDI source or is not connected to its sender.
	 */
	UFUNCTION(BlueprintCallable, Category = "NDI Media|Metadata", meta = (DisplayName = "Send Metadata To Sender"))
	NDIMEDIA_API bool SendMetadataToSender(UMediaPlayer* MediaPlayer, const FString& Data);

	/**
	 * Sends an XML metadata frame to the NDI sender the media player is connected to, stamped with the given timecode.
	 * @param MediaPlayer Player opened on an NDI source.
	 * @param Data Sent verbatim, so it must be well-formed XML.
	 * @param Timecode Timecode to stamp the frame with.
	 * @param FrameRate Frame rate the timecode is expressed in.
	 * @return false if the frame rate is not valid for the timecode, or the player is not playing an NDI source or is not connected to its sender.
	 */
	UFUNCTION(BlueprintCallable, Category = "NDI Media|Metadata", meta = (DisplayName = "Send Metadata To Sender At Timecode"))
	NDIMEDIA_API bool SendMetadataToSenderAtTimecode(UMediaPlayer* MediaPlayer, const FString& Data, const FTimecode& Timecode, const FFrameRate& FrameRate);

	/**
	 * Builds <Element>ElementData</Element>.
	 * ElementData is XML escaped. Element is used verbatim and must be a valid XML name.
	 */
	UFUNCTION(BlueprintPure, Category = "NDI Media|Metadata", meta = (DisplayName = "Make NDI Metadata Element"))
	static NDIMEDIA_API FString MakeMetadataElement(const FString& Element, const FString& ElementData);

	/**
	 * Builds <Element Key0="Value0" Keyn="Valuen"/>.
	 * Attribute values are XML escaped. Element and the keys are used verbatim and must be valid XML names.
	 */
	UFUNCTION(BlueprintPure, Category = "NDI Media|Metadata", meta = (DisplayName = "Make NDI Metadata Element With Attributes"))
	static NDIMEDIA_API FString MakeMetadataElementWithAttributes(const FString& Element, const TMap<FString, FString>& Attributes);
};
