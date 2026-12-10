// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/MathFwd.h"

class UObject;

/** IReplicatedMovementHandler: alternative owner of movement replication, can stamp frame and reconcile updates.
 * A plain C++ interface, deliberately not a UINTERFACE: implementers are engine-side systems, so it is not usable from Blueprint.
 * Installed on UWorld rather than per-object, so replicated objects gain no storage and one installer covers every actor and entity in that world.
 * LIFETIME is installer's; must clear before destruction. Cost when nothing installed: one load and branch per replicated object. */
class IReplicatedMovementHandler
{
public:
	virtual ~IReplicatedMovementHandler() = default;

	/** How predicted code on a client touched a replicated object's movement state. */
	enum class EPredictedAccess : uint8
	{
		Read,
		Write,
		/** A write that also created the object, which read as the identity until then, as an entity without a transform component does. */
		Add
	};

	/** How received movement reached the client. */
	enum class EChannel : uint8
	{
		/** The object's own replication, which reads a frame's last state and so outranks a payload copy of that frame. */
		Replication,
		/** A copy another system delivered beside replication, as the Verse <predicts> payload does. */
		Payload
	};

	/** Simulation frame to stamp on Replicated's outgoing movement, or INDEX_NONE for no stamp. The wire sends no stamp as 0, so a frame of 0 also arrives unstamped. */
	virtual int32 GetReplicatedServerFrame(const UObject* Replicated) const
	{
		return INDEX_NONE;
	}

	/** Simulation frame the world's current state is written at, whether or not the handler owns the object being stamped, or INDEX_NONE when there is none. */
	virtual int32 GetCurrentReplicatedServerFrame() const
	{
		return INDEX_NONE;
	}

	/** Claim replicated object's received movement, return true to keep the local state (handler takes reconciliation responsibility); ServerFrame <= 0 means unstamped; pointers are null when the channel does not carry that field, as the scale is for FRepMovement, which has none; angular velocity is radians/s, so convert FRepMovement::AngularVelocity (degrees/s). */
	virtual bool TryConsumeReplicatedMovement(EChannel Channel, UObject* Replicated, int32 ServerFrame, const FVector& Location, const FQuat& Rotation,
		const FVector* Scale, const FVector* LinearVelocity, const FVector* AngularVelocity, const bool* bSleeping, const bool* bSimulatingPhysics)
	{
		return false;
	}

	/**
	 * Client: what Replicated's movement is relative to changed on the server at ServerFrame, and replication has just put the new one in place.
	 * A handler that keeps a history files the change at that frame, not at the one the client heard of it at:
	 * a rewind then reads each frame against what the server had the movement relative to.
	 * The change carries no movement state, which arrives through TryConsumeReplicatedMovement where it changed too.
	 * ServerFrame <= 0 means unstamped.
	 */
	virtual void ConsumeReplicatedDependentChange(UObject* Replicated, int32 ServerFrame)
	{
	}

	/**
	 * Predicted code on a client read or wrote Replicated's movement state through an API only predicted code calls.
	 * A handler that tracks predicted state starts tracking Replicated
	 * so a rewind restores it, and a write marks the frame as the replay's to recompute.
	 * An add is a write too, and a rewind to a frame before it restores the identity.
	 * Replicated is what the handler correlates by: an actor, or an entity's transform component.
	 * Returns an id of the frame the access was tracked at, never 0, or 0 when the handler did not track it.
	 * Every access tracked within one top-level predicted call gets the same id,
	 * and a read of an object whose last tracked access got that id need not be reported again.
	 */
	virtual uint32 TrackPredictedState(UObject* Replicated, EPredictedAccess Access)
	{
		return 0;
	}

	/**
	 * The world pose a client draws Replicated at when that is not where it is simulated, as while a handler fades a correction out of view.
	 * False, the default, when it is drawn where it is simulated, and OutWorld is then not written.
	 * Replicated is what the handler correlates by, as for TrackPredictedState, and need not be an object it tracks.
	 * One that follows a tracked object is drawn with it.
	 * What draws Replicated is not required to ask every frame.
	 * So a handler that starts drawing it away from where it is simulated tells what draws it, as does one that changes or stops that.
	 * For an entity's transform component, that is its render signal.
	 * Game thread.
	 */
	virtual bool GetRenderTransform(const UObject* Replicated, FTransform& OutWorld) const
	{
		return false;
	}
};
