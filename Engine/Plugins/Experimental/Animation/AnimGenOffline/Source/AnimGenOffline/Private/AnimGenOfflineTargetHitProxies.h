// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimGenOfflineGeneratorSection.h"
#include "GenericPlatform/ICursor.h"
#include "HitProxies.h"
#include "Misc/FrameNumber.h"
#include "UObject/WeakObjectPtr.h"

namespace UE::AnimGenOffline
{
	// Shared payload of the target hit proxies: the owning section and the keyframe's stable KeyTick,
	// which unlike an array index survives reconciles reordering the stored keyframes.
	struct HAnimGenTargetProxyBase : HHitProxy
	{
		DECLARE_HIT_PROXY();

		TWeakObjectPtr<UAnimGenOfflineGeneratorSection> Section;
		FFrameNumber KeyTick;

		HAnimGenTargetProxyBase(UAnimGenOfflineGeneratorSection* InSection, FFrameNumber InKeyTick)
			: HHitProxy(HPP_Foreground)
			, Section(InSection)
			, KeyTick(InKeyTick)
		{
		}

		virtual EMouseCursor::Type GetMouseCursor() override
		{
			return EMouseCursor::Crosshairs;
		}
	};

	// Viewport hit proxy for one target-transform marker, selecting it for the transform gizmo on click.
	struct HAnimGenTargetTransformProxy : HAnimGenTargetProxyBase
	{
		DECLARE_HIT_PROXY();

		using HAnimGenTargetProxyBase::HAnimGenTargetProxyBase;
	};

	// Viewport hit proxy for a captured pose or one of its effector markers.
	struct HAnimGenTargetPoseProxy : HAnimGenTargetProxyBase
	{
		DECLARE_HIT_PROXY();

		EAnimGenOfflineEffector Effector;

		HAnimGenTargetPoseProxy(UAnimGenOfflineGeneratorSection* InSection, FFrameNumber InKeyTick,
			EAnimGenOfflineEffector InEffector = EAnimGenOfflineEffector::None)
			: HAnimGenTargetProxyBase(InSection, InKeyTick)
			, Effector(InEffector)
		{
		}
	};
} // namespace UE::AnimGenOffline
