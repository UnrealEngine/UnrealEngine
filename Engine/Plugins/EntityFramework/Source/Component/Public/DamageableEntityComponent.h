// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"

#include "SceneGraph.damageable_component.gen.h"

namespace verse {

class damageable_component : public component
{
	DAMAGEABLE_COMPONENT_DEF();

public:

	COMPONENT_API virtual void Damage(double Amount);

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnDamaged, double)
	FOnDamaged OnDamagedNativeEvent;

protected:
	COMPONENT_API void DispatchDamagedEvent(double Amount);

	TVal<TInterfaceInstance<verse::listenable>> DamagedEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
};

} // verse
