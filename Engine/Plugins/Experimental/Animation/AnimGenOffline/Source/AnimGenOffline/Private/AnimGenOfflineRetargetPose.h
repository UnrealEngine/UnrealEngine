// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "UObject/NameTypes.h"

class UIKRetargeter;
class UIKRetargeterController;

namespace UE::AnimGenOffline
{
	// Completes an automatic target pose using unambiguous mapped child directions for single bone chains.
	// Descendants are realigned in hierarchy order, while template exclusions retain their offsets.
	void AlignSingleBoneRetargetChains(
		UIKRetargeter& Retargeter,
		const UIKRetargeterController& Controller,
		TConstArrayView<FName> ExcludedBones);
}

