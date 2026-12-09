// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"

#include "GameplayCaptureBindingMetadata.generated.h"

/** Various Sequence Categories that a recorded binding could belong to */
UENUM()
enum class EGameplayCaptureSequenceCategory : uint8
{
	Actor,
	FX,
	/** The binding is not filed under a category. For bindings that only carry other metadata, such as the display name of a component binding. */
	None,
};

/** Metadata stamped onto a binding as a decoration during recording, in order to recover info about that binding during import */
UCLASS(MinimalAPI)
class UGameplayCaptureBindingMetadata : public UObject
{
	GENERATED_BODY()

public:
	/** The category this binding belongs to. None when the binding is not filed under a category. */
	UPROPERTY()
	EGameplayCaptureSequenceCategory SequenceCategory = EGameplayCaptureSequenceCategory::Actor;

	/** The desired display name for this binding. Empty when none was chosen. */
	UPROPERTY()
	FString DisplayName;
};

/** Binding Metadata specific to actor bindings */
UCLASS(MinimalAPI)
class UGameplayCaptureActorBindingMetadata : public UGameplayCaptureBindingMetadata
{
	GENERATED_BODY()

public:
	/** The class of the bound object */
	UPROPERTY()
	FSoftClassPath BoundObjectClass;

	/** True if this binding represents a player controlled character */
	UPROPERTY()
	bool bIsPlayerControlledCharacter = false;
};

/** A span of frames of a recorded binding, in the tick resolution of the movie scene that holds the binding. */
USTRUCT()
struct FGameplayCaptureFrameSpan
{
	GENERATED_BODY()

	/** The first frame of the span. */
	UPROPERTY()
	int32 StartFrame = 0;

	/** The frame after the last frame of the span. */
	UPROPERTY()
	int32 EndFrame = 0;
};

/** Spans of frames added one recorded sample at a time. Each sample either extends the current span or closes it. */
class FGameplayCaptureFrameSpans
{
public:
	/** Extend the current span to cover Frame, or open a span at Frame if the previous sample closed it. */
	void Extend(int32 Frame)
	{
		if (!bOpen)
		{
			Spans.AddDefaulted_GetRef().StartFrame = Frame;
			bOpen = true;
		}
		Spans.Last().EndFrame = Frame + 1;
	}

	/** Close the current span, so that the next Extend opens another. */
	void Close() { bOpen = false; }

	/** The spans so far, in recording order and never overlapping. */
	const TArray<FGameplayCaptureFrameSpan>& GetSpans() const { return Spans; }

private:
	TArray<FGameplayCaptureFrameSpan> Spans;

	/** True if the last span is still being extended. */
	bool bOpen = false;
};

/**
 * Metadata stamped onto the binding of an attached actor or component during recording, marking the frames over which its recorded offset from
 * what it is attached to is to be left out on import. See IRuntimeComponentRecordingPolicy::GetComponentsWithIgnoredAttachOffset.
 */
UCLASS(MinimalAPI)
class UGameplayCaptureAttachOffsetMetadata : public UObject
{
	GENERATED_BODY()

public:
	/** The spans over which the offset is left out, in recording order and never overlapping. */
	UPROPERTY()
	TArray<FGameplayCaptureFrameSpan> IgnoredSpans;
};
