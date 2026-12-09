// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "Entity.h"

#include "SceneGraphEditorWorkflows.reference_value_test_entry.gen.h"
#include "SceneGraphEditorWorkflows.reference_value_test_nested_entry.gen.h"
#include "SceneGraphEditorWorkflows.reference_value_test_component.gen.h"
#include "SceneGraphEditorWorkflows.reference_value_test_entity.gen.h"

namespace verse
{

class reference_value_test_entry : public UObject
{
	REFERENCE_VALUE_TEST_ENTRY_DEF()

public:
	TPtr<double> Value;
};

class reference_value_test_nested_entry : public UObject
{
	REFERENCE_VALUE_TEST_NESTED_ENTRY_DEF()

public:
	TVal<TNonNullPtr<reference_value_test_entry>> Child{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
};

class reference_value_test_component : public component
{
	REFERENCE_VALUE_TEST_COMPONENT_DEF()

public:
	TPtr<TArray<TNonNullPtr<reference_value_test_entry>>> Entries;
	TPtr<TArray<TNonNullPtr<reference_value_test_nested_entry>>> NestedEntries;
	TPtr<TArray<TNonNullPtr<entity>>> EntityReferences;
	TVal<TNonNullPtr<reference_value_test_entry>> PairFirst{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<reference_value_test_entry>> PairSecond{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<reference_value_test_entry>> Extracted{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
};

class reference_value_test_entity : public entity
{
	REFERENCE_VALUE_TEST_ENTITY_DEF()

public:
	TVal<TNonNullPtr<reference_value_test_component>> TestComponent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
};

} // verse
