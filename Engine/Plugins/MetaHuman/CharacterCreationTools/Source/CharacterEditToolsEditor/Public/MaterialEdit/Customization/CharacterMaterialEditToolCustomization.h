// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Templates/SharedPointer.h"

// PropertyEditor
#include "IDetailCustomization.h"

class IDetailLayoutBuilder;

/**
 * Detail customization for a data-driven material-edit tool's property set. It renders the host-supplied
 * edit struct (an FInstancedStruct) and, for each UV mapping the config declares, replaces the mapping's two
 * scalar rows with a single SCharacterUVColorPicker and collapses the V row. The pairing is config-driven: the config
 * (UCharacterMaterialEditConfig) names each mapping's two channel leaves by path (PropertyU/PropertyV), which
 * this customization matches against each leaf's dot-path. The config also supplies the swatch texture and
 * localizable row label. Layout follows the config's property hierarchy when available, otherwise Category
 * metadata, so this customization stays host-agnostic.
 *
 * Provided by CharacterEditToolsEditor; a host editor module registers it against its concrete tool
 * property-set class via FPropertyEditorModule::RegisterCustomClassLayout.
 */
class FCharacterMaterialEditToolCustomization : public IDetailCustomization
{
public:
	/** Factory for FPropertyEditorModule::RegisterCustomClassLayout. */
	CHARACTEREDITTOOLSEDITOR_API static TSharedRef<IDetailCustomization> MakeInstance();

	//~Begin IDetailCustomization interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	//~End IDetailCustomization interface
};
