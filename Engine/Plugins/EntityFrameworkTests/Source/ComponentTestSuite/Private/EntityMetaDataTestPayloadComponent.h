// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "UObject/ObjectMacros.h"

#include "ComponentTestSuite.entity_metadata_test_payload_component.gen.h"

namespace verse
{

/**
 * A component for the entity metadata tests whose PayloadMode says what it does when its package is saved:
 *   - 4: a component that is a template (a component of a prefab, UObject::IsTemplate) forces itself transient in its own package's save
 *     when not cooking (FObjectSaveOverride::bForceTransient, as content does for objects it owns): the prefab's file does not hold the
 *     component, while the component stays in memory, not transient, for the session;
 *   - any other value (0 by default, 5 in the tests: an edit only): nothing.
 */
class entity_metadata_test_payload_component : public component
{
	ENTITY_METADATA_TEST_PAYLOAD_COMPONENT_DEF();

public:
	virtual void CollectSaveOverrides(FObjectCollectSaveOverridesContext InSaveContext) override;

private:
	TVal<int64> PayloadMode;
};

}
