// Copyright Epic Games, Inc. All Rights Reserved.

#include "BakeViewUtils.h"

#include "DetailsViewArgs.h"
#include "Editor/Constraints/ViewModels/BakeConstraintsViewModel.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IDetailsView.h"
#include "IStructureDetailsView.h"
#include "ISequencer.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "BakeViewUtils"

namespace UE::ControlRigEditor
{
TSharedRef<SWidget> CreateQuickBakeMenu(const TSharedRef<FBakeConstraintsViewModel>& InViewModel)
{
	constexpr bool bCloseAfterSelection = true;
	FMenuBuilder MenuBuilder(bCloseAfterSelection, nullptr);

	MenuBuilder.BeginSection("QuickBakeSettings", LOCTEXT("QuickBakeSettingsHeader", "Quick Bake Settings"));
	{
		constexpr bool bNoIndent = true;
		MenuBuilder.AddWidget(CreateQuickBakeSettingsView(InViewModel), FText::GetEmpty(), bNoIndent);
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

TSharedRef<SWidget> CreateQuickBakeSettingsView(const TSharedRef<FBakeConstraintsViewModel>& InViewModel)
{
	FStructureDetailsViewArgs StructureViewArgs;
	StructureViewArgs.bShowObjects = true;
	StructureViewArgs.bShowAssets = true;
	StructureViewArgs.bShowClasses = true;
	StructureViewArgs.bShowInterfaces = true;

	FDetailsViewArgs ViewArgs;
	ViewArgs.bAllowSearch = false;
	ViewArgs.bHideSelectionTip = false;
	ViewArgs.bShowObjectLabel = false;

	FPropertyEditorModule& PropertyEditor = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	const TSharedRef<IStructureDetailsView> DetailsView =
		PropertyEditor.CreateStructureDetailView(ViewArgs, StructureViewArgs, TSharedPtr<FStructOnScope>());

	// The bake settings store frames as FrameNumber; show them using the sequencer's frame/timecode display.
	if (const TSharedPtr<ISequencer> Sequencer = InViewModel->GetSequencer().Pin())
	{
		DetailsView->GetDetailsView()->RegisterInstancedCustomPropertyTypeLayout("FrameNumber",
			FOnGetPropertyTypeCustomizationInstance::CreateSP(Sequencer.ToSharedRef(), &ISequencer::MakeFrameNumberDetailsCustomization));
	}

	// Quick Bake always spans the full sequence range, so the start / end frame fields don't apply here.
	DetailsView->GetDetailsView()->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateLambda(
		[](const FPropertyAndParent& InPropertyAndParent)
		{
			const FName PropertyName = InPropertyAndParent.Property.GetFName();
			const FName StartFrameName = GET_MEMBER_NAME_CHECKED(FBakingAnimationKeySettings, StartFrame);
			const FName EndFrameName = GET_MEMBER_NAME_CHECKED(FBakingAnimationKeySettings, EndFrame);
			return PropertyName != StartFrameName && PropertyName != EndFrameName;
		}));

	DetailsView->SetStructureData(InViewModel->GetQuickBakeSettings());

	// Give the menu a consistent width; a details view left to its own devices reports a narrow width on the first frame.
	return SNew(SBox).WidthOverride(480.f)[ DetailsView->GetWidget().ToSharedRef() ];
}
}

#undef LOCTEXT_NAMESPACE
