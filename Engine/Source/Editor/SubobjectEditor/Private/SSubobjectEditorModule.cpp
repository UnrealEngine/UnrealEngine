// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubobjectEditorModule.h"

#include "Elements/Component/ComponentElementSubobjectEditorCommonActionsCustomization.h"
#include "Elements/Framework/TypedElementCommonActions.h"
#include "Modules/ModuleManager.h"
#include "SSubobjectBlueprintEditor.h"
#include "SubobjectEditorBridge.h"

namespace UE::SubobjectEditor::Private
{

class FSubobjectEditorBridgeImpl final : public ISubobjectEditorBridge
{
public:
	virtual TSharedRef<SSubobjectBlueprintEditor> CreateSubobjectBlueprintEditor(const FSubobjectBlueprintEditorArgs& InArgs) const override
	{
		return SNew(SSubobjectBlueprintEditor)
			.ObjectContext(InArgs.ObjectContext)
			.PreviewActor(InArgs.PreviewActor)
			.AllowEditing(InArgs.AllowEditing)
			.HideComponentClassCombo(InArgs.HideComponentClassCombo)
			.OnSelectionUpdated(InArgs.OnSelectionUpdated)
			.OnItemDoubleClicked(InArgs.OnItemDoubleClicked)
			.OnHighlightPropertyInDetailsView(InArgs.OnHighlightPropertyInDetailsView)
			.SubobjectClassListFilters(InArgs.SubobjectClassListFilters)
			.SCSEditorUICustomization(InArgs.SCSEditorUICustomization);
	}

	virtual TUniquePtr<FTypedElementCommonActionsCustomization> CreateComponentElementCommonActionsCustomization(const TSharedPtr<SSubobjectEditor>& InSubobjectEditor) const override
	{
		TUniquePtr<FComponentElementSubobjectEditorCommonActionsCustomization> Customization = MakeUnique<FComponentElementSubobjectEditorCommonActionsCustomization>();
		Customization->SetSubobjectEditor(InSubobjectEditor);
		return Customization;
	}

	virtual void BuildComponentEventsSection(FMenuBuilder& Menu, UBlueprint* Blueprint, UClass* SelectedClass, FCanExecuteAction CanExecuteActionDelegate, FGetSelectedObjectsDelegate GetSelectedObjectsDelegate) const override
	{
		SSubobjectBlueprintEditor::BuildMenuEventsSection(Menu, Blueprint, SelectedClass, CanExecuteActionDelegate, GetSelectedObjectsDelegate);
	}
};

static FSubobjectEditorBridgeImpl GSubobjectEditorBridgeImpl;

} // namespace UE::SubobjectEditor::Private

void FSubobjectEditorModule::StartupModule()
{
	SetSubobjectEditorBridge(&UE::SubobjectEditor::Private::GSubobjectEditorBridgeImpl);
}

void FSubobjectEditorModule::ShutdownModule()
{
	SetSubobjectEditorBridge(nullptr);
}

IMPLEMENT_MODULE(FSubobjectEditorModule, SubobjectEditor)
