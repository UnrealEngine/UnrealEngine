// Copyright Epic Games, Inc. All Rights Reserved.

#include "DiffTool/Widgets/SMaterialInstanceDiff.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxDefs.h"
#include "IDetailsView.h"
#include "SBlueprintDiff.h"
#include "SDetailsDiff.h"
#include "SlateOptMacros.h"
#include "Styling/AppStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SOverlay.h"
#include "Materials/MaterialInstance.h"
#include "MaterialEditor/MaterialEditorInstanceConstant.h"
#include "MaterialEditorInstanceDetailCustomization.h"
#include "Materials/MaterialInstanceConstant.h"

#define LOCTEXT_NAMESPACE "SMaterialGraphDiff"

static const FName DetailsMode = FName(TEXT("DetailsMode"));

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
void SMaterialInstanceDiff::Construct(const FArguments& InArgs)
{
	check(InArgs._OldMaterialInstance || InArgs._NewMaterialInstance);

	// Create UMaterialEditorInstanceConstant proxies for each side so that ALL parameter types
	// (including static switches and component masks) are visible in the details view.
	// This is the same proxy object the Material Instance Editor uses to display parameters.
	auto CreateEditorProxy = [](UMaterialInstance* MI) -> UMaterialEditorInstanceConstant*
	{
		UMaterialInstanceConstant* MIC = Cast<UMaterialInstanceConstant>(MI);
		if (!MIC)
		{
			return nullptr;
		}

		UMaterialEditorInstanceConstant* Proxy = NewObject<UMaterialEditorInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transactional);
		Proxy->SetSourceInstance(MIC);
		return Proxy;
	};

	PanelOld.MaterialInstance = InArgs._OldMaterialInstance;
	PanelNew.MaterialInstance = InArgs._NewMaterialInstance;
	PanelOld.EditorProxy = CreateEditorProxy(PanelOld.MaterialInstance);
	PanelNew.EditorProxy = CreateEditorProxy(PanelNew.MaterialInstance);
	PanelOld.RevisionInfo = InArgs._OldRevision;
	PanelNew.RevisionInfo = InArgs._NewRevision;

	if (InArgs._ParentWindow.IsValid())
	{
		WeakParentWindow = InArgs._ParentWindow;

		AssetEditorCloseDelegate = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OnAssetEditorRequestClose().AddSP(this, &SMaterialInstanceDiff::OnCloseAssetEditor);
	}

	FToolBarBuilder NavToolBarBuilder(TSharedPtr<const FUICommandList>(), FMultiBoxCustomization::None);
	NavToolBarBuilder.AddToolBarButton(
		FUIAction(
			FExecuteAction::CreateSP(this, &SMaterialInstanceDiff::ToggleViewport)),
		NAME_None,
		LOCTEXT("ToggleViewportLabel", "Toggle Viewport"),
		LOCTEXT("ToggleViewportTooltip", "Show/Hide a preview Viewport for the Materials diffed"),
		TAttribute<FSlateIcon>(this, &SMaterialInstanceDiff::GetViewportImage)
	);

	PanelOld.SetViewportToDisplay();
	PanelNew.SetViewportToDisplay();

	// Clang-format off
	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Docking.Tab", ".ContentAreaBrush"))
		[
			SNew(SVerticalBox)
					+SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 2.0f, 0.0f, 2.0f)
					[
						SNew(SHorizontalBox)
						+SHorizontalBox::Slot()
						.Padding(4.f)
						.AutoWidth()
						[
							NavToolBarBuilder.MakeWidget()
						]
						+SHorizontalBox::Slot()
						[
							SNew(SSpacer)
						]
					]
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					SNew(SSplitter)
					.Orientation(Orient_Vertical)
					+ SSplitter::Slot()
					.Value(0.6f)
					[
						SNew(SDetailsDiff)
							.OldAsset(PanelOld.EditorProxy)
							.NewAsset(PanelNew.EditorProxy)
							.OldRevision(PanelOld.RevisionInfo)
							.NewRevision(PanelNew.RevisionInfo)
							.ShowAssetNames(true)
							.ParentWindow(WeakParentWindow.Pin())
							.OnCustomizeDetailsWidget_Raw(this, &SMaterialInstanceDiff::AddMaterialInstanceDetailCustomization)
					]
					+ SSplitter::Slot()
					.Value(0.4f)
					[
						SNew(SSplitter)
						.Visibility_Lambda([this]()
						{
							return bShowViewport ? EVisibility::Visible : EVisibility::Collapsed;
						})
						.Orientation(Orient_Horizontal)
						+ SSplitter::Slot()
						[
							PanelOld.GetViewportToDisplay()
						]
						+ SSplitter::Slot()
						[
							PanelNew.GetViewportToDisplay()
						]
					]
				]
			]
		]
	];
	// clang-format on
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

SMaterialInstanceDiff::~SMaterialInstanceDiff()
{
	if (AssetEditorCloseDelegate.IsValid())
	{
		GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OnAssetEditorRequestClose().Remove(AssetEditorCloseDelegate);
	}
}

TSharedRef<SWidget> SMaterialInstanceDiff::DefaultEmptyPanel()
{
	return SNew(SHorizontalBox)
		   +SHorizontalBox::Slot()
		   .HAlign(HAlign_Center)
		   .VAlign(VAlign_Center)
		   [
			   SNew(STextBlock)
			   .Text(LOCTEXT("MaterialInstanceDiffToolTip", "Select Material Instance to Diff"))
		   ];
}

TSharedPtr<SWindow> SMaterialInstanceDiff::CreateDiffWindow(FText WindowTitle, TObjectPtr<UMaterialInstance> OldMaterialInstance, TObjectPtr<UMaterialInstance> NewMaterialInstance, const FRevisionInfo& OldRevision, const FRevisionInfo& NewRevision)
{
	TSharedPtr<SWindow> Window = SNew(SWindow)
									 .Title(WindowTitle)
									 .ClientSize(FVector2D(1000, 800));

	Window->SetContent(SNew(SMaterialInstanceDiff)
						   .OldMaterialInstance(OldMaterialInstance)
						   .NewMaterialInstance(NewMaterialInstance)
						   .OldRevision(OldRevision)
						   .NewRevision(NewRevision)
						   .ParentWindow(Window));

	// Make this window a child of the modal window if we've been spawned while one is active.
	const TSharedPtr<SWindow> ActiveModal = FSlateApplication::Get().GetActiveModalWindow();
	if (ActiveModal.IsValid())
	{
		FSlateApplication::Get().AddWindowAsNativeChild(Window.ToSharedRef(), ActiveModal.ToSharedRef());
	}
	else
	{
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
	}

	return Window;
}

TSharedPtr<SWindow> SMaterialInstanceDiff::CreateDiffWindow(TObjectPtr<UMaterialInstance> OldMaterialInstance, TObjectPtr<UMaterialInstance> NewMaterialInstance, const FRevisionInfo& OldRevision, const FRevisionInfo& NewRevision, const UClass* ObjectClass)
{
	check(OldMaterialInstance || NewMaterialInstance);

	// sometimes we're comparing different revisions of one single asset (other
	// times we're comparing two completely separate assets altogether)
	const bool bIsSingleAsset = !OldMaterialInstance || 
		                        !NewMaterialInstance || 
								(NewMaterialInstance->GetName() == OldMaterialInstance->GetName());

	FText WindowTitle = FText::Format(LOCTEXT("NamelessMaterialGraphDiff", "{0} Diff"), ObjectClass->GetDisplayNameText());
	// if we're diffing one asset against itself
	if (bIsSingleAsset)
	{
		// identify the assumed single asset in the window's title
		FString MaterialGraphName = OldMaterialInstance ? OldMaterialInstance->GetName() : NewMaterialInstance->GetName();
		WindowTitle = FText::Format(LOCTEXT("NamedMaterialGraphDiff", "{0} - {1} Diff"), FText::FromString(MaterialGraphName), ObjectClass->GetDisplayNameText());
	}

	return CreateDiffWindow(WindowTitle, OldMaterialInstance, NewMaterialInstance, OldRevision, NewRevision);
}

void SMaterialInstanceDiff::ToggleViewport()
{
	bShowViewport = !bShowViewport;
}

FSlateIcon SMaterialInstanceDiff::GetViewportImage() const
{
	return FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Viewports");
}
void SMaterialInstanceDiff::OnCloseAssetEditor(UObject* Asset, EAssetEditorCloseReason CloseReason)
{
	if (CloseReason == EAssetEditorCloseReason::CloseAllAssetEditors)
	{
		// Tell our window to close and set our selves to collapsed to try and stop it from ticking
		SetVisibility(EVisibility::Collapsed);
	
		if (AssetEditorCloseDelegate.IsValid())
		{
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OnAssetEditorRequestClose().Remove(AssetEditorCloseDelegate);
		}
	
		if (WeakParentWindow.IsValid())
		{
			WeakParentWindow.Pin()->RequestDestroyWindow();
		}
	}
}

void SMaterialInstanceDiff::AddMaterialInstanceDetailCustomization(const TSharedRef<IDetailsView>& DetailsView)
{
	// Determine which panel this details view belongs to by checking which EditorProxy it is displaying.
	// SDetailsDiff calls this callback twice: once for the Old side and once for the New side.
	UMaterialEditorInstanceConstant* ProxyForThisView = nullptr;
	const TArray<TWeakObjectPtr<UObject>>& SelectedObjects = DetailsView->GetSelectedObjects();
	if (SelectedObjects.Num() > 0 && SelectedObjects[0].IsValid())
	{
		UObject* DisplayedObject = SelectedObjects[0].Get();
		if (DisplayedObject == PanelOld.EditorProxy)
		{
			ProxyForThisView = PanelOld.EditorProxy;
		}
		else if (DisplayedObject == PanelNew.EditorProxy)
		{
			ProxyForThisView = PanelNew.EditorProxy;
		}
	}

	if (!ProxyForThisView)
	{
		return;
	}

	FOnGetDetailCustomizationInstance LayoutMICDetails = FOnGetDetailCustomizationInstance::CreateStatic(
		&FMaterialInstanceParameterDetails::MakeInstance,
		ProxyForThisView,
		static_cast<SMaterialLayersFunctionsInstanceWrapper*>(nullptr),
		FGetShowHiddenParameters());

	DetailsView->RegisterInstancedCustomPropertyLayout(UMaterialEditorInstanceConstant::StaticClass(), LayoutMICDetails);
	DetailsView->ForceRefresh();
}

void SMaterialInstanceDiff::SetCurrentMode(FName NewMode)
{
	CurrentMode = NewMode;

	if (FMaterialInstanceDiffControl* FoundControl = ModePanels.Find(NewMode))
	{
		ModeContents->SetContent(FoundControl->Widget.ToSharedRef());
	}
	else
	{
		ensureMsgf(false, TEXT("Diff panel does not support mode %s"), *NewMode.ToString());
	}

	OnModeChanged(NewMode);
}

void SMaterialInstanceDiff::OnModeChanged(const FName& InNewViewMode) const
{
	
}

#undef LOCTEXT_NAMESPACE
