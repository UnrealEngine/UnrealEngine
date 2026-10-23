// Copyright Epic Games, Inc. All Rights Reserved.

#include "Editor/EditorProviderRegistration.h"

#include "Editor/UnrealEdEditorProviders.h"

namespace UE::Editor
{
	void RegisterEditorProviders()
	{
		RegisterUnrealEdEditorProviders();
	}

	void UnregisterEditorProviders()
	{
		UnregisterUnrealEdEditorProviders();
	}
}
