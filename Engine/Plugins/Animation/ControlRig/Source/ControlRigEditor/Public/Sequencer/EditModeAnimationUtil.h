// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Math/Transform.h"

class FControlRigInteractionScope;
class UControlRig;
struct FRigControlElement;

namespace UE::ControlRigEditMode
{
	struct FTransformContext;
}

namespace UE::AnimationEditMode
{

/**
 * FControlKeyframeData provides a way of passing the various keyframe parameters a control needs to set / know about.
 * Extend it if necessary to pass in more data to the keyframer.
 */

struct FControlKeyframeData
{
	// Local transform data of the control to be keyed.
	FTransform LocalTransform = FTransform::Identity;

	// Whether this local transform represents a constraint space local transform.
	bool bConstraintSpace = false;
};

/**
 * FControlRigKeyframer enables the storage and application of controls' keyframe data.
 * It stores keyframe data per control (represented as hash values) that can be applied on demand (on mouse release for example)
 * This struct works in conjunction with FControlRigInteractionScope, and captures data from controls currently interacting (whether via the viewport
 * or any other widget that would need to deffer keyframing. 
 */
	
struct FControlRigKeyframer
{
	// Resets the data storage and enable/disable the keyframer.
	void Init(const bool InEnabled);
	
	// Stores the keyframe data for a specific control.
	void Store(const uint32 InControlHash, FControlKeyframeData&& InData);

	// Does the actual work off adding keyframes to the controls currently interacting.
	void Apply(const FControlRigInteractionScope& InInteractionScope, const ControlRigEditMode::FTransformContext& InTransformContext);

	// Updates whatever needs to once the keyframes have been added (updating constraints is one of them).
	void Finalize(UWorld* InWorld);

	// Empties the storage.
	void Reset();

private:
	
	// Storage representing keyframe data per control.
	TMap<uint32, FControlKeyframeData> KeyframeData;

	// Whether the keyframer is enabled or not.
	bool bEnabled = false;
};
	
}
