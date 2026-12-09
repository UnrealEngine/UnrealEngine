// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/DecoratorWidgetConstructor.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"

#include "AccessPreviewDecorators.generated.h"

/**
 * Dims an outliner cell whose widget row has FVerseAccessPreviewMarkedColumn, and follows the name in the label column with the mark label, whose
 * tooltip says why.
 */
USTRUCT()
struct FVerseAccessPreviewMarkDecorator : public FTedsDecoratorWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseAccessPreviewMarkDecorator();

	virtual TSharedPtr<SWidget> CreateDecoratorWidget(
		TSharedPtr<SWidget> InChildWidget,
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		FTedsRowHandle DataRow,
		FTedsRowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};

/** Registers the access preview decorator on outliner cells. Outliners opt in by marking the widget rows of the cells the preview can't see. */
UCLASS()
class UVerseAccessPreviewDecoratorFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};
