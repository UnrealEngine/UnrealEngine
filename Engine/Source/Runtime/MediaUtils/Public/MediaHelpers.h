// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Internationalization/Text.h"

class IMediaModule;
class IMediaOptions;
class IMediaPlayerFactory;
enum class EMediaEvent;
enum class EMediaState;
enum class EMediaTrackType;


namespace MediaUtils
{
	/** How one player factory answered a URL. */
	struct FMediaPlayerFactoryPlayability
	{
		IMediaPlayerFactory* Factory = nullptr;

		/** A factory that does not support the running platform is not asked, and scores 0. */
		bool bSupportsRunningPlatform = false;

		/** 0 if the factory cannot play the URL. */
		int32 ConfidenceScore = 0;

		TArray<FText> Warnings;
		TArray<FText> Errors;
	};

	/**
	 * Ask every registered player factory whether it can play a URL.
	 *
	 * @param MediaModule The module whose factories are asked.
	 * @param Url The media URL.
	 * @param Options Optional media options, as passed to an open.
	 * @param bCollectMessages Whether to gather each factory's warnings and errors.
	 * @return One entry per factory, in the order an open picks a player when none is requested by name:
	 *         highest confidence score first, equal scores by player name.
	 */
	MEDIAUTILS_API TArray<FMediaPlayerFactoryPlayability> RankPlayerFactories(
		const IMediaModule& MediaModule,
		const FString& Url,
		const IMediaOptions* Options,
		bool bCollectMessages);

	/**
	 * Convert a media event to a human readable string.
	 *
	 * @param Event The event.
	 * @return The corresponding string.
	 * @see StateToString, TrackTypeToString
	 */
	MEDIAUTILS_API FString EventToString(EMediaEvent Event);

	/**
	 * Convert a media state to a human readable string.
	 *
	 * @param State The state.
	 * @return The corresponding string.
	 * @see EventToString, TrackTypeToString
	 */
	MEDIAUTILS_API FString StateToString(EMediaState State);

	/**
	 * Convert a media track type to a human readable string.
	 *
	 * @param TrackType The track type.
	 * @return The corresponding string.
	 * @see EventToString, StateToString
	 */
	MEDIAUTILS_API FString TrackTypeToString(EMediaTrackType TrackType);

	/**
	 * Redact a URL so it is safe to write to the log.
	 *
	 * In Shipping builds the result is "<scheme>://..." for a URL with a known scheme (http, https, file, rtsp,
	 * rtmp, srt, udp, ftp), "data:..." for a data URL, and "..." for any other non-empty string (for example a
	 * local file path). No part of the input is copied, so the host, path, query and data payload never reach
	 * the log. Other builds return the input unchanged. Use RedactURLSubstrings for text that contains URLs.
	 *
	 * @param Url The URL.
	 * @return The string to log.
	 */
	MEDIAUTILS_API FString RedactURL(const FString& Url);

	/**
	 * Redact each URL inside a text (for example a player message) so it is safe to write to the log.
	 *
	 * In Shipping builds each URL keeps its "scheme://" or "data:", and the rest of the URL up to the next
	 * space or '"' is replaced with "...". The text around the URLs is kept. Other builds return the
	 * input unchanged. Use RedactURL for a string that is only a URL.
	 *
	 * @param Text The text that can contain URLs.
	 * @return The string to log.
	 */
	MEDIAUTILS_API FString RedactURLSubstrings(const FString& Text);

	/**
	 * Redact a string by replacing it in shipping builds.
	 *
	 * @param InString The string that should be redacted in shipping builds.
	 * @param RedactedString Replacement for shipping builds.
	 * @return Redacted string in shipping builds, original string in non shipping builds.
	 */
	MEDIAUTILS_API FString Redact(FString InString, const TCHAR* RedactedString);

	/**
	 * Redact a string by replacing it with '-' characters in shipping builds.
	 *
	 * @param InString The string that should be redacted in shipping builds.
	 * @return Redacted string in shipping builds, original string in non shipping builds.
	 */
	MEDIAUTILS_API FString Redact(FString InString);
}
