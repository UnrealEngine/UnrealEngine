// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ControlRigAssetReference.h"
#include "Templates/Function.h"

class FMenuBuilder;
class USkeleton;

namespace UE::ControlRig
{

/**
 * Builds the contents of a "Bake To Control Rig" submenu: the "Filter Asset By Skeleton" toggle and
 * the Control Rig asset picker it controls.
 *
 * @param OnPicked                Called with the rig the user picks.
 */
void BuildBakeToControlRigPicker(
	FMenuBuilder& SubMenuBuilder,
	USkeleton* Skeleton,
	TFunction<void(const FControlRigAssetSoftReference&)> OnPicked);

} // namespace UE::ControlRig
