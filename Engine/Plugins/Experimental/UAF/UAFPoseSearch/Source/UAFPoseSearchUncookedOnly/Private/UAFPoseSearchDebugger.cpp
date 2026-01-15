// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFPoseSearchDebugger.h"

#include "Component/AnimNextComponent.h"

namespace UE::PoseSearch
{

FName FUAFDebuggerTrackCreator::GetTargetTypeNameInternal() const
{
	return UUAFComponent::StaticClass()->GetFName();
} 
}
