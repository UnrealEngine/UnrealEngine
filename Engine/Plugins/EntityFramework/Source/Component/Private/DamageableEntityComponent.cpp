// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DamageableEntityComponent.h"
#include "VerseEvent.h"
#include "SceneGraph.damageable_component.gen.ipp"

namespace verse {

DAMAGEABLE_COMPONENT_IMPL()

void damageable_component::Damage(double Amount)
{
	OnDamagedNativeEvent.Broadcast(Amount);
	DispatchDamagedEvent(Amount);
}

void damageable_component::DispatchDamagedEvent(double Amount)
{
	if (verse::subscribable_event_intrnl* Event = Cast<verse::subscribable_event_intrnl>(DamagedEvent.Get().GetObject().Get()))
	{
		Event->Signal(FVerseValue(Amount));
	}
}

}
