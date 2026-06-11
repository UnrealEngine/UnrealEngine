// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/OutlinerEntityIconWidget.h"

#include "Columns/EntityIdentificationColumns.h"
#include "DetailsItemStatusWidgetBuilder.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Entity.h"
#include "SceneGraphEditorUtil.h"
#include "TransformEntityComponent.h"
#include "Widgets/Images/SLayeredImage.h"
#include "Widgets/OutlinerIconWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutlinerEntityIconWidget)

#define LOCTEXT_NAMESPACE "OutlinerEntityIconWidget"

void UOutlinerEntityIconWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorageUi.RegisterWidgetFactory<FOutlinerEntityIconWidgetConstructor>(
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", "Icon").GeneratePurposeID()),
		TColumn<FEntityTag>() && (TColumn<FTypedElementClassTypeInfoColumn>() || TColumn<FTypedElementScriptStructTypeInfoColumn>()));
}

FOutlinerEntityIconWidgetConstructor::FOutlinerEntityIconWidgetConstructor(const UScriptStruct* InTypeInfo)
	: Super(InTypeInfo)
{
}

struct FOutlinerEntityIconWidgetLogic : public FOutlinerIconWidgetLogic
{
	virtual EOverriddenState GetOverriddenState(const UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle Row) const override
	{
		const FEntityUserFacingOverrideColumn* Column = Storage.GetColumn<FEntityUserFacingOverrideColumn>(Row);
		return Column ? Column->UserFacingOverriddenState : EOverriddenState::NoOverrides;
	}
};

const FOutlinerIconWidgetLogic& FOutlinerEntityIconWidgetConstructor::GetLogic() const
{
	static FOutlinerEntityIconWidgetLogic Logic;
	return Logic;
}

#undef LOCTEXT_NAMESPACE
