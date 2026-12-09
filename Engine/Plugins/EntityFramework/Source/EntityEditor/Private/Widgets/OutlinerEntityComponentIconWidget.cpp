// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/OutlinerEntityComponentIconWidget.h"

#include "Columns/EntityIdentificationColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutlinerEntityComponentIconWidget)

#define LOCTEXT_NAMESPACE "OutlinerEntityComponentIconWidget"

void UOutlinerEntityComponentIconWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	// Define custom component icon. The inherited FOutlinerIconWidgetLogic will route the override
	// badge through FUserFacingOverrideColumn instead of the generic FObjectOverrideColumn
	DataStorageUi.RegisterWidgetFactory<FOutlinerEntityComponentIconWidgetConstructor>(
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", "Icon").GeneratePurposeID()),
		TColumn<FEntityComponentTag>() && (TColumn<FTypedElementClassTypeInfoColumn>() || TColumn<FTypedElementScriptStructTypeInfoColumn>()));
}

FOutlinerEntityComponentIconWidgetConstructor::FOutlinerEntityComponentIconWidgetConstructor(const UScriptStruct* InTypeInfo)
	: Super(InTypeInfo)
{
}

struct FOutlinerEntityComponentIconWidgetLogic : public FOutlinerIconWidgetLogic
{
	virtual EOverriddenState GetOverriddenState(const UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle Row) const override
	{
		const FUserFacingOverrideColumn* Column = Storage.GetColumn<FUserFacingOverrideColumn>(Row);
		return Column ? Column->UserFacingOverriddenState : EOverriddenState::NoOverrides;
	}
};

const FOutlinerIconWidgetLogic& FOutlinerEntityComponentIconWidgetConstructor::GetLogic() const
{
	static FOutlinerEntityComponentIconWidgetLogic Logic;
	return Logic;
}

#undef LOCTEXT_NAMESPACE
