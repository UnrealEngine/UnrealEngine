// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/NotNull.h"
#include "Modules/ModuleInterface.h"

#define UE_API CHARACTEREDITTOOLS_API

class ICharacterTattooBuilderEditorServices;
class UCharacterMaterialEditConfig;

#if WITH_EDITOR

/** Editor services available to runtime config lifecycle hooks without editor-module dependencies. */
class ICharacterEditToolsEditorModule : public IModuleInterface
{
public:
	UE_API static ICharacterEditToolsEditorModule* Get();

	/** Creates the material config's editor-only property hierarchy if missing. */
	virtual void InitializeHierarchy(TNotNull<UCharacterMaterialEditConfig*> Config) const = 0;

	/** The editor-only Tattoo Builder services, or null when the editor module provides none; callers use ICharacterTattooBuilderEditorServices::Get(). */
	UE_API virtual const ICharacterTattooBuilderEditorServices* GetTattooBuilderServices() const;

protected:
	UE_API static void SetEditorModule(ICharacterEditToolsEditorModule* Module);
};
#endif

#undef UE_API
