// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Math/Color.h"
#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"

class IAudioPropertiesDetailsInjector;
struct FAssetData;
class FAudioPropertiesSheetBuilderInstantiator;
class FAudioPropertiesSheetInheritanceTreeInstantiator;
class FAudioPropertiesDetailsInjectorBuilder;

namespace AudioPropertiesEditorModule
{
	inline constexpr FColor AssetColor = FColor(201, 29, 85);
}

class FAudioPropertiesEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	//Opens the property sheet editor of InSheet, or brings it up when it is already open
	void OpenPropertySheetTreeView(const FAssetData& InSheet);

	//Opens the property sheet builder with InSource as the source object, which is the parent when InSource is a sheet
	void OpenPropertySheetBuilder(const FAssetData& InSource);

private:
	TSharedPtr<FAudioPropertiesSheetBuilderInstantiator> PropertiesSheetBuilder = nullptr;

	TSharedPtr<FAudioPropertiesSheetInheritanceTreeInstantiator> InheritanceTreeInstantiator = nullptr;

	TSharedPtr<FAudioPropertiesDetailsInjectorBuilder> DetailsInjectorBuilder = nullptr;
};