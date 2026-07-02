// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorInteractionEditorContext.h"

#include "Misc/AssertionMacros.h"

#if WITH_EDITOR

namespace
{
	IEditorInteractionEditorAccess* GEditorInteractionEditorAccess = nullptr;
}

void IEditorInteractionEditorAccess::Set(IEditorInteractionEditorAccess* InAccess)
{
	GEditorInteractionEditorAccess = InAccess;
}

IEditorInteractionEditorAccess* IEditorInteractionEditorAccess::Get()
{
	return GEditorInteractionEditorAccess;
}

IEditorInteractionEditorAccess* IEditorInteractionEditorAccess::GetChecked()
{
	check(GEditorInteractionEditorAccess);
	return GEditorInteractionEditorAccess;
}

#endif // WITH_EDITOR
