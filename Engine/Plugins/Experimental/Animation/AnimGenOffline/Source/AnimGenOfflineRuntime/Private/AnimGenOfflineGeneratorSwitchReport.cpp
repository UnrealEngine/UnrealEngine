// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGenOfflineGeneratorSwitchReport.h"

#include "HAL/Platform.h"
#include "UObject/Class.h"

const TCHAR* LexToString(EAnimGenOfflineSwitchItem Item)
{
	switch (Item)
	{
	case EAnimGenOfflineSwitchItem::AnimDescriptionText:
		return TEXT("anim_description_text");
	case EAnimGenOfflineSwitchItem::AnimDescriptionKeys:
		return TEXT("anim_description_keys");
	case EAnimGenOfflineSwitchItem::MovementSource:
		return TEXT("movement_source");
	case EAnimGenOfflineSwitchItem::PoseTargetKeys:
		return TEXT("pose_target_keys");
	case EAnimGenOfflineSwitchItem::TargetTransformKeys:
		return TEXT("target_transform_keys");
	case EAnimGenOfflineSwitchItem::TargetPoses:
		return TEXT("target_poses");
	case EAnimGenOfflineSwitchItem::TargetTransforms:
		return TEXT("target_transforms");
	default:
		return TEXT("unknown");
	}
}

const TCHAR* LexToString(EAnimGenOfflineSwitchDropReason DropReason)
{
	switch (DropReason)
	{
	case EAnimGenOfflineSwitchDropReason::None:
		return TEXT("none");
	case EAnimGenOfflineSwitchDropReason::NotSupported:
		return TEXT("not_supported");
	case EAnimGenOfflineSwitchDropReason::NoGenerator:
		return TEXT("no_generator");
	case EAnimGenOfflineSwitchDropReason::AdoptedAsText:
		return TEXT("adopted_as_text");
	case EAnimGenOfflineSwitchDropReason::OutsideGrid:
		return TEXT("outside_grid");
	case EAnimGenOfflineSwitchDropReason::SameFrame:
		return TEXT("same_frame");
	case EAnimGenOfflineSwitchDropReason::CharacterMeshChanged:
		return TEXT("character_mesh_changed");
	default:
		return TEXT("unknown");
	}
}

int32 FAnimGenOfflineGeneratorSwitchReport::GetNumDropped() const
{
	int32 NumDropped = 0;
	for (const FAnimGenOfflineSwitchEntry& Entry : Entries)
	{
		if (Entry.DropReason != EAnimGenOfflineSwitchDropReason::None)
		{
			++NumDropped;
		}
	}
	return NumDropped;
}

void FAnimGenOfflineGeneratorSwitchReport::Reset()
{
	PreviousClass.Reset();
	NewClass.Reset();
	Entries.Reset();
}
