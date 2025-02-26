// Copyright Epic Games, Inc. All Rights Reserved.

#include "SPCGEditorGraphParamsView.h"

#include "PCGEditor.h"
#include "PCGEditorGraph.h"
#include "PCGGraph.h"

#include "PropertyBagDetails.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"

void SPCGEditorGraphUserParametersView::Construct(const FArguments& InArgs, const TSharedPtr<FPCGEditor>& InPCGEditor)
{
	if (!InPCGEditor.IsValid())
	{
		return;
	}

	UPCGGraph* PCGGraph = InPCGEditor.IsValid() && InPCGEditor->GetPCGEditorGraph() ? InPCGEditor->GetPCGEditorGraph()->GetPCGGraph() : nullptr;

	if (!PCGGraph)
	{
		return;
	}

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	FDetailsViewArgs DetailsViewArgs;
	{
		DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::ENameAreaSettings::HideNameArea;
		DetailsViewArgs.DefaultsOnlyVisibility = EEditDefaultsOnlyNodeVisibility::Automatic;
		DetailsViewArgs.bAllowSearch = true;
		DetailsViewArgs.bShowScrollBar = true;
		DetailsViewArgs.bShowOptions = true;
		DetailsViewArgs.bShowObjectLabel = true;

		DetailsViewArgs.bShowModifiedPropertiesOption = false;
		DetailsViewArgs.bShowDifferingPropertiesOption = false;
		DetailsViewArgs.bShowHiddenPropertiesWhilePlayingOption = false;
		DetailsViewArgs.bShowKeyablePropertiesOption = false;
		DetailsViewArgs.bShowAnimatedPropertiesOption = false;
		DetailsViewArgs.bShowCustomFilterOption = false;
		DetailsViewArgs.bShowSectionSelector = false;
		DetailsViewArgs.bShowLooseProperties = false;

		DetailsViewArgs.bShowPropertyMatrixButton = false;
		DetailsViewArgs.bUpdatesFromSelection = false;
		DetailsViewArgs.bForceHiddenPropertyVisibility = false;
	}

	// Note: Single Property View Header notes that it doesn't work with arrays or structs, so using filters for now.
	const TSharedRef<IDetailsView> DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	DetailsView->SetObject(PCGGraph);
	DetailsView->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateSP(this, &SPCGEditorGraphUserParametersView::IsPropertyVisible));

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			DetailsView
		]
	];
}

bool SPCGEditorGraphUserParametersView::IsPropertyVisible(const FPropertyAndParent& PropertyAndParent) const
{
	const TArray<const FProperty*>& Props = PropertyAndParent.ParentProperties;
	const FName UserParameterPropertyName = UPCGGraph::GetUserParameterPropertyName();

	return
		PropertyAndParent.Property.GetFName() == UserParameterPropertyName
		|| (!Props.IsEmpty() && Props[Props.Num() - 1]->GetFName() == UserParameterPropertyName);
}
