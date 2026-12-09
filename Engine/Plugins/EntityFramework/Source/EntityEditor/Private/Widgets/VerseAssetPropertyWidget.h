// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Templates/Function.h"
#include "UObject/ObjectMacros.h"

#include "VerseAssetPropertyWidget.generated.h"

class UStruct;
struct FAssetData;

namespace UE::EntityEditor::VerseAssetPick
{
	// Whether a property takes an asset.
	enum class EVerseAssetMatch : uint8
	{
		NotAccepted,
		// The property accepts the asset, but an access rule refuses it.
		NotAccessible,
		Accepted
	};

	// Whether a property typed BaseType takes the asset row.
	EVerseAssetMatch ResolvePick(const UE::Editor::DataStorage::ICoreProvider& Storage, const UStruct* BaseType, UE::Editor::DataStorage::RowHandle AssetRow, const TFunction<bool(UE::Editor::DataStorage::RowHandle)>& AccessFilter, const TFunction<EVerseAssetMatch(const FAssetData&)>& UnreflectedRule);
} // namespace UE::EntityEditor::VerseAssetPick

// Widget factory to construct the widgets to display for Verse asset properties in the property editor.
UCLASS()
class UVerseAssetPropertyWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

// Property editor cell for Verse asset properties: a thumbnail and a combo button showing the current value, whose menu offers editing or
// clearing the current asset next to the Verse asset value picker (see FVerseAssetValuePickerConstructor below).
USTRUCT()
struct FVerseAssetPropertyWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseAssetPropertyWidgetConstructor();

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};

// Value picker for Verse asset properties: an everything picker with a "Verse Assets" context. Shown for both direct Verse asset properties
// and by the optional property widget for optional Verse asset properties.
USTRUCT()
struct FVerseAssetValuePickerConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseAssetValuePickerConstructor();

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
