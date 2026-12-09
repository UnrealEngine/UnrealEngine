// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Subsystems/WorldSubsystem.h"

#include "SequencePlaybackSpectatorNotify.generated.h"

class APlayerController;

/**
 * Per-world notification bridge for standalone GameplayCapture sequence playback.
 *
 * Lives in GameplayCaptureInterfaces so a standalone-playback spectator Blueprint in plugin
 * content can drive playback without referencing the GameplayCaptureCore plugin (stripped in Shipping). The spectator
 * BP fetches this subsystem and calls the BlueprintCallable Notify* functions; UGameplayCaptureTimelineSubsystem subscribes
 * to the multicast delegates and arms/disarms/holds in response. 
 */
UCLASS(MinimalAPI)
class USequencePlaybackSpectatorNotify : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Only create this subsystem in the GameplayCapture standalone-playback workflow, i.e. when launched with
	 * -AssetBridge. Mirrors UE::AssetBridge::IsEnabled() (a cached cmd-line check) without taking an AssetBridge
	 * dependency on this low-level interfaces module.
	 */
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override
	{
		static const bool bAssetBridgeEnabled = FParse::Param(FCommandLine::Get(), TEXT("AssetBridge"));
		return bAssetBridgeEnabled && Super::ShouldCreateSubsystem(Outer);
	}

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnSequenceSpectatorPlaybackChanged, APlayerController* /*Spectator*/);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnSequenceTimelineScrubActiveChanged, APlayerController* /*Spectator*/, bool /*bScrubActive*/);

	/** Fired when the spectator begins / ends standalone playback; subscribers arm / disarm the timeline. */
	FOnSequenceSpectatorPlaybackChanged OnSpectatorBeganPlayback;
	FOnSequenceSpectatorPlaybackChanged OnSpectatorEndedPlayback;

	/** Fired on live timeline drag-scrub begin (true) / end (false); subscribers hold / resume the player. */
	FOnSequenceTimelineScrubActiveChanged OnTimelineScrubActiveChanged;

	/** [Blueprint] Call once from the spectator's BeginPlay graph, after it has finished setting itself up. */
	UFUNCTION(BlueprintCallable, Category = "GameplayCapture|SequencePlayback")
	void NotifySpectatorBeganPlayback(APlayerController* Spectator) { OnSpectatorBeganPlayback.Broadcast(Spectator); }

	/** [Blueprint] Call from the spectator's EndPlay graph. */
	UFUNCTION(BlueprintCallable, Category = "GameplayCapture|SequencePlayback")
	void NotifySpectatorEndedPlayback(APlayerController* Spectator) { OnSpectatorEndedPlayback.Broadcast(Spectator); }

	/** [Blueprint] Call on live timeline drag-scrub begin (true) and end (false). */
	UFUNCTION(BlueprintCallable, Category = "GameplayCapture|SequencePlayback")
	void NotifyTimelineScrubActiveChanged(APlayerController* Spectator, bool bScrubActive) { OnTimelineScrubActiveChanged.Broadcast(Spectator, bScrubActive); }
};
