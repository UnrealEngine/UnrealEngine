// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "MeshPartitionModifierEnabledStateWidget.h"

#include "MeshPartitionEditorUIStyle.h"
#include "MeshPartitionModifierComponent.h"
#include "Modifiers/CodeReusableMeshPartitionModifierInterface.h"

#include "DataStorage/Features.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Styling/StyleDefaults.h"
#include "Widgets/SBoxPanel.h"

#include "Columns/SlateHeaderColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"

#define LOCTEXT_NAMESPACE "MeshPartitionModifierEnabledStateWidget"

namespace UE::MeshPartition
{

	//
	// FMeshPartitionModifierEnabledStateHeaderConstructor
	//

	FMeshPartitionModifierEnabledStateHeaderConstructor::FMeshPartitionModifierEnabledStateHeaderConstructor()
		: Super(StaticStruct())
	{
	}

	TSharedPtr<SWidget> FMeshPartitionModifierEnabledStateHeaderConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments)
	{
		DataStorage->AddColumn(WidgetRow, FHeaderWidgetSizeColumn
			{
				.ColumnSizeMode = EColumnSizeMode::Fixed,
				.Width = 24.0f
			});

		return SNew(SImage)
			.DesiredSizeOverride(FVector2D(16.f, 16.f))
			.ColorAndOpacity(FSlateColor::UseForeground())
			.Image(FMegaMeshEditorUIStyle::Get()->GetBrush("ModifierDisabled"))
			.ToolTipText(LOCTEXT("ModifierStateHeader", "Modifier enabled state. Click a row's icon to cycle: Enabled, Disabled only in Editor, Disabled."));
	}

	//
	// FMeshPartitionModifierEnabledStateWidgetConstructor
	//

	FMeshPartitionModifierEnabledStateWidgetConstructor::FMeshPartitionModifierEnabledStateWidgetConstructor()
		: Super(StaticStruct())
	{
	}

	TSharedPtr<SWidget> FMeshPartitionModifierEnabledStateWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(SMeshPartitionModifierEnabledStateWidget, TargetRow)
			];
	}

	//
	// SMeshPartitionModifierEnabledStateWidget
	//

	void SMeshPartitionModifierEnabledStateWidget::Construct(const FArguments& InArgs, const RowHandle& InTargetRow)
	{
		TargetRow = InTargetRow;

		SImage::Construct(
			SImage::FArguments()
			.DesiredSizeOverride(FVector2D(16.f, 16.f))
			.ColorAndOpacity(this, &SMeshPartitionModifierEnabledStateWidget::GetForegroundColor)
			.Image(this, &SMeshPartitionModifierEnabledStateWidget::GetStateBrush)
		);

		// Base-widget named args (like ToolTipText) are only applied by the SNew pipeline, which this
		// manual SImage::Construct call bypasses, so set the tooltip directly on the widget.
		SetToolTipText(TAttribute<FText>::CreateSP(this, &SMeshPartitionModifierEnabledStateWidget::GetStateToolTip));
	}

	FReply SMeshPartitionModifierEnabledStateWidget::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
		{
			return FReply::Unhandled();
		}

		return HandleClick();
	}

	// Rapid clicks arrive as double-click events; treat them as another step so no click is dropped.
	FReply SMeshPartitionModifierEnabledStateWidget::OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
	{
		if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
		{
			return FReply::Unhandled();
		}

		return HandleClick();
	}

	FReply SMeshPartitionModifierEnabledStateWidget::HandleClick()
	{
		UModifierComponent* const Modifier = GetModifier();
		if (Modifier == nullptr)
		{
			return FReply::Unhandled();
		}

		const EModifierState State = GetState();
		if (State == EModifierState::DisabledByCode)
		{
			// Code owns the disable; ignore clicks until it releases the modifier.
			return FReply::Unhandled();
		}

		const FScopedTransaction Transaction(LOCTEXT("SetModifierEnabledState", "Set Modifier Enabled State"));
		// The Enabled->DisabledInEditor step only touches the transient flag, so don't dirty the
		// package for it; the other steps write the serialized bIsDisabled and must mark dirty.
		const bool bAlwaysMarkDirty = State != EModifierState::Enabled;
		Modifier->Modify(bAlwaysMarkDirty);

		switch (State)
		{
		case EModifierState::Enabled:
			Modifier->SetIsTemporarilyDisabledInEditor(true);
			break;
		case EModifierState::DisabledInEditor:
			Modifier->SetIsTemporarilyDisabledInEditor(false);
			Modifier->SetIsDisabledFlag(true);
			break;
		case EModifierState::Disabled:
			// Clear both flags: when bIsDisabled was set externally while the modifier was
			// temporarily disabled, a leftover temporary flag would keep it disabled.
			Modifier->SetIsTemporarilyDisabledInEditor(false);
			Modifier->SetIsDisabledFlag(false);
			break;
		default:
			break;
		}

		return FReply::Handled();
	}

	UModifierComponent* SMeshPartitionModifierEnabledStateWidget::GetModifier() const
	{
		using namespace UE::Editor::DataStorage;
		if (ICoreProvider* const DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			if (const FTypedElementUObjectColumn* const ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(TargetRow))
			{
				return Cast<UModifierComponent>(ObjectColumn->Object.Get());
			}
		}

		return nullptr;
	}

	SMeshPartitionModifierEnabledStateWidget::EModifierState SMeshPartitionModifierEnabledStateWidget::GetState() const
	{
		if (const UModifierComponent* const Modifier = GetModifier())
		{
			if (Modifier->GetIsDisabledFlag())
			{
				return EModifierState::Disabled;
			}
			if (const ICodeReusableModifier* const ReusableModifier = Cast<ICodeReusableModifier>(Modifier))
			{
				if (ReusableModifier->IsDisabledByCode())
				{
					return EModifierState::DisabledByCode;
				}
			}
			// With the code-disable handled above, the virtual matches the user-set flag here.
			if (Modifier->IsTemporarilyDisabledInEditor())
			{
				return EModifierState::DisabledInEditor;
			}
		}

		return EModifierState::Enabled;
	}

	const FSlateBrush* SMeshPartitionModifierEnabledStateWidget::GetStateBrush() const
	{
		switch (GetState())
		{
		case EModifierState::DisabledInEditor:
		case EModifierState::DisabledByCode:
			return FAppStyle::Get().GetBrush("Icons.MinusCircle");
		case EModifierState::Disabled:
			// Ban circle; the generic deactivated symbol, matching Sequencer's Deactivate column.
			return FMegaMeshEditorUIStyle::Get()->GetBrush("ModifierDisabled");
		default:
			// Quiet while enabled; on hover, hint the state a click switches to. A null brush would
			// collapse the widget to zero desired size, so draw nothing via the no-brush instead.
			return IsHovered() ? FAppStyle::Get().GetBrush("Icons.MinusCircle") : FStyleDefaults::GetNoBrush();
		}
	}

	FSlateColor SMeshPartitionModifierEnabledStateWidget::GetForegroundColor() const
	{
		switch (GetState())
		{
		case EModifierState::DisabledInEditor:
			// Alert while disabled only in the editor; the state is transient and easy to forget
			return IsHovered() ? FAppStyle::Get().GetSlateColor("Colors.ForegroundHover") : FStyleColors::Warning;
		case EModifierState::DisabledByCode:
		{
			// Dimmed warning, no hover response: code owns the state, so the icon is not clickable.
			FLinearColor DimmedWarning = FStyleColors::Warning.GetSpecifiedColor();
			DimmedWarning.A *= 0.4f;
			return FSlateColor(DimmedWarning);
		}
		case EModifierState::Disabled:
			return IsHovered() ? FAppStyle::Get().GetSlateColor("Colors.ForegroundHover") : FSlateColor::UseForeground();
		default:
			// Dimmed hover-only hint.
			return FSlateColor(FLinearColor(1.0f, 1.0f, 1.0f, 0.3f));
		}
	}

	FText SMeshPartitionModifierEnabledStateWidget::GetStateToolTip() const
	{
		switch (GetState())
		{
		case EModifierState::DisabledInEditor:
			return LOCTEXT("ModifierStateDisabledInEditor", "Disabled only in Editor (resets on map load). Click to disable.");
		case EModifierState::DisabledByCode:
			return LOCTEXT("ModifierStateDisabledByCode", "Temporarily disabled by code (e.g. an executing PCG graph). The state can be changed once the modifier is released.");
		case EModifierState::Disabled:
			return LOCTEXT("ModifierStateDisabled", "Disabled. Click to enable.");
		default:
			return LOCTEXT("ModifierStateEnabled", "Enabled. Click to disable only in the editor.");
		}
	}
}

#undef LOCTEXT_NAMESPACE
