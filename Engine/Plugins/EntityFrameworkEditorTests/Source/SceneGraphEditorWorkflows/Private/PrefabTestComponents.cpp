// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PrefabTestComponents.h"

#include "SceneGraphEditorWorkflows.prefab_test_component.gen.ipp"
#include "SceneGraphEditorWorkflows.hidden_in_editor_prefab_test_component.gen.ipp"
#include "SceneGraphEditorWorkflows.tag_paste_test_component.gen.ipp"
#include "SceneGraphEditorWorkflows.lifecycle_counting_test_component.gen.ipp"

namespace verse
{

PREFAB_TEST_COMPONENT_IMPL()

HIDDEN_IN_EDITOR_PREFAB_TEST_COMPONENT_IMPL()

TAG_PASTE_TEST_COMPONENT_IMPL()

LIFECYCLE_COUNTING_TEST_COMPONENT_IMPL()

int32 lifecycle_counting_test_component::InitializedCount = 0;
int32 lifecycle_counting_test_component::UninitializingCount = 0;
int32 lifecycle_counting_test_component::AddedToSceneCount = 0;
int32 lifecycle_counting_test_component::RemovingFromSceneCount = 0;

void lifecycle_counting_test_component::ResetCounters()
{
	InitializedCount = 0;
	UninitializingCount = 0;
	AddedToSceneCount = 0;
	RemovingFromSceneCount = 0;
}

void lifecycle_counting_test_component::OnInitializedInternal()
{
	Super::OnInitializedInternal();
	++InitializedCount;
}

void lifecycle_counting_test_component::OnUninitializingInternal()
{
	++UninitializingCount;
	Super::OnUninitializingInternal();
}

void lifecycle_counting_test_component::OnAddedToSceneInternal()
{
	Super::OnAddedToSceneInternal();
	++AddedToSceneCount;
}

void lifecycle_counting_test_component::OnRemovingFromSceneInternal()
{
	++RemovingFromSceneCount;
	Super::OnRemovingFromSceneInternal();
}

} // verse
