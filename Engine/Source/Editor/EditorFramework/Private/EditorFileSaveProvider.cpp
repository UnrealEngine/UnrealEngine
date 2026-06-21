// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorFileSaveProvider.h"

namespace
{
	IEditorFileSaveProvider* GEditorFileSaveProvider = nullptr;
}

void SetEditorFileSaveProvider(IEditorFileSaveProvider* InProvider)
{
	GEditorFileSaveProvider = InProvider;
}

IEditorFileSaveProvider* GetEditorFileSaveProvider()
{
	return GEditorFileSaveProvider;
}
