// Copyright Epic Games, Inc. All Rights Reserved.

#include "RemoteControl/AvaSceneStateRCEventBehaviorNode.h"
#include "RemoteControl/AvaSceneStateRCEventBehavior.h"
#include "SceneStateEventUtils.h"
#include "StructUtils/UserDefinedStruct.h"

#define LOCTEXT_NAMESPACE "AvaSceneStateRCEventBehaviorNode"

UAvaSceneStateRCEventBehaviorNode::UAvaSceneStateRCEventBehaviorNode()
{
	DisplayName = LOCTEXT("DisplayName", "Broadcast Event");
	BehaviorDescription = LOCTEXT("Description", "Broadcasts a defined event after applying the actions");
}

bool UAvaSceneStateRCEventBehaviorNode::Execute(URCBehaviour* InBehavior) const
{
	return true;
}

bool UAvaSceneStateRCEventBehaviorNode::IsSupported(URCBehaviour* InBehavior) const
{
	return InBehavior && InBehavior->IsA<UAvaSceneStateRCEventBehavior>();
}

void UAvaSceneStateRCEventBehaviorNode::OnPassed(URCBehaviour* InBehavior) const
{
	UE::SceneState::BroadcastEvent(Event);
}

UClass* UAvaSceneStateRCEventBehaviorNode::GetBehaviourClass() const
{
	return UAvaSceneStateRCEventBehavior::StaticClass();
}

#undef LOCTEXT_NAMESPACE
