# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

# Sent to the entity owning a transform_component that is mirrored to an actor, so components can
# contribute an offset between the actor transform and the entity transform. Receivers accumulate
# into the offset carried by the event and must not consume it.
transform_offset_event<native><internal> := class(scene_event):
