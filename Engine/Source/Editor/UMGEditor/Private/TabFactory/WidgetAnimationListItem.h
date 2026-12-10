// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/WidgetAnimation.h"
#include "UObject/StrongObjectPtr.h"

/** An entry of the animation list of the widget blueprint editor. */
struct FWidgetAnimationListItem
{
	FWidgetAnimationListItem(UWidgetAnimation* InAnimation, bool bInRenameRequestPending = false, bool bInNewAnimation = false)
		: Animation(InAnimation)
		, bRenameRequestPending(bInRenameRequestPending)
		, bNewAnimation(bInNewAnimation)
	{
		if (bNewAnimation)
		{
			PendingNewAnimation.Reset(InAnimation);
		}
	}

	/** Called once a new animation has been added to the blueprint, which keeps it alive from then on. */
	void MarkNewAnimationAdded()
	{
		bNewAnimation = false;
		PendingNewAnimation.Reset();
	}

	UWidgetAnimation* Animation;
	bool bRenameRequestPending;
	bool bNewAnimation;

private:
	/**
	 * A new (or duplicated) animation is not referenced by the blueprint until its name is committed.
	 * Keep it alive until then so a garbage collection in the meantime cannot leave Animation dangling.
	 */
	TStrongObjectPtr<UWidgetAnimation> PendingNewAnimation;
};
