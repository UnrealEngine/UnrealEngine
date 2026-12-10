// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubsonicControlBusMixerView.h"

#include "Algo/AnyOf.h"
#include "Algo/Copy.h"
#include "Algo/Transform.h"
#include "AssetRegistry/AssetData.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Input/DragAndDrop.h"
#include "Internationalization/Internationalization.h"
#include "Layout/Margin.h"
#include "Layout/Visibility.h"
#include "Math/Vector2D.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "SoundControlBus.h"
#include "SoundControlBusMix.h"
#include "SoundModulationParameter.h"
#include "SSubsonicAssetSlot.h"
#include "SSubsonicMixFader.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateStyleRegistry.h"
#include "SubsonicControlBusMixActionEventViewCustomization.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/NumericTypeInterface.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicControlBusMixerView"


namespace UE::Subsonic::Editor
{
	namespace ControlBusMixerViewPrivate
	{
		constexpr float StripWidth = 150.0f;
		constexpr int32 TimeFractionalDigits = 2;

		// Whether a commit leaves the value as it was: Escape, or focus leaving with the box's own text. Enter always writes.
		bool IsUnchangedEntry(float Value, ETextCommit::Type CommitType, double Current, int32 FractionalDigits)
		{
			if (CommitType == ETextCommit::OnCleared)
			{
				return true;
			}

			if (CommitType != ETextCommit::OnUserMovedFocus)
			{
				return false;
			}

			TDefaultNumericTypeInterface<float> NumericInterface;
			NumericInterface.SetMaxFractionalDigits(FractionalDigits);
			const float CurrentValue = static_cast<float>(Current);
			const TOptional<float> Displayed = NumericInterface.FromString(NumericInterface.ToString(CurrentValue), CurrentValue);
			return Displayed.IsSet() && Value == Displayed.GetValue();
		}

		const ISlateStyle* GetSubsonicStyle()
		{
			const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
			ensureMsgf(Style, TEXT("Missing slate style 'SubsonicStyle'"));
			return Style;
		}

		const FSlateBrush* GetBrush(FName Name)
		{
			const ISlateStyle* Style = GetSubsonicStyle();
			return Style ? Style->GetBrush(Name) : FAppStyle::GetNoBrush();
		}

		// The buses the drag carries, unloaded. Empty for any other operation.
		TArray<FAssetData> GetDraggedBuses(const FDragDropEvent& DragDropEvent)
		{
			TArray<FAssetData> Buses;
			const TSharedPtr<FAssetDragDropOp> AssetOperation = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
			if (AssetOperation.IsValid())
			{
				Algo::CopyIf(AssetOperation->GetAssets(), Buses, &ControlBusMixCardModel::IsBusAsset);
			}
			return Buses;
		}

		TSharedRef<SWidget> MakeHint(const FText& Hint)
		{
			return SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(Hint);
		}
	} // namespace ControlBusMixerViewPrivate

	void SSubsonicControlBusMixStageStrip::Construct(const FArguments& InArgs)
	{
		using namespace ControlBusMixCardModel;
		using namespace ControlBusMixerViewPrivate;

		Mix = InArgs._Mix;
		StageIndex = InArgs._StageIndex;
		IsEditable = InArgs._IsEditable;

		const USoundControlBus* Bus = GetBus();

		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(GetBrush("SubsonicEventCollection.SlotCard"))
			.Padding(6.0f)
			[
				SNew(SBox)
				.WidthOverride(StripWidth)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SObjectPropertyEntryBox)
						.AllowedClass(USoundControlBus::StaticClass())
						.AllowClear(false)
						.DisplayThumbnail(false)
						.DisplayUseSelected(false)
						.IsEnabled(IsEditable)
						.ToolTipText(GetMixToolTip(GET_MEMBER_NAME_CHECKED(FSoundControlBusMixStage, Bus)))
						.ObjectPath(this, &SSubsonicControlBusMixStageStrip::GetBusPath)
						.OnShouldFilterAsset(this, &SSubsonicControlBusMixStageStrip::ShouldFilterBus)
						.OnObjectChanged(this, &SSubsonicControlBusMixStageStrip::OnBusPicked)
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 2.0f, 0.0f, 0.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
							.ColorAndOpacity(FSlateColor::UseSubduedForeground())
							.Text(this, &SSubsonicControlBusMixStageStrip::GetParameterName)
							.ToolTipText(this, &SSubsonicControlBusMixStageStrip::GetParameterName)
							.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(SButton)
							.ButtonStyle(FAppStyle::Get(), "SimpleButton")
							.ContentPadding(2.0f)
							.IsFocusable(false)
							.ToolTipText(LOCTEXT("DeleteStageTooltip", "Delete stage"))
							.Visibility(this, &SSubsonicControlBusMixStageStrip::GetEditControlVisibility)
							.OnClicked(this, &SSubsonicControlBusMixStageStrip::OnRemoveClicked)
							[
								SNew(SImage)
								.Image(FAppStyle::GetBrush("Icons.Delete"))
								.ColorAndOpacity(FSlateColor::UseForeground())
							]
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Center)
					.Padding(0.0f, 6.0f)
					[
						SAssignNew(FaderSlot, SBox)
						[
							BuildFader(Bus)
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Center)
					.Padding(0.0f, 0.0f, 0.0f, 6.0f)
					[
						BuildValueEntry()
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						BuildTimeEntry(EStageField::AttackTime, LOCTEXT("AttackCaption", "Attack"), GetMixToolTip(GET_MEMBER_NAME_CHECKED(FSoundModulationMixValue, AttackTime)))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 2.0f, 0.0f, 0.0f)
					[
						BuildTimeEntry(EStageField::ReleaseTime, LOCTEXT("ReleaseCaption", "Release"), GetMixToolTip(GET_MEMBER_NAME_CHECKED(FSoundModulationMixValue, ReleaseTime)))
					]
				]
			]
		];
	}

	SSubsonicControlBusMixStageStrip::~SSubsonicControlBusMixStageStrip() = default;

	void SSubsonicControlBusMixStageStrip::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
	{
		SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

		// An edit to the bus's parameter, or to the parameter's range, changes what the fader draws.
		const ControlBusMixCardModel::FFaderSpec Spec = ControlBusMixCardModel::GetFaderSpec(GetBus());
		if (!PendingGesture && !Spec.Matches(BuiltSpec))
		{
			FaderSlot->SetContent(BuildFader(GetBus()));
		}

		const float Target = ReadField(ControlBusMixCardModel::EStageField::Target);
		if (Target != DrawnTarget && !PendingGesture)
		{
			DrawnTarget = Target;
			Fader->SetValue(Target);
		}
	}

	TSharedRef<SWidget> SSubsonicControlBusMixStageStrip::BuildFader(const USoundControlBus* Bus)
	{
		BuiltSpec = ControlBusMixCardModel::GetFaderSpec(Bus);

		Fader = SNew(SSubsonicMixFader)
			.ToolTipText(ControlBusMixCardModel::GetMixToolTip(GET_MEMBER_NAME_CHECKED(FSoundModulationMixValue, TargetValue)))
			.Spec(BuiltSpec)
			.IsEnabled(IsEditable)
			.OnMouseCaptureBegin(this, &SSubsonicControlBusMixStageStrip::OnFaderCaptureBegin)
			.OnMouseCaptureEnd(this, &SSubsonicControlBusMixStageStrip::OnFaderCaptureEnd)
			.OnValueChanged(this, &SSubsonicControlBusMixStageStrip::OnFaderChanged)
			.OnValueCommitted(this, &SSubsonicControlBusMixStageStrip::OnFaderCommitted);

		DrawnTarget = ReadField(ControlBusMixCardModel::EStageField::Target);
		Fader->SetValue(DrawnTarget);

		return Fader.ToSharedRef();
	}

	TSharedRef<SWidget> SSubsonicControlBusMixStageStrip::BuildValueEntry()
	{
		return SNew(SHorizontalBox)
			.ToolTipText(ControlBusMixCardModel::GetMixToolTip(GET_MEMBER_NAME_CHECKED(FSoundModulationMixValue, TargetValue)))
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(72.0f)
				[
					SNew(SNumericEntryBox<float>)
					.IsEnabled(IsEditable)
					.AllowSpin(false)
					.MinValue(this, &SSubsonicControlBusMixStageStrip::GetValueMin)
					.MaxValue(this, &SSubsonicControlBusMixStageStrip::GetValueMax)
					.MaxFractionalDigits(this, &SSubsonicControlBusMixStageStrip::GetValueFractionalDigits)
					.Value(this, &SSubsonicControlBusMixStageStrip::GetTargetValue)
					.OnValueCommitted(this, &SSubsonicControlBusMixStageStrip::OnTargetTyped)
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(3.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(this, &SSubsonicControlBusMixStageStrip::GetValueUnits)
			];
	}

	TSharedRef<SWidget> SSubsonicControlBusMixStageStrip::BuildTimeEntry(ControlBusMixCardModel::EStageField Field, const FText& Caption, const FText& ToolTip)
	{
		return SNew(SHorizontalBox)
			.ToolTipText(ToolTip)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(Caption)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(56.0f)
				[
					SNew(SNumericEntryBox<float>)
					.IsEnabled(IsEditable)
					.AllowSpin(true)
					.AllowWheel(false)
					.MinValue(0.0f)
					.MinSliderValue(0.0f)
					.Delta(0.01f)
					.MaxFractionalDigits(ControlBusMixerViewPrivate::TimeFractionalDigits)
					.Value(this, &SSubsonicControlBusMixStageStrip::GetTimeValue, Field)
					.OnBeginSliderMovement(this, &SSubsonicControlBusMixStageStrip::OnTimeDragBegin, Field)
					.OnValueChanged(this, &SSubsonicControlBusMixStageStrip::OnTimeChanged, Field)
					.OnEndSliderMovement(this, &SSubsonicControlBusMixStageStrip::OnTimeDragEnd, Field)
					.OnValueCommitted(this, &SSubsonicControlBusMixStageStrip::OnTimeCommitted, Field)
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(3.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(LOCTEXT("SecondsUnit", "s"))
			];
	}

	TOptional<float> SSubsonicControlBusMixStageStrip::GetTargetValue() const
	{
		return ReadField(ControlBusMixCardModel::EStageField::Target);
	}

	TOptional<float> SSubsonicControlBusMixStageStrip::GetValueMin() const
	{
		return BuiltSpec.UnitMin;
	}

	TOptional<float> SSubsonicControlBusMixStageStrip::GetValueMax() const
	{
		return BuiltSpec.UnitMax;
	}

	TOptional<int32> SSubsonicControlBusMixStageStrip::GetValueFractionalDigits() const
	{
		return BuiltSpec.FractionalDigits;
	}

	FText SSubsonicControlBusMixStageStrip::GetValueUnits() const
	{
		return BuiltSpec.Units;
	}

	void SSubsonicControlBusMixStageStrip::OnTargetTyped(float Value, ETextCommit::Type CommitType)
	{
		// An open fader drag owns the value, so a commit from focus moving to the fader is dropped.
		const bool bIsDraggingFader = PendingGesture && PendingGesture->GetField() == ControlBusMixCardModel::EStageField::Target;
		if (bIsDraggingFader)
		{
			return;
		}

		const float Current = ReadField(ControlBusMixCardModel::EStageField::Target);
		if (ControlBusMixerViewPrivate::IsUnchangedEntry(Value, CommitType, Current, BuiltSpec.FractionalDigits))
		{
			return;
		}

		if (USoundControlBusMix* ResolvedMix = Mix.Get())
		{
			ControlBusMixCardModel::SetStageField(*ResolvedMix, StageIndex, ControlBusMixCardModel::EStageField::Target, Value);
		}
	}

	const USoundControlBus* SSubsonicControlBusMixStageStrip::GetBus() const
	{
		const USoundControlBusMix* ResolvedMix = Mix.Get();
		if (!ResolvedMix || !ResolvedMix->MixStages.IsValidIndex(StageIndex))
		{
			return nullptr;
		}

		return ResolvedMix->MixStages[StageIndex].Bus;
	}

	FText SSubsonicControlBusMixStageStrip::GetParameterName() const
	{
		const USoundControlBus* Bus = GetBus();
		const USoundModulationParameter* Parameter = Bus ? Bus->Parameter.Get() : nullptr;
		return Parameter ? FText::FromString(Parameter->GetName()) : LOCTEXT("NoParameter", "No parameter");
	}

	FString SSubsonicControlBusMixStageStrip::GetBusPath() const
	{
		const USoundControlBus* Bus = GetBus();
		return Bus ? Bus->GetPathName() : FString();
	}

	bool SSubsonicControlBusMixStageStrip::ShouldFilterBus(const FAssetData& Asset) const
	{
		const USoundControlBusMix* ResolvedMix = Mix.Get();
		return !ResolvedMix || ControlBusMixCardModel::HasStageFor(*ResolvedMix, Asset);
	}

	void SSubsonicControlBusMixStageStrip::OnBusPicked(const FAssetData& Asset)
	{
		USoundControlBusMix* ResolvedMix = Mix.Get();
		USoundControlBus* Bus = Cast<USoundControlBus>(Asset.GetAsset());
		if (ResolvedMix && Bus)
		{
			ControlBusMixCardModel::SetStageBus(*ResolvedMix, StageIndex, *Bus);
		}
	}

	EVisibility SSubsonicControlBusMixStageStrip::GetEditControlVisibility() const
	{
		return IsEditable.Get(true) ? EVisibility::Visible : EVisibility::Collapsed;
	}

	TOptional<float> SSubsonicControlBusMixStageStrip::GetTimeValue(ControlBusMixCardModel::EStageField Field) const
	{
		return ReadField(Field);
	}

	float SSubsonicControlBusMixStageStrip::ReadField(ControlBusMixCardModel::EStageField Field) const
	{
		const USoundControlBusMix* ResolvedMix = Mix.Get();
		return ResolvedMix ? ControlBusMixCardModel::ReadStageField(*ResolvedMix, StageIndex, Field) : 0.0f;
	}

	void SSubsonicControlBusMixStageStrip::OnFaderCaptureBegin()
	{
		if (USoundControlBusMix* ResolvedMix = Mix.Get())
		{
			PendingGesture = MakeUnique<ControlBusMixCardModel::FStageFieldGesture>(*ResolvedMix, StageIndex, ControlBusMixCardModel::EStageField::Target);
		}
	}

	void SSubsonicControlBusMixStageStrip::OnFaderCaptureEnd()
	{
		PendingGesture.Reset();
	}

	void SSubsonicControlBusMixStageStrip::OnFaderChanged(float UnitValue)
	{
		DrawnTarget = UnitValue;

		const bool bIsDraggingFader = PendingGesture && PendingGesture->GetField() == ControlBusMixCardModel::EStageField::Target;
		if (bIsDraggingFader)
		{
			PendingGesture->Update(UnitValue);
			return;
		}

		// Wheel and typed values arrive outside a drag and commit at once.
		if (USoundControlBusMix* ResolvedMix = Mix.Get())
		{
			ControlBusMixCardModel::SetStageField(*ResolvedMix, StageIndex, ControlBusMixCardModel::EStageField::Target, UnitValue);
		}
	}

	void SSubsonicControlBusMixStageStrip::OnFaderCommitted(float UnitValue)
	{
		const bool bIsDraggingFader = PendingGesture && PendingGesture->GetField() == ControlBusMixCardModel::EStageField::Target;
		if (bIsDraggingFader)
		{
			PendingGesture->Commit(UnitValue);
			PendingGesture.Reset();
		}
	}

	FReply SSubsonicControlBusMixStageStrip::OnRemoveClicked()
	{
		if (USoundControlBusMix* ResolvedMix = Mix.Get())
		{
			ControlBusMixCardModel::RemoveStage(*ResolvedMix, StageIndex);
		}
		return FReply::Handled();
	}

	void SSubsonicControlBusMixStageStrip::OnTimeChanged(float Value, ControlBusMixCardModel::EStageField Field)
	{
		if (PendingGesture && PendingGesture->GetField() == Field)
		{
			PendingGesture->Update(Value);
		}
	}

	void SSubsonicControlBusMixStageStrip::OnTimeCommitted(float Value, ETextCommit::Type CommitType, ControlBusMixCardModel::EStageField Field)
	{
		// A drag on this field ends here too, since a drag that loses capture never reaches OnTimeDragEnd.
		if (PendingGesture && PendingGesture->GetField() == Field)
		{
			PendingGesture->Commit(Value);
			PendingGesture.Reset();
			return;
		}

		if (ControlBusMixerViewPrivate::IsUnchangedEntry(Value, CommitType, ReadField(Field), ControlBusMixerViewPrivate::TimeFractionalDigits))
		{
			return;
		}

		if (USoundControlBusMix* ResolvedMix = Mix.Get())
		{
			ControlBusMixCardModel::SetStageField(*ResolvedMix, StageIndex, Field, Value);
		}
	}

	void SSubsonicControlBusMixStageStrip::OnTimeDragBegin(ControlBusMixCardModel::EStageField Field)
	{
		if (USoundControlBusMix* ResolvedMix = Mix.Get())
		{
			PendingGesture = MakeUnique<ControlBusMixCardModel::FStageFieldGesture>(*ResolvedMix, StageIndex, Field);
		}
	}

	void SSubsonicControlBusMixStageStrip::OnTimeDragEnd(float Value, ControlBusMixCardModel::EStageField Field)
	{
		if (PendingGesture && PendingGesture->GetField() == Field)
		{
			PendingGesture->Commit(Value);
			PendingGesture.Reset();
		}
	}

	void SSubsonicControlBusMixerView::Construct(const FArguments& InArgs)
	{
		Mix = InArgs._Mix;
		ReadOnlyReason = InArgs._ReadOnlyReason;
		CachedReadOnlyReason = ReadOnlyReason.Get();

		if (const USoundControlBusMix* ResolvedMix = Mix.Get())
		{
			OtherReferencers = ControlBusMixCardModel::GetOtherReferencers(*ResolvedMix, InArgs._ExcludedReferencer);
			bIsAssetMix = !ControlBusMixCardModel::IsSubobjectMix(*ResolvedMix);
		}

		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 4.0f)
			[
				BuildReadOnlyHint()
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 4.0f)
			[
				BuildAssetWarning()
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 4.0f)
			[
				BuildMixSettings()
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SScrollBox)
				.Orientation(Orient_Horizontal)
				+ SScrollBox::Slot()
				[
					SAssignNew(StripBox, SHorizontalBox)
				]
			]
		];

		RebuildStrips();
	}

	void SSubsonicControlBusMixerView::OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
	{
		bIsAcceptingBusDrag = false;

		const TArray<FAssetData> Buses = ControlBusMixerViewPrivate::GetDraggedBuses(DragDropEvent);
		if (!IsEditable() || Buses.IsEmpty())
		{
			return;
		}

		bIsAcceptingBusDrag = Algo::AnyOf(Buses, [this](const FAssetData& Bus)
		{
			return !ShouldFilterBus(Bus);
		});

		// Every dragged bus already has a stage, so say why the drop is refused.
		const TSharedPtr<FAssetDragDropOp> AssetOperation = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
		if (!bIsAcceptingBusDrag && AssetOperation.IsValid())
		{
			AssetOperation->SetToolTip(LOCTEXT("BusAlreadyInMix", "Already in the mix"), FAppStyle::GetBrush("Graph.ConnectorFeedback.Error"));
		}
	}

	void SSubsonicControlBusMixerView::OnDragLeave(const FDragDropEvent& DragDropEvent)
	{
		bIsAcceptingBusDrag = false;

		const TSharedPtr<FAssetDragDropOp> AssetOperation = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
		if (AssetOperation.IsValid())
		{
			AssetOperation->ResetToDefaultToolTip();
		}
	}

	FReply SSubsonicControlBusMixerView::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
	{
		return bIsAcceptingBusDrag ? FReply::Handled() : FReply::Unhandled();
	}

	FReply SSubsonicControlBusMixerView::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
	{
		const bool bWasAccepting = bIsAcceptingBusDrag;
		bIsAcceptingBusDrag = false;
		if (!bWasAccepting)
		{
			return FReply::Unhandled();
		}

		const FScopedTransaction Transaction(LOCTEXT("AddStages", "Add Mix Stages"));
		for (const FAssetData& Asset : ControlBusMixerViewPrivate::GetDraggedBuses(DragDropEvent))
		{
			AddStage(Cast<USoundControlBus>(Asset.GetAsset()));
		}
		return FReply::Handled();
	}

	void SSubsonicControlBusMixerView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
	{
		SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

		CachedReadOnlyReason = ReadOnlyReason.Get();

		const USoundControlBusMix* ResolvedMix = Mix.Get();
		if (!ResolvedMix)
		{
			return;
		}

		bool bStagesChanged = ResolvedMix->MixStages.Num() != BuiltBuses.Num();
		for (int32 Index = 0; !bStagesChanged && Index < BuiltBuses.Num(); ++Index)
		{
			bStagesChanged = BuiltBuses[Index] != ResolvedMix->MixStages[Index].Bus;
		}

		if (bStagesChanged)
		{
			RebuildStrips();
		}
	}

	TSharedRef<SWidget> SSubsonicControlBusMixerView::BuildAddStageSlot()
	{
		return SNew(SBox)
			.VAlign(VAlign_Center)
			.Padding(4.0f, 0.0f)
			.Visibility(this, &SSubsonicControlBusMixerView::GetEditControlVisibility)
			[
				SNew(SSubsonicAssetSlot)
				.AllowedClass(USoundControlBus::StaticClass())
				.Hint(LOCTEXT("AddStageHint", "Add stage"))
				.PickerToolTipText(LOCTEXT("AddStageTooltip", "Pick a Control Bus, or drop one on the mixer view."))
				.IsDropTarget(this, &SSubsonicControlBusMixerView::IsAcceptingBusDrag)
				.OnShouldFilterAsset(this, &SSubsonicControlBusMixerView::ShouldFilterBus)
				.OnAssetPicked(this, &SSubsonicControlBusMixerView::OnBusPicked)
			];
	}

	TSharedRef<SWidget> SSubsonicControlBusMixerView::BuildMixSettings()
	{
		return SNew(SHorizontalBox)
			.IsEnabled(this, &SSubsonicControlBusMixerView::IsEditable)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.ToolTipText(ControlBusMixCardModel::GetMixToolTip(GET_MEMBER_NAME_CHECKED(USoundControlBusMix, Duration)))
				.IsChecked(this, &SSubsonicControlBusMixerView::GetTimedState)
				.OnCheckStateChanged(this, &SSubsonicControlBusMixerView::OnTimedChanged)
				.Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f))
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					.Text(LOCTEXT("DurationCaption", "Duration"))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SBox)
				.WidthOverride(56.0f)
				[
					SNew(SNumericEntryBox<float>)
					.ToolTipText(ControlBusMixCardModel::GetMixToolTip(GET_MEMBER_NAME_CHECKED(USoundControlBusMix, Duration)))
					.IsEnabled(this, &SSubsonicControlBusMixerView::IsTimed)
					.AllowSpin(false)
					.MinValue(0.0f)
					.MaxFractionalDigits(ControlBusMixerViewPrivate::TimeFractionalDigits)
					.Value(this, &SSubsonicControlBusMixerView::GetDuration)
					.OnValueCommitted(this, &SSubsonicControlBusMixerView::OnDurationCommitted)
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(3.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(LOCTEXT("DurationSecondsUnit", "s"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(12.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SCheckBox)
				.ToolTipText(ControlBusMixCardModel::GetMixToolTip(GET_MEMBER_NAME_CHECKED(USoundControlBusMix, bRetriggerOnActivation)))
				.IsChecked(this, &SSubsonicControlBusMixerView::GetRetriggerState)
				.OnCheckStateChanged(this, &SSubsonicControlBusMixerView::OnRetriggerChanged)
				.Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f))
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					.Text(LOCTEXT("Retrigger", "Retrigger"))
				]
			];
	}

	TOptional<float> SSubsonicControlBusMixerView::GetDuration() const
	{
		const USoundControlBusMix* ResolvedMix = Mix.Get();
		if (!ResolvedMix)
		{
			return { };
		}

		return static_cast<float>(ResolvedMix->Duration);
	}

	ECheckBoxState SSubsonicControlBusMixerView::GetRetriggerState() const
	{
		const USoundControlBusMix* ResolvedMix = Mix.Get();
		return ResolvedMix && ResolvedMix->bRetriggerOnActivation ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}

	ECheckBoxState SSubsonicControlBusMixerView::GetTimedState() const
	{
		return IsTimed() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}

	bool SSubsonicControlBusMixerView::IsTimed() const
	{
		const USoundControlBusMix* ResolvedMix = Mix.Get();
		return ResolvedMix && ResolvedMix->Duration >= 0.0;
	}

	void SSubsonicControlBusMixerView::OnDurationCommitted(float Value, ETextCommit::Type CommitType)
	{
		USoundControlBusMix* ResolvedMix = Mix.Get();
		if (!ResolvedMix)
		{
			return;
		}

		if (ControlBusMixerViewPrivate::IsUnchangedEntry(Value, CommitType, ResolvedMix->Duration, ControlBusMixerViewPrivate::TimeFractionalDigits))
		{
			return;
		}

		ControlBusMixCardModel::SetMixDuration(*ResolvedMix, FMath::Max(0.0f, Value));
	}

	void SSubsonicControlBusMixerView::OnRetriggerChanged(ECheckBoxState State)
	{
		if (USoundControlBusMix* ResolvedMix = Mix.Get())
		{
			ControlBusMixCardModel::SetMixRetrigger(*ResolvedMix, State == ECheckBoxState::Checked);
		}
	}

	void SSubsonicControlBusMixerView::OnTimedChanged(ECheckBoxState State)
	{
		USoundControlBusMix* ResolvedMix = Mix.Get();
		if (!ResolvedMix)
		{
			return;
		}

		// Re-checking restores the last timed Duration, so a toggle round trip loses nothing.
		if (State == ECheckBoxState::Checked)
		{
			ControlBusMixCardModel::SetMixDuration(*ResolvedMix, LastTimedDuration);
		}
		else
		{
			if (IsTimed())
			{
				LastTimedDuration = ResolvedMix->Duration;
			}
			ControlBusMixCardModel::SetMixDuration(*ResolvedMix, -1.0);
		}
	}

	TSharedRef<SWidget> SSubsonicControlBusMixerView::BuildReadOnlyHint()
	{
		return SNew(SHorizontalBox)
			.Visibility(this, &SSubsonicControlBusMixerView::GetReadOnlyHintVisibility)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Lock"))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.DesiredSizeOverride(FVector2D(12.0f, 12.0f))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(this, &SSubsonicControlBusMixerView::GetReadOnlyReason)
				.AutoWrapText(true)
			];
	}

	TSharedRef<SWidget> SSubsonicControlBusMixerView::BuildAssetWarning()
	{
		const USoundControlBusMix* ResolvedMix = Mix.Get();
		const FText AssetName = ResolvedMix ? FText::FromString(ResolvedMix->GetName()) : FText::GetEmpty();
		const FText AssetPath = ResolvedMix ? FText::FromString(ResolvedMix->GetPathName()) : FText::GetEmpty();

		FText Message = FText::Format(LOCTEXT("AssetWarningFormat", "Edits here change the mix asset {0}."), AssetName);
		FText ToolTip = FText::Format(LOCTEXT("AssetWarningTooltip", "This action uses the mix asset {0}, so edits here change the asset."), AssetPath);
		if (!OtherReferencers.IsEmpty())
		{
			TArray<FString> ReferencerNames;
			Algo::Transform(OtherReferencers, ReferencerNames, [](FName PackageName)
			{
				return PackageName.ToString();
			});
			const FString ReferencerList = FString::Join(ReferencerNames, TEXT("\n"));

			Message = FText::Format(LOCTEXT("SharedAssetWarningFormat", "Edits here change the mix asset {0}, which {1} other {1}|plural(one=asset uses,other=assets use)."), AssetName, OtherReferencers.Num());
			ToolTip = FText::Format(LOCTEXT("SharedAssetWarningTooltip", "{0}\n\nAlso used by:\n{1}\n\nFrom the Asset Registry: saved references only. Code, config and unsaved changes aren't counted."), ToolTip, FText::FromString(ReferencerList));
		}

		return SNew(SHorizontalBox)
			.Visibility(this, &SSubsonicControlBusMixerView::GetAssetWarningVisibility)
			.ToolTipText(ToolTip)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Warning"))
				.DesiredSizeOverride(FVector2D(12.0f, 12.0f))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.Text(Message)
				.AutoWrapText(true)
			];
	}

	void SSubsonicControlBusMixerView::AddStage(USoundControlBus* Bus)
	{
		USoundControlBusMix* ResolvedMix = Mix.Get();
		if (ResolvedMix && Bus)
		{
			ControlBusMixCardModel::AddStage(*ResolvedMix, *Bus);
		}
	}

	EVisibility SSubsonicControlBusMixerView::GetAssetWarningVisibility() const
	{
		return bIsAssetMix && IsEditable() ? EVisibility::Visible : EVisibility::Collapsed;
	}

	EVisibility SSubsonicControlBusMixerView::GetEditControlVisibility() const
	{
		return IsEditable() ? EVisibility::Visible : EVisibility::Collapsed;
	}

	EVisibility SSubsonicControlBusMixerView::GetReadOnlyHintVisibility() const
	{
		return IsEditable() ? EVisibility::Collapsed : EVisibility::Visible;
	}

	bool SSubsonicControlBusMixerView::IsAcceptingBusDrag() const
	{
		return bIsAcceptingBusDrag;
	}

	bool SSubsonicControlBusMixerView::IsEditable() const
	{
		return CachedReadOnlyReason.IsEmpty();
	}

	FText SSubsonicControlBusMixerView::GetReadOnlyReason() const
	{
		return CachedReadOnlyReason;
	}

	void SSubsonicControlBusMixerView::OnBusPicked(const FAssetData& Asset)
	{
		AddStage(Cast<USoundControlBus>(Asset.GetAsset()));
	}

	void SSubsonicControlBusMixerView::RebuildStrips()
	{
		using namespace ControlBusMixerViewPrivate;

		StripBox->ClearChildren();
		BuiltBuses.Reset();

		const USoundControlBusMix* ResolvedMix = Mix.Get();
		if (!ResolvedMix)
		{
			return;
		}

		const TAttribute<bool> IsStripEditable = TAttribute<bool>::CreateSP(this, &SSubsonicControlBusMixerView::IsEditable);
		for (int32 Index = 0; Index < ResolvedMix->MixStages.Num(); ++Index)
		{
			BuiltBuses.Add(ResolvedMix->MixStages[Index].Bus.Get());
			StripBox->AddSlot()
				.AutoWidth()
				.Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					SNew(SSubsonicControlBusMixStageStrip)
					.Mix(Mix)
					.StageIndex(Index)
					.IsEditable(IsStripEditable)
				];
		}

		if (ResolvedMix->MixStages.IsEmpty())
		{
			StripBox->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					MakeHint(LOCTEXT("NoStagesHint", "No stages"))
				];
		}

		StripBox->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				BuildAddStageSlot()
			];
	}

	bool SSubsonicControlBusMixerView::ShouldFilterBus(const FAssetData& Asset) const
	{
		const USoundControlBusMix* ResolvedMix = Mix.Get();
		return !ResolvedMix || ControlBusMixCardModel::HasStageFor(*ResolvedMix, Asset);
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
