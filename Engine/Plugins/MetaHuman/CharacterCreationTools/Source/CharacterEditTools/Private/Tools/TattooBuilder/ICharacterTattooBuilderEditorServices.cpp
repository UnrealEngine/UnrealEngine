// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/ICharacterTattooBuilderEditorServices.h"

#include "ICharacterEditToolsEditorModule.h"

#if WITH_EDITOR
const ICharacterTattooBuilderEditorServices* ICharacterTattooBuilderEditorServices::Get()
{
	const ICharacterEditToolsEditorModule* EditorModule = ICharacterEditToolsEditorModule::Get();
	return EditorModule ? EditorModule->GetTattooBuilderServices() : nullptr;
}
#endif
