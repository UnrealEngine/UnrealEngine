// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/DecoratorWidgetConstructor.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"

#include "TedsHoverDecoratorWidget.generated.h"

/** Registers FTedsHoverDecorator. */
UCLASS()
class UTedsHoverDecoratorFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual ~UTedsHoverDecoratorFactory() override = default;

	virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

/** Decorator for widget rows with FTedsTrackHoverTag, keeps FTedsWidgetHoveredTag on the row while the mouse is over the widget. */
USTRUCT()
struct FTedsHoverDecorator : public FTedsDecoratorWidgetConstructor
{
	GENERATED_BODY()

public:
	FTedsHoverDecorator();
	virtual ~FTedsHoverDecorator() override = default;

	virtual TSharedPtr<SWidget> CreateDecoratorWidget(
		TSharedPtr<SWidget> InChildWidget,
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle DataRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
