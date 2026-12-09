// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "Templates/SharedPointer.h"

#include "SceneGraph.content_scope_component.gen.h"

class UContentScopeRepository;

namespace verse
{

class content_scope_component : public component
{
	CONTENT_SCOPE_COMPONENT_DEF()

public:

	ENTITY_API TSharedPtr<FContentScope> StartContentScope();
	ENTITY_API void TerminateContentScope();
};

}
