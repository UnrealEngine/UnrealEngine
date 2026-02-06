// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "RewindDebuggerSettings.generated.h"

class URewindDebuggerExtensionSettings;

#define UE_API REWINDDEBUGGER_API

namespace UE::TraceBasedDebuggers
{
enum class ETraceTransportMode : uint8;
}

UENUM()
enum class ERewindDebuggerCameraMode : uint8
{
	Replay UMETA(Tooltip="Replay Recorded Camera"),
	FollowTargetActor UMETA(Tooltip="Follow Target Actor"),
	Disabled UMETA(Tooltip="Disable Camera On Playback"),
};

/**
 * Implements the settings for the Rewind Debugger.
 */
UCLASS(config = EditorPerProjectUserSettings, meta=(DisplayName="Rewind Debugger"))
class URewindDebuggerSettings : public UDeveloperSettings
{
	GENERATED_BODY()
	
public:
	URewindDebuggerSettings();

#if WITH_EDITOR
	virtual FText GetSectionText() const override;
	virtual FText GetSectionDescription() const override;
#endif

	virtual FName GetCategoryName() const override;

	/** Returns the configured transport mode for the provided target type
	 * @param InTargetType Build target type to evaluate
	 */
	UE_API UE::TraceBasedDebuggers::ETraceTransportMode GetTransportModeForTargetType(EBuildTargetType InTargetType) const;

	/** Sets a specific transport mode for the provided target type
	 * @param InTargetType Build target type to evaluate
	 * @param InTransportMode New transport mode to use for the provided target
	 */
	UE_API void SetTransportModeForTargetType(EBuildTargetType InTargetType, UE::TraceBasedDebuggers::ETraceTransportMode InTransportMode);

	/** Rewind Debugger Playback Camera Mode */
	UPROPERTY(EditAnywhere, Config, Category = Camera)
	ERewindDebuggerCameraMode CameraMode;
	
	/** If enabled, automatically detach player control when PIE is paused */
	UPROPERTY(EditAnywhere, Config, Category = Other)
	bool bShouldAutoEject;
	
	/** If enabled, start recording information at the start of PIE */
	UPROPERTY(EditAnywhere, Config, Category = Other)
	bool bShouldAutoRecordOnPIE;
	
	/** Playback speed multiplier */
	UPROPERTY(EditAnywhere, Config, Category = Other)
	float PlaybackRate = 1.0;

	/** If enabled, show empty tracks on Rewind Debugger Timeline*/
	UPROPERTY(EditAnywhere, Config, Category = Filters)
	bool bShowEmptyObjectTracks;
	
	/** The track types listed here will be hidden from the track tree view */
	UPROPERTY(EditAnywhere, Config, Category = Filters)
	TArray<FName> HiddenTrackTypes;

	
	/** Currently selected target actor's name */
	UPROPERTY(Config)
	FString DebugTargetActor;
	
	/** Get Mutable CDO of URewindDebuggerSettings */
	UE_API static URewindDebuggerSettings & Get();

private:
	/** Default Data Transport for Game Servers - Used to change the transport mode for the trace data. This is not saved in the config by design */
	UPROPERTY(EditAnywhere, Category = Connection)
	UE::TraceBasedDebuggers::ETraceTransportMode GameServerDataTransportMode;

	/** Default Data Transport for Game Clients - Used to change the transport mode for the trace data. This is not saved in the config by design */
	UPROPERTY(EditAnywhere, Category = Connection)
	UE::TraceBasedDebuggers::ETraceTransportMode GameClientDataTransportMode;
};

#undef UE_API