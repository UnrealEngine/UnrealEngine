// Copyright Epic Games, Inc. All Rights Reserved.

#include "IVREditorProvider.h"

namespace
{
	IVREditorProvider* GVREditorProvider = nullptr;
}

void SetVREditorProvider(IVREditorProvider* InProvider)
{
	GVREditorProvider = InProvider;
}

IVREditorProvider* GetVREditorProvider()
{
	return GVREditorProvider;
}
