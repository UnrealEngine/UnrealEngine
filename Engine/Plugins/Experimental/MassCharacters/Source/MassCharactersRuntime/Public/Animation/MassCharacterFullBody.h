// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/AnimSequenceTransformProviderData.h"
#include "CoreGlobals.h"
#include "Mass/EntityElementTypes.h"

#include "MassCharacterFullBody.generated.h"

/**
 * The single full body animation slot for an entity. Drivers offer a pose through TryWrite and the sink
 * posts the winner. Client side working state.
 */
USTRUCT()
struct FMassCharacterFullBodyFragment : public FMassFragment
{
	GENERATED_BODY()

	/** Pose the winning driver offered this frame. The sink copies this to the ISKM track. */
	UPROPERTY(Transient, NotReplicated)
	FAnimSequenceTrackAutoPlayData AnimData;

	/** Priority of the driver that wrote AnimData. Zero means nothing has claimed the slot this frame. */
	UPROPERTY(Transient, NotReplicated)
	uint8 Priority = 0;

	/** Frame Priority belongs to. A mismatch means the slot is stale and open again. Seeded away from zero so
	 *  a fresh slot does not read as already claimed on frame zero. */
	UPROPERTY(Transient, NotReplicated)
	uint64 FrameWritten = MAX_uint64;

	/** Whether the driver holding the slot wants overlay layers to stand down. */
	UPROPERTY(Transient, NotReplicated)
	bool bSuppressLayers = false;
};

namespace UE::MassCharacters::FullBody
{
	/** Lowest priority a driver can offer. Zero is reserved to mean unclaimed. */
	inline constexpr uint8 MinDriverPriority = 1;

	/** Priority the locomotion baseline writes at. Below every real driver, and written unconditionally. */
	inline constexpr uint8 BaselinePriority = 0;

	/**
	 * Offers Payload for the slot and returns whether it took it. Highest priority wins; equal priorities go
	 * to whoever offered first, so give every driver its own number.
	 */
	inline bool TryWrite(FMassCharacterFullBodyFragment& Slot, const uint8 Priority,
		const FAnimSequenceTrackAutoPlayData& Payload, const bool bSuppressLayers = false)
	{
		const uint64 CurrentFrame = GFrameCounter;

		if (Slot.FrameWritten != CurrentFrame)
		{
			Slot.FrameWritten = CurrentFrame;
			Slot.Priority = 0;
			Slot.bSuppressLayers = false;
		}
		else if (Priority <= Slot.Priority)
		{
			// Claimed by an equal or better offer this frame.
			return false;
		}

		Slot.Priority = Priority;
		Slot.AnimData = Payload;
		Slot.bSuppressLayers = bSuppressLayers;
		return true;
	}

	/** Returns whether anything holds the slot this frame. */
	inline bool IsClaimed(const FMassCharacterFullBodyFragment& Slot)
	{
		return Slot.FrameWritten == GFrameCounter && Slot.Priority >= MinDriverPriority;
	}

	/** Returns whether the slot holder wants overlay layers down. Covers this frame and the previous one. */
	inline bool AreLayersSuppressed(const FMassCharacterFullBodyFragment& Slot)
	{
		const uint64 CurrentFrame = GFrameCounter;

		// An unwritten slot sits above any real frame, so the order check guards the subtraction.
		return Slot.bSuppressLayers
			&& CurrentFrame >= Slot.FrameWritten
			&& (CurrentFrame - Slot.FrameWritten) <= 1u;
	}
}
