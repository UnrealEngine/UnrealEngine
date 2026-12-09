// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "VerseTagInstanceContainer.h"
#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"

#include "SceneGraphEditorWorkflows.prefab_test_component.gen.h"
#include "SceneGraphEditorWorkflows.hidden_in_editor_prefab_test_component.gen.h"
#include "SceneGraphEditorWorkflows.tag_paste_test_component.gen.h"
#include "SceneGraphEditorWorkflows.lifecycle_counting_test_component.gen.h"

namespace verse
{

class prefab_test_component : public component
{
	PREFAB_TEST_COMPONENT_DEF()
};

class hidden_in_editor_prefab_test_component : public component
{
	HIDDEN_IN_EDITOR_PREFAB_TEST_COMPONENT_DEF()
};

class tag_paste_test_component : public component
{
	TAG_PASTE_TEST_COMPONENT_DEF()
};

class lifecycle_counting_test_component : public component
{
	LIFECYCLE_COUNTING_TEST_COMPONENT_DEF()

public:
	static int32 InitializedCount;
	static int32 UninitializingCount;
	static int32 AddedToSceneCount;
	static int32 RemovingFromSceneCount;

	static void ResetCounters();

protected:
	virtual void OnInitializedInternal() override;
	virtual void OnUninitializingInternal() override;
	virtual void OnAddedToSceneInternal() override;
	virtual void OnRemovingFromSceneInternal() override;
};

} // verse
