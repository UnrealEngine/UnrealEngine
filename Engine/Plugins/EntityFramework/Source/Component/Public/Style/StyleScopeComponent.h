// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "VerseType.h"

#include "SceneGraph.style_scope_component.gen.h"

namespace verse
{

class style_scope_component : public component
{
	STYLE_SCOPE_COMPONENT_DEF()

public:
	verse::TPtr<TArray<verse::castable_type>> EscapeStyleTypes;
};

} // namespace verse
