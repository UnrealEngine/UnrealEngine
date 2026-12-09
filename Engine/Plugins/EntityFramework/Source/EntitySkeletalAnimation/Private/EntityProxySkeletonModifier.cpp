// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityProxySkeletonModifier.h"

#include "SceneGraph.proxy_skeleton_modifier_base.gen.ipp"
#include "SceneGraph.proxy_skeleton_modifier.gen.ipp"
#include "EntitySkeletalAnimation.h"
#include "IEntitySkeletonModifierImplInterface.h"
#include "VerseValue.h"

namespace verse
{

PROXY_SKELETON_MODIFIER_IMPL()

bool proxy_skeleton_modifier::TryCreateModifier()
{
	// Ready once on an entity. An unresolved source is fine: ref pose until the source appears.
	if (GetEntity() == nullptr)
	{
		return false;
	}

	if (!GetMassEntityHandle().IsValid())
	{
		if (const IEntitySkeletonModifierImplInterface* ImplInterface = skeletal_animation::GetImplForModifier(this))
		{
			ImplInterface->OnModifierCreate(this);
		}
	}

	return GetMassEntityHandle().IsValid();
}

void proxy_skeleton_modifier::OnDestroyModifier()
{
	if (const IEntitySkeletonModifierImplInterface* ImplInterface = skeletal_animation::GetImplForModifier(this))
	{
		ImplInterface->OnModifierDestroy(this);
	}
}

FVerseValue proxy_skeleton_modifier::Evaluate(FVerseValue const& InValue) const
{
	// The skeleton forwarding runs in the UAF system. Native evaluate is a passthrough.
	return InValue;
}

void proxy_skeleton_modifier::OnRep_SourceEntity()
{
	LazyCreate();

	// The source link is wired during stack reconcile. Ask our stacks to re-resolve it.
	InvalidateRelevancyTargets();
}

void proxy_skeleton_modifier::NativeConstructInternal()
{
	// Cache our impl so we dont need to look it up each time (and because it may be invalid at unbind time during GC)
	skeletal_animation::GetImplForModifier(this);

	HandleNativeConstructInternal();
}

}
