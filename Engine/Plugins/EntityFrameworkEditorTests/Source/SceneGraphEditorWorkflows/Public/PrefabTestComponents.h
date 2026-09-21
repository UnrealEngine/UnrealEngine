// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"
#include "VerseTagInstanceContainer.h"
#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"

#include "SceneGraphEditorWorkflows.prefab_test_component.gen.h"
#include "SceneGraphEditorWorkflows.hidden_in_editor_prefab_test_component.gen.h"
#include "SceneGraphEditorWorkflows.tag_paste_test_component.gen.h"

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

} // verse
