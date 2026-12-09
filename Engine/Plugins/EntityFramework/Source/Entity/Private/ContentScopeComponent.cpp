// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ContentScopeComponent.h"
#include "Entity.h"
#include "EntityVerseEngineSubsystem.h"
#include "Templates/SharedPointer.h"
#include "Utils/ContentScopeRepository.h"

#include "SceneGraph.content_scope_component.gen.ipp"

namespace verse
{
CONTENT_SCOPE_COMPONENT_IMPL()

TSharedPtr<FContentScope> content_scope_component::StartContentScope()
{
	TSharedPtr<FContentScope> ContentScope = nullptr;

	UContentScopeRepository* Repository = UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository();
	check(Repository);

	// See if we already have a registered content scope
	if (const TSharedRef<verse::FContentScope>* FoundContentScope = Repository->Repository.Find(GetEntity()))
	{
		if (FoundContentScope->Get().ShouldExecuteCodeWithThisScope())
		{
			ContentScope = FoundContentScope->ToSharedPtr();
		}
	}

	// If we didn't find a usable content scope, create and register a new one
	if (!ContentScope.IsValid())
	{
		ContentScope = verse::MakeContentScope(GetEntity());
		ContentScope->SetOwner(GetEntity());
		Repository->Repository.Add(GetEntity(), ContentScope.ToSharedRef());
	}

	return ContentScope;
}

void content_scope_component::TerminateContentScope()
{
	if (UContentScopeRepository* Repository = UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository())
	{
		Repository->Unregister(GetEntity());
	}
}

}