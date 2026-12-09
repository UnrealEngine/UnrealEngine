// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "Entity.h"

#include "SceneGraphEditorWorkflows.field_override_test_component.gen.h"
#include "SceneGraphEditorWorkflows.field_override_test_child_entity.gen.h"
#include "SceneGraphEditorWorkflows.field_override_test_middle_entity.gen.h"
#include "SceneGraphEditorWorkflows.field_override_test_optional_entity.gen.h"
#include "SceneGraphEditorWorkflows.field_override_test_unset_entity.gen.h"
#include "SceneGraphEditorWorkflows.field_override_test_entity.gen.h"

namespace verse
{

class field_override_test_component : public component
{
	FIELD_OVERRIDE_TEST_COMPONENT_DEF()

public:
	TPtr<double> Value;
};

class field_override_test_child_entity : public entity
{
	FIELD_OVERRIDE_TEST_CHILD_ENTITY_DEF()

public:
	TVal<TNonNullPtr<field_override_test_component>> ChildComponent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
};

class field_override_test_middle_entity : public entity
{
	FIELD_OVERRIDE_TEST_MIDDLE_ENTITY_DEF()

public:
	TVal<TNonNullPtr<field_override_test_child_entity>> GrandChild{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
};

class field_override_test_optional_entity : public entity
{
	FIELD_OVERRIDE_TEST_OPTIONAL_ENTITY_DEF()

public:
	TVal<TOptional<TNonNullPtr<entity>>> OptionalChild;
	TVal<TOptional<TNonNullPtr<field_override_test_component>>> OptionalComponent;
};

class field_override_test_unset_entity : public field_override_test_optional_entity
{
	FIELD_OVERRIDE_TEST_UNSET_ENTITY_DEF()
};

class field_override_test_entity : public entity
{
	FIELD_OVERRIDE_TEST_ENTITY_DEF()

public:
	TVal<TNonNullPtr<field_override_test_child_entity>> OverriddenChild{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<field_override_test_child_entity>> DefaultChild{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<field_override_test_middle_entity>> OverriddenMiddle{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<field_override_test_middle_entity>> DefaultMiddle{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<field_override_test_optional_entity>> UnsetChild{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
};

} // verse
