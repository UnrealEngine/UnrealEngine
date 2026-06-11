// Copyright Epic Games, Inc. All Rights Reserved.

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
