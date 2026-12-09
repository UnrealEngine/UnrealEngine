// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "UObject/ObjectMacros.h"

#include "PrefabViewportWidget.generated.h"

class UScriptStruct;

/**
 * Registers the built-in viewport of the Entity Prefab Editor against the "PrefabEditor.Viewport" purpose.
 */
UCLASS()
class UPrefabViewportWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual ~UPrefabViewportWidgetFactory() override = default;

	virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

/**
 * Creates the Entity Prefab Editor's own SEntityPrefabViewport for the "PrefabEditor.Viewport" purpose.
 *
 * This constructor is the one place that bridges the purpose's column contract and the concrete viewport widget: it
 * reads the context columns off the widget row to build the viewport, and then adds a capability column for each thing
 * that viewport can do, with the delegates bound to the widget's public API. 
 */
USTRUCT()
struct FPrefabViewportWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FPrefabViewportWidgetConstructor();
	explicit FPrefabViewportWidgetConstructor(const UScriptStruct* TypeInfo);
	virtual ~FPrefabViewportWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
