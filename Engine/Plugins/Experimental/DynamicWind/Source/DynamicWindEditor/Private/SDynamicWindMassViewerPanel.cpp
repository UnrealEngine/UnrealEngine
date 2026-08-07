// Copyright Epic Games, Inc. All Rights Reserved.

#include "SDynamicWindMassViewerPanel.h"

#include "Animation/DebugSkelMeshComponent.h"
#include "DynamicWindSkeletalData.h"
#include "EditorModeManager.h"
#include "Engine/SkeletalMesh.h"
#include "IPersonaPreviewScene.h"
#include "IPersonaToolkit.h"
#include "ISkeletalMeshEditor.h"
#include "ReferenceSkeleton.h"
#include "Styling/AppStyle.h"
#include "Framework/Docking/TabManager.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "Widgets/Docking/SDockTab.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "DynamicWindMassViewer"

namespace DynamicWindMassViewer
{
	static FText FieldToText(EDynamicWindMassViewerField Field)
	{
		switch (Field)
		{
		case EDynamicWindMassViewerField::Subtree:
			return LOCTEXT("FieldSubtree", "Subtree (Aggregated)");
		case EDynamicWindMassViewerField::Self:
		default:
			return LOCTEXT("FieldSelf", "Self (Per-Bone)");
		}
	}

	static FText VectorText(const FVector3f& Value)
	{
		return FText::FromString(FString::Printf(TEXT("(%.1f, %.1f, %.1f) cm"), Value.X, Value.Y, Value.Z));
	}
}

FName SDynamicWindMassViewerPanel::TabId()
{
	static const FName Name(TEXT("DynamicWindMassViewer"));
	return Name;
}

TArray<TWeakPtr<SDynamicWindMassViewerPanel>> SDynamicWindMassViewerPanel::LivePanels;

void SDynamicWindMassViewerPanel::CloseAllTabs()
{
	// Iterated over a copy: closing a tab can destroy a panel, and the destructor mutates LivePanels.
	// Panels that survive stay tracked, so their destructors still find themselves.
	const TArray<TWeakPtr<SDynamicWindMassViewerPanel>> PanelsToClose = LivePanels;

	for (const TWeakPtr<SDynamicWindMassViewerPanel>& WeakPanel : PanelsToClose)
	{
		const TSharedPtr<SDynamicWindMassViewerPanel> Panel = WeakPanel.Pin();
		if (!Panel.IsValid())
		{
			continue;
		}
		const TSharedPtr<FAssetEditorToolkit> Toolkit = Panel->HostingApp.Pin();
		if (!Toolkit.IsValid())
		{
			continue;
		}

		// Deactivated here rather than left to the panel destructor, which Slate may defer past the
		// point where the mode type is unregistered.
		Toolkit->GetEditorModeManager().DeactivateMode(FDynamicWindMassDebugEditMode::ModeId);

		if (const TSharedPtr<FTabManager> TabManager = Toolkit->GetTabManager())
		{
			if (const TSharedPtr<SDockTab> Tab = TabManager->FindExistingLiveTab(FTabId(TabId())))
			{
				Tab->RequestCloseTab();
			}
		}
	}
}

SDynamicWindMassViewerPanel::~SDynamicWindMassViewerPanel()
{
	LivePanels.RemoveAll([](const TWeakPtr<SDynamicWindMassViewerPanel>& WeakPanel)
	{
		return !WeakPanel.IsValid();
	});

	if (ISkeletalMeshEditor* Editor = GetSkeletalMeshEditor())
	{
		FEditorModeTools& ModeManager = Editor->GetEditorModeManager();
		FDynamicWindMassDebugEditMode* Mode =
			static_cast<FDynamicWindMassDebugEditMode*>(ModeManager.GetActiveMode(FDynamicWindMassDebugEditMode::ModeId));
		if (Mode != nullptr && Mode->IsViewerState(ViewerState))
		{
			ModeManager.DeactivateMode(FDynamicWindMassDebugEditMode::ModeId);
		}
	}
}

void SDynamicWindMassViewerPanel::Construct(const FArguments& InArgs)
{
	HostingApp = InArgs._InHostingApp;
	ViewerState = MakeShared<FDynamicWindMassViewerState>();
	LivePanels.Add(SharedThis(this));

	FieldOptions.Add(MakeShared<EDynamicWindMassViewerField>(EDynamicWindMassViewerField::Self));
	FieldOptions.Add(MakeShared<EDynamicWindMassViewerField>(EDynamicWindMassViewerField::Subtree));

	if (ISkeletalMeshEditor* Editor = GetSkeletalMeshEditor())
	{
		FEditorModeTools& ModeManager = Editor->GetEditorModeManager();
		ModeManager.ActivateMode(FDynamicWindMassDebugEditMode::ModeId);
		if (FDynamicWindMassDebugEditMode* Mode = static_cast<FDynamicWindMassDebugEditMode*>(ModeManager.GetActiveMode(FDynamicWindMassDebugEditMode::ModeId)))
		{
			Mode->SetViewerState(ViewerState);
		}
	}

	if (const TSharedPtr<IPersonaPreviewScene> PreviewScene = GetPreviewScene())
	{
		PreviewScene->RegisterOnSelectedBonesChanged(
			FOnSelectedBonesChanged::CreateSP(this, &SDynamicWindMassViewerPanel::OnSelectedBonesChanged));
	}

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(6.0f)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("PanelTitle", "Dynamic Wind - Bone Mass / CoM / CoP"))
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				SAssignNew(FieldCombo, SComboBox<TSharedPtr<EDynamicWindMassViewerField>>)
				.OptionsSource(&FieldOptions)
				.InitiallySelectedItem(FieldOptions[0])
				.OnSelectionChanged(this, &SDynamicWindMassViewerPanel::OnFieldSelectionChanged)
				.OnGenerateWidget_Lambda([](TSharedPtr<EDynamicWindMassViewerField> InField)
				{
					return SNew(STextBlock).Text(DynamicWindMassViewer::FieldToText(*InField));
				})
				[
					SNew(STextBlock).Text(this, &SDynamicWindMassViewerPanel::GetFieldComboText)
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]() { return ViewerState->bShowCenterOfMass ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					ViewerState->bShowCenterOfMass = (NewState == ECheckBoxState::Checked);
					InvalidatePreview();
				})
				[
					SNew(STextBlock).Text(LOCTEXT("ShowCoM", "Show Center of Mass"))
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]() { return ViewerState->bShowInertia ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					ViewerState->bShowInertia = (NewState == ECheckBoxState::Checked);
					InvalidatePreview();
				})
				[
					SNew(STextBlock).Text(LOCTEXT("ShowInertia", "Show Inertia (gyration radius, true scale)"))
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]() { return ViewerState->bShowDragAreaDisc ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					ViewerState->bShowDragAreaDisc = (NewState == ECheckBoxState::Checked);
					InvalidatePreview();
				})
				[
					SNew(STextBlock).Text(LOCTEXT("ShowDragDisc", "Show Drag Area Disc (true scale)"))
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]() { return ViewerState->bShowSectionRing ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					ViewerState->bShowSectionRing = (NewState == ECheckBoxState::Checked);
					InvalidatePreview();
				})
				[
					SNew(STextBlock).Text(LOCTEXT("ShowSectionRing", "Show Cross-Section Ring (true scale)"))
				]
			]


			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]() { return ViewerState->bShowCenterOfPressure ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					ViewerState->bShowCenterOfPressure = (NewState == ECheckBoxState::Checked);
					InvalidatePreview();
				})
				[
					SNew(STextBlock).Text(LOCTEXT("ShowCoP", "Show Center of Pressure"))
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]() { return ViewerState->bShowAllBones ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
				{
					ViewerState->bShowAllBones = (NewState == ECheckBoxState::Checked);
					InvalidatePreview();
				})
				[
					SNew(STextBlock).Text(LOCTEXT("ShowAll", "Show All Bones"))
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 6.0f, 0.0f)
				[
					SNew(STextBlock).Text(LOCTEXT("SphereScale", "Gizmo Scale"))
				]

				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(SSpinBox<float>)
					.MinValue(0.1f)
					.MaxValue(50.0f)
					.Value_Lambda([this]() { return ViewerState->SphereScale; })
					.OnValueChanged_Lambda([this](float NewValue)
					{
						ViewerState->SphereScale = NewValue;
						InvalidatePreview();
					})
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 6.0f)
			[
				SNew(SSeparator)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(2.0f)
			[
				SNew(SButton)
				.HAlign(HAlign_Center)
				.ToolTipText(LOCTEXT("CopyValuesTooltip", "Copy the selected bone's baked values to the clipboard as tab-separated text."))
				.IsEnabled_Lambda([this]() { return !ValueClipboardText.IsEmpty(); })
				.OnClicked(this, &SDynamicWindMassViewerPanel::OnCopyValuesClicked)
				[
					SNew(STextBlock).Text(LOCTEXT("CopyValues", "Copy Bone Data"))
				]
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SNew(SScrollBox)

				+ SScrollBox::Slot()
				[
					SAssignNew(ValueContainer, SVerticalBox)
				]
			]
		]
	];

	RebuildValues();
}

ISkeletalMeshEditor* SDynamicWindMassViewerPanel::GetSkeletalMeshEditor() const
{
	return static_cast<ISkeletalMeshEditor*>(HostingApp.Pin().Get());
}

TSharedPtr<IPersonaPreviewScene> SDynamicWindMassViewerPanel::GetPreviewScene() const
{
	if (ISkeletalMeshEditor* Editor = GetSkeletalMeshEditor())
	{
		return Editor->GetPersonaToolkit()->GetPreviewScene();
	}
	return nullptr;
}

void SDynamicWindMassViewerPanel::OnSelectedBonesChanged(const TArray<FName>& InBoneNames, ESelectInfo::Type InSelectInfo)
{
	InvalidatePreview();
	RebuildValues();
}

void SDynamicWindMassViewerPanel::InvalidatePreview()
{
	if (const TSharedPtr<IPersonaPreviewScene> PreviewScene = GetPreviewScene())
	{
		PreviewScene->InvalidateViews();
	}
}

void SDynamicWindMassViewerPanel::OnFieldSelectionChanged(TSharedPtr<EDynamicWindMassViewerField> NewField, ESelectInfo::Type SelectInfo)
{
	if (NewField.IsValid())
	{
		ViewerState->Field = *NewField;
		InvalidatePreview();
		RebuildValues();
	}
}

FText SDynamicWindMassViewerPanel::GetFieldComboText() const
{
	return DynamicWindMassViewer::FieldToText(ViewerState->Field);
}

void SDynamicWindMassViewerPanel::AddValueRow(const FText& Label, const FText& Value)
{
	if (!ValueContainer.IsValid())
	{
		return;
	}

	ValueClipboardText += FString::Printf(TEXT("%s\t%s\n"), *Label.ToString(), *Value.ToString());

	ValueContainer->AddSlot()
	.AutoHeight()
	.Padding(2.0f, 1.0f)
	[
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(0.5f)
		[
			SNew(STextBlock).Text(Label)
		]

		+ SHorizontalBox::Slot()
		.FillWidth(0.5f)
		[
			SNew(STextBlock)
			.Text(Value)
			.Justification(ETextJustify::Right)
		]
	];
}

FReply SDynamicWindMassViewerPanel::OnCopyValuesClicked()
{
	if (!ValueClipboardText.IsEmpty())
	{
		FPlatformApplicationMisc::ClipboardCopy(*ValueClipboardText);
	}
	return FReply::Handled();
}

void SDynamicWindMassViewerPanel::RebuildValues()
{
	if (!ValueContainer.IsValid())
	{
		return;
	}

	ValueContainer->ClearChildren();
	ValueClipboardText.Reset();

	const TSharedPtr<IPersonaPreviewScene> PreviewScene = GetPreviewScene();
	if (!PreviewScene.IsValid())
	{
		return;
	}

	const UDebugSkelMeshComponent* PreviewComponent = PreviewScene->GetPreviewMeshComponent();
	USkeletalMesh* Mesh = PreviewComponent ? PreviewComponent->GetSkeletalMeshAsset() : nullptr;
	const UDynamicWindSkeletalData* SkeletalData = Mesh ? Mesh->GetAssetUserData<UDynamicWindSkeletalData>() : nullptr;

	const int32 SelectedBoneIndex = PreviewScene->GetSelectedBoneIndex();
	if (SkeletalData == nullptr || !SkeletalData->MeshBoneData.IsValidIndex(SelectedBoneIndex))
	{
		AddValueRow(LOCTEXT("NoSelection", "Selection"), LOCTEXT("NoSelectionValue", "(no wind bone selected)"));
		ValueClipboardText.Reset();
		return;
	}

	const FDynamicWindMeshBoneData& BoneData = SkeletalData->MeshBoneData[SelectedBoneIndex];

	const FReferenceSkeleton& RefSkeleton = Mesh->GetRefSkeleton();
	const FName BoneName = (SelectedBoneIndex < RefSkeleton.GetNum()) ? RefSkeleton.GetBoneName(SelectedBoneIndex) : NAME_None;
	AddValueRow(LOCTEXT("BoneLabel", "Bone"), FText::FromName(BoneName));

	int32 SimulationGroupIndex = INDEX_NONE;
	for (const FDynamicWindSimulationGroupBoneLookup& Lookup : SkeletalData->SimulationGroupBones)
	{
		if (Lookup.BoneIndices.Contains(SelectedBoneIndex))
		{
			SimulationGroupIndex = Lookup.SimulationGroupIndex;
			break;
		}
	}
	if (SkeletalData->SimulationGroups.IsValidIndex(SimulationGroupIndex))
	{
		const bool bIsTrunk = SkeletalData->SimulationGroups[SimulationGroupIndex].bIsTrunkGroup;
		AddValueRow(LOCTEXT("GroupLabel", "Sim Group"),
			FText::FromString(FString::Printf(TEXT("%d%s"), SimulationGroupIndex, bIsTrunk ? TEXT(" (Trunk)") : TEXT(""))));
	}
	else
	{
		AddValueRow(LOCTEXT("GroupLabel", "Sim Group"), LOCTEXT("GroupNone", "(none)"));
	}

	AddValueRow(LOCTEXT("MassSelf", "Mass (self)"), FText::FromString(FString::Printf(TEXT("%.3f kg"), BoneData.Mass)));
	AddValueRow(LOCTEXT("AreaSelf", "Drag Area (self)"), FText::FromString(FString::Printf(TEXT("%.4f m2"), BoneData.DragArea)));
	AddValueRow(LOCTEXT("Inertia", "Inertia about CoM"), FText::FromString(FString::Printf(TEXT("%.4f kg*m2"), BoneData.InertiaAboutCenterOfMass)));
	AddValueRow(LOCTEXT("Length", "Bone Length"), FText::FromString(FString::Printf(TEXT("%.3f m"), BoneData.LengthInMeters)));
	AddValueRow(LOCTEXT("CoMOffset", "CoM Offset"), DynamicWindMassViewer::VectorText(BoneData.CenterOfMassOffset));
	AddValueRow(LOCTEXT("CoPOffset", "CoP Offset"), DynamicWindMassViewer::VectorText(BoneData.CenterOfPressureOffset));

	AddValueRow(LOCTEXT("MassSubtree", "Mass (subtree)"), FText::FromString(FString::Printf(TEXT("%.3f kg"), BoneData.SubtreeMass)));
	AddValueRow(LOCTEXT("AreaSubtree", "Drag Area (subtree)"), FText::FromString(FString::Printf(TEXT("%.4f m2"), BoneData.SubtreeDragArea)));
	AddValueRow(LOCTEXT("InertiaSubtree", "Inertia about CoM (subtree)"), FText::FromString(FString::Printf(TEXT("%.4f kg*m2"), BoneData.SubtreeInertiaAboutCOM)));

	AddValueRow(LOCTEXT("SectionRadius", "Cross-Section Radius"), FText::FromString(FString::Printf(TEXT("%.2f mm"), BoneData.CrossSectionRadius * 1000.0f)));
	AddValueRow(LOCTEXT("ArcLength", "Longest Path Arc Length"), FText::FromString(FString::Printf(TEXT("%.3f m"), BoneData.LongestPathArcLength)));
	AddValueRow(LOCTEXT("Shedding", "Shedding Coefficient"), FText::FromString(FString::Printf(TEXT("%.3f"), BoneData.SheddingCoefficient)));
}

#undef LOCTEXT_NAMESPACE
