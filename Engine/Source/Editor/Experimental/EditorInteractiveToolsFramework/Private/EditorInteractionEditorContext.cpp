// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
