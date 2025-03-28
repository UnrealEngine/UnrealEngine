// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MetasoundBuilderBase.h"
#include "MusicEnvironmentMetronome.h"
#include "UObject/Object.h"

#include "HarmonixMusicEnvironmentMetronome.generated.h"

class UAudioComponent;
class UMetaSoundSourceBuilder;
class UMusicClockComponent;
class UMidiFile;
class UWorld;
class AActor;

/**
 * Implementation of the generic MusicEnvironmentSubsystem's metronome interface. So that subsystem
 * can create metronomes based on the Harmonix tech.
 */
UCLASS()
class HARMONIXMETASOUND_API UHarmonixMusicEnvironmentMetronome : public UObject, public IMusicEnvironmentMetronome
{
	GENERATED_BODY()
	
public:
	virtual bool Initialize(UWorld* InWorld) override;
	virtual void Tick(float DeltaSecs) override;
	virtual void Start(double FromSeconds = 0.0) override;
	virtual void Seek(double ToSeconds) override;
	virtual void Stop() override;
	virtual void Pause() override;
	virtual void Resume() override;

	virtual float GetCurrentTempo() const override;
	virtual float GetCurrentVolume() const override;
	virtual float GetCurrentSpeed() const override;
	virtual double GetCurrentPositionSeconds() const override;
	virtual bool IsMuted() const override;

	// vvv BEGIN  IMusicEnvironmentClockSource Implementation vvv
	virtual FMusicalTime GetMusicalTime() const override;
	virtual int32 GetAbsoluteTickPosition() const override;
	virtual FMusicalTime GetMusicalTimeWithSourceSpaceOffset(const FMusicalTime& Offset) const override;
	virtual int32 GetAbsoluteTickPositionWithSourceSpaceOffset(const FMusicalTime& Offset) const override;
	virtual FMusicalTime Quantize(const FMusicalTime& MusicalTime, int32 QuantizationInterval, UFrameBasedMusicMap::EQuantizeDirection Direction = UFrameBasedMusicMap::EQuantizeDirection::Nearest) const override;
	virtual bool CanAuditionInEditor() const override { return true; }
	// ^^^ END IMusicEnvironmentClockSource Implementation ^^^

	virtual void BeginDestroy() override;
	
protected:
	virtual void OnMusicMapSet() override;
	virtual bool OnSetTempo(float Bpm) override;
	virtual void OnSetSpeed(const float Speed) override;
	virtual void OnSetVolume(float InVolume) override;
	virtual void OnSetMuted(bool bNewMuted) override;
	
private:
	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> AudioComponent;
	UPROPERTY(Transient)
	TObjectPtr<UMusicClockComponent> MusicClockComponent;

	UPROPERTY(Transient)
	TObjectPtr<UMidiFile> MidiFile;

	UPROPERTY(Transient)
	TObjectPtr<UMetaSoundSourceBuilder> SourceBuilder;
	UPROPERTY(Transient)
	FMetaSoundBuilderNodeOutputHandle OnPlayNodeOutput;
	UPROPERTY(Transient)
	FMetaSoundBuilderNodeInputHandle OnFinishedNodeInput;
	UPROPERTY(Transient)
	TArray<FMetaSoundBuilderNodeInputHandle> AudioOutNodeInputs;

	bool bMetasoundIsPlaying = false;
	float CurrentTempo = 120.0f;
	float CurrentSpeed = 1.0f;
	bool bIsMuted = false;
	float CurrentVolume = 1.0f;
	FMusicalTime MusicalTimeWhenStarted;
	
	bool BuildAndStartMetasound(UWorld* InWorld);
	bool RebuildMidiFile();
	bool BuildMetasound();
	FMetaSoundBuilderNodeOutputHandle AddGraphInput(const FName& InputName, UMidiFile* MidiFile) const;
	FMetaSoundBuilderNodeOutputHandle AddGraphInput(const FName& InputName, const float Value) const;
	FMetaSoundBuilderNodeOutputHandle AddGraphInput(const FName& InputName, const bool Value) const;
	FMetaSoundBuilderNodeOutputHandle AddGraphInputTrigger(const FName& InputName) const;
	bool SetNodeInputDefault(const FMetaSoundNodeHandle& Node, const FName& InputName, const int32 Value) const;
	bool SetNodeInputDefault(const FMetaSoundNodeHandle& Node, const FName& InputName, const float Value) const;
	bool SetNodeInputDefault(const FMetaSoundNodeHandle& Node, const FName& InputName, const TArray<float>& Values) const;
	bool ConnectGraphInputToNodeInput(const FName& GraphInputName, const FMetaSoundNodeHandle& Node, const FName& NodeInputName) const;
	bool ConnectNodeOutputToGraphOutput(const FMetaSoundNodeHandle& Node, const FName& NodeOutputName, const FName& GraphOutputName) const;
	bool ConnectNodes(const FMetaSoundNodeHandle& SourceNode, const FName& OutName, const FMetaSoundNodeHandle& DestinationNode, const FName& InName) const;
};

