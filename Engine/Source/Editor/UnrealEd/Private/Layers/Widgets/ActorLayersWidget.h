// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "ActorLayersWidget.generated.h"


// Widget to show the layers an actor belongs to
USTRUCT()
struct FActorLayersWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FActorLayersWidgetConstructor();
	~FActorLayersWidgetConstructor() override = default;
	
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};