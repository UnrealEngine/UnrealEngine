// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MediaHelpers.h"

#include "HAL/PlatformProperties.h"
#include "IMediaControls.h"
#include "IMediaEventSink.h"
#include "IMediaModule.h"
#include "IMediaPlayerFactory.h"
#include "IMediaTracks.h"
#include "Math/UnrealMathUtility.h"
#include "UObject/NameTypes.h"


namespace MediaUtils
{
	TArray<FMediaPlayerFactoryPlayability> RankPlayerFactories(
		const IMediaModule& MediaModule,
		const FString& Url,
		const IMediaOptions* Options,
		bool bCollectMessages)
	{
		const FString RunningPlatformName(FPlatformProperties::IniPlatformName());
		const TArray<IMediaPlayerFactory*>& PlayerFactories = MediaModule.GetPlayerFactories();

		TArray<FMediaPlayerFactoryPlayability> Unranked;
		Unranked.Reserve(PlayerFactories.Num());

		// Full-text names: an FName comparison would order numeric suffixes differently and change which player opens.
		TArray<FString> PlayerNames;
		PlayerNames.Reserve(PlayerFactories.Num());

		for (IMediaPlayerFactory* Factory : PlayerFactories)
		{
			PlayerNames.Add(Factory->GetPlayerName().ToString());

			FMediaPlayerFactoryPlayability& Playability = Unranked.Emplace_GetRef();
			Playability.Factory = Factory;
			Playability.bSupportsRunningPlatform = Factory->SupportsPlatform(RunningPlatformName);

			if (Playability.bSupportsRunningPlatform)
			{
				Playability.ConfidenceScore = FMath::Max(0, Factory->GetPlayabilityConfidenceScore(Url, Options,
					bCollectMessages ? &Playability.Warnings : nullptr,
					bCollectMessages ? &Playability.Errors : nullptr));
			}
		}

		TArray<int32> Order;
		Order.Reserve(Unranked.Num());
		for (int32 Index = 0; Index < Unranked.Num(); ++Index)
		{
			Order.Add(Index);
		}

		Order.StableSort([&Unranked, &PlayerNames](int32 A, int32 B)
		{
			if (Unranked[A].ConfidenceScore == Unranked[B].ConfidenceScore)
			{
				return PlayerNames[A] < PlayerNames[B];
			}
			return Unranked[A].ConfidenceScore > Unranked[B].ConfidenceScore;
		});

		TArray<FMediaPlayerFactoryPlayability> Ranked;
		Ranked.Reserve(Unranked.Num());
		for (int32 Index : Order)
		{
			Ranked.Add(MoveTemp(Unranked[Index]));
		}

		return Ranked;
	}


	FString EventToString(EMediaEvent Event)
	{
		switch (Event)
		{
		case EMediaEvent::MediaBuffering: return TEXT("MediaBuffering");
		case EMediaEvent::MediaBufferingComplete: return TEXT("MediaBufferingComplete");
		case EMediaEvent::MediaClosed: return TEXT("MediaClosed");
		case EMediaEvent::MediaConnecting: return TEXT("MediaConnecting");
		case EMediaEvent::MediaOpened: return TEXT("MediaOpened");
		case EMediaEvent::MediaOpenFailed: return TEXT("MediaOpenFailed");
		case EMediaEvent::PlaybackEndReached: return TEXT("PlaybackEndReached");
		case EMediaEvent::PlaybackResumed: return TEXT("PlaybackResumed");
		case EMediaEvent::PlaybackSuspended: return TEXT("PlaybackSuspended");
		case EMediaEvent::SeekCompleted: return TEXT("SeekCompleted");
		case EMediaEvent::TracksChanged: return TEXT("TracksChanged");
		case EMediaEvent::MetadataChanged: return TEXT("MetadataChanged");

		case EMediaEvent::Internal_PurgeVideoSamplesHint: return TEXT("Internal: PurgeVideoSamplesHint");
		case EMediaEvent::Internal_VideoSamplesAvailable: return TEXT("Internal: VideoSamplesAvailable");
		case EMediaEvent::Internal_VideoSamplesUnavailable: return TEXT("Internal: VideoSamplesUnavailable");
		case EMediaEvent::Internal_AudioSamplesAvailable: return TEXT("Internal: AudioSamplesAvailable");
		case EMediaEvent::Internal_AudioSamplesUnavailable: return TEXT("Internal: AudioSamplesUnavailable");
		case EMediaEvent::Internal_RequestVideoSampleRefresh: return TEXT("Internal: RequestVideoSampleRefresh");


		// no default case; all cases must be implemented!
		}

		return TEXT("Unknown");
	}


	FString StateToString(EMediaState State)
	{
		switch (State)
		{
		case EMediaState::Closed: return TEXT("Closed");
		case EMediaState::Error: return TEXT("Error");
		case EMediaState::Paused: return TEXT("Paused");
		case EMediaState::Playing: return TEXT("Playing");
		case EMediaState::Preparing: return TEXT("Preparing");
		case EMediaState::Stopped: return TEXT("Stopped");

		// no default case; all cases must be implemented!
		}

		return TEXT("Unknown");
	}


	FString TrackTypeToString(EMediaTrackType TrackType)
	{
		switch (TrackType)
		{
		case EMediaTrackType::Audio: return TEXT("Audio");
		case EMediaTrackType::Caption: return TEXT("Caption");
		case EMediaTrackType::Metadata: return TEXT("Metadata");
		case EMediaTrackType::Script: return TEXT("Script");
		case EMediaTrackType::Subtitle: return TEXT("Subtitle");
		case EMediaTrackType::Text: return TEXT("Text");
		case EMediaTrackType::Video: return TEXT("Video");

		// no default case; all cases must be implemented!
		}

		return TEXT("Unknown");
	}


#if UE_BUILD_SHIPPING
	namespace RedactPrivate
	{
		bool IsSchemeChar(TCHAR Char)
		{
			return (Char >= TEXT('a') && Char <= TEXT('z')) || (Char >= TEXT('A') && Char <= TEXT('Z')) || (Char >= TEXT('0') && Char <= TEXT('9'))
				|| Char == TEXT('+') || Char == TEXT('-') || Char == TEXT('.');
		}

		/**
		 * Finds the first URL in a text: a "://" with the scheme characters before it, or a "data:" that does not follow a scheme character.
		 * OutRedactedURL gets a fixed label of a known scheme followed by "...", or only "...". It never contains characters of the text.
		 */
		bool FindFirstURL(const FString& Text, int32& OutStartPos, FString& OutRedactedURL)
		{
			const int32 SeparatorPos = Text.Find(TEXT("://"), ESearchCase::CaseSensitive);
			int32 SchemePos = SeparatorPos;
			while (SchemePos > 0 && IsSchemeChar(Text[SchemePos - 1]))
			{
				--SchemePos;
			}

			int32 DataPos = Text.Find(TEXT("data:"), ESearchCase::IgnoreCase);
			while (DataPos > 0 && IsSchemeChar(Text[DataPos - 1]))
			{
				DataPos = Text.Find(TEXT("data:"), ESearchCase::IgnoreCase, ESearchDir::FromStart, DataPos + 1);
			}

			if (DataPos != INDEX_NONE && (SeparatorPos == INDEX_NONE || DataPos < SchemePos))
			{
				OutStartPos = DataPos;
				OutRedactedURL = TEXT("data:...");
				return true;
			}
			if (SeparatorPos == INDEX_NONE)
			{
				return false;
			}

			static const TCHAR* const KnownSchemes[] = { TEXT("https"), TEXT("http"), TEXT("file"), TEXT("rtsp"), TEXT("rtmp"), TEXT("srt"), TEXT("udp"), TEXT("ftp") };
			const int32 SchemeLen = SeparatorPos - SchemePos;
			OutStartPos = SchemePos;
			OutRedactedURL = TEXT("...");
			for (const TCHAR* Scheme : KnownSchemes)
			{
				if (FCString::Strlen(Scheme) == SchemeLen && FCString::Strnicmp(*Text + SchemePos, Scheme, SchemeLen) == 0)
				{
					OutRedactedURL = FString::Printf(TEXT("%s://..."), Scheme);
					break;
				}
			}
			return true;
		}
	}
#endif


	FString RedactURL(const FString& Url)
	{
#if UE_BUILD_SHIPPING
		// The result is a fixed string, so no part of the input can reach the log. A URL with a known scheme keeps the scheme label.
		if (Url.IsEmpty())
		{
			return Url;
		}

		int32 StartPos = INDEX_NONE;
		FString RedactedURL;
		if (RedactPrivate::FindFirstURL(Url, StartPos, RedactedURL) && StartPos == 0)
		{
			return RedactedURL;
		}
		return TEXT("...");
#else
		return Url;
#endif
	}


	FString RedactURLSubstrings(const FString& Text)
	{
#if UE_BUILD_SHIPPING
		// A URL ends at the first space or '"'. A valid URL cannot contain them unencoded, so a valid URL is always fully redacted,
		// and the message text after the URL is kept. Other whitespace does not end it, because a local file path can contain a tab.
		// A "data:" URL has no "://", so it is found by its scheme.
		auto IsUrlEnd = [](TCHAR Char)
		{
			return Char == TEXT(' ') || Char == TEXT('"');
		};

		// One pass over the text, so the cost is linear also for a text with many URLs.
		const int32 Len = Text.Len();
		FString Result;
		Result.Reserve(Len);
		int32 CopyPos = 0;
		int32 Pos = 0;
		while (Pos < Len)
		{
			int32 PayloadPos = INDEX_NONE;
			if (Text[Pos] == TEXT(':') && Pos + 2 < Len && Text[Pos + 1] == TEXT('/') && Text[Pos + 2] == TEXT('/'))
			{
				PayloadPos = Pos + 3;
			}
			else if (Pos + 5 <= Len && FCString::Strnicmp(*Text + Pos, TEXT("data:"), 5) == 0 && (Pos == 0 || !RedactPrivate::IsSchemeChar(Text[Pos - 1])))
			{
				PayloadPos = Pos + 5;
			}

			if (PayloadPos == INDEX_NONE)
			{
				++Pos;
				continue;
			}

			// Keep the scheme and "://" (or "data:"), and replace the rest of the URL with "...".
			Result.Append(*Text + CopyPos, PayloadPos - CopyPos);
			Result.Append(TEXT("..."));
			Pos = PayloadPos;
			while (Pos < Len && !IsUrlEnd(Text[Pos]))
			{
				++Pos;
			}
			CopyPos = Pos;
		}
		Result.Append(*Text + CopyPos, Len - CopyPos);
		return Result;
#else
		return Text;
#endif
	}


	FString Redact(FString InString, const TCHAR* RedactedString)
	{
#if UE_BUILD_SHIPPING
		InString.Empty();
		InString.Append(RedactedString);
#endif
		return MoveTemp(InString);
	}


	FString Redact(FString InString)
	{
#if UE_BUILD_SHIPPING
		for (int32 Index = 0; Index < InString.Len(); ++Index)
		{
			InString[Index] = '-';
		}
#endif
		return MoveTemp(InString);
	}
}
