// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigEditor/IKRigHitProxies.h"
#include "GenericPlatform/ICursor.h"

IMPLEMENT_HIT_PROXY(HIKRigEditorBoneProxy,HHitProxy);
IMPLEMENT_HIT_PROXY(HIKRigEditorGoalProxy,HHitProxy);

HIKRigEditorBoneProxy::HIKRigEditorBoneProxy(const FName& InBoneName)
	: HHitProxy(HPP_World, true)
	, BoneName(InBoneName)
{
}

EMouseCursor::Type HIKRigEditorBoneProxy::GetMouseCursor()
{
	return EMouseCursor::Crosshairs;
}

HIKRigEditorGoalProxy::HIKRigEditorGoalProxy(const FName& InGoalName)
	: HHitProxy(HPP_World, true)
	, GoalName(InGoalName)
{
}

EMouseCursor::Type HIKRigEditorGoalProxy::GetMouseCursor()
{
	return EMouseCursor::Crosshairs;
}

