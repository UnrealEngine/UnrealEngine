// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Layout/Visibility.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "SubsonicControlBusMixActionEventViewCustomization.h"
#include "Styling/SlateTypes.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Types/SlateEnums.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SHorizontalBox;
class USoundControlBus;
class USoundControlBusMix;
struct FAssetData;

namespace UE::Subsonic::Editor
{
	class SSubsonicMixFader;
}

namespace UE::Subsonic::Editor
{
	// One Control Bus Mix stage as a fader strip.
	class SSubsonicControlBusMixStageStrip : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicControlBusMixStageStrip)
			: _StageIndex(INDEX_NONE)
			, _IsEditable(true)
		{ }
			SLATE_ARGUMENT(TWeakObjectPtr<USoundControlBusMix>, Mix)
			SLATE_ARGUMENT(int32, StageIndex)
			SLATE_ATTRIBUTE(bool, IsEditable)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
		virtual ~SSubsonicControlBusMixStageStrip() override;

		// SWidget
		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	private:
		TSharedRef<SWidget> BuildFader(const USoundControlBus* Bus);
		TSharedRef<SWidget> BuildValueEntry();
		TSharedRef<SWidget> BuildTimeEntry(ControlBusMixCardModel::EStageField Field, const FText& Caption, const FText& ToolTip);

		EVisibility GetEditControlVisibility() const;
		const USoundControlBus* GetBus() const;
		TOptional<float> GetTargetValue() const;
		TOptional<float> GetValueMax() const;
		TOptional<float> GetValueMin() const;
		TOptional<int32> GetValueFractionalDigits() const;
		FText GetValueUnits() const;
		void OnTargetTyped(float Value, ETextCommit::Type CommitType);
		FString GetBusPath() const;
		FText GetParameterName() const;
		void OnBusPicked(const FAssetData& Asset);
		bool ShouldFilterBus(const FAssetData& Asset) const;
		TOptional<float> GetTimeValue(ControlBusMixCardModel::EStageField Field) const;
		float ReadField(ControlBusMixCardModel::EStageField Field) const;

		void OnFaderCaptureBegin();
		void OnFaderCaptureEnd();
		void OnFaderChanged(float UnitValue);
		void OnFaderCommitted(float UnitValue);
		FReply OnRemoveClicked();
		void OnTimeChanged(float Value, ControlBusMixCardModel::EStageField Field);
		void OnTimeCommitted(float Value, ETextCommit::Type CommitType, ControlBusMixCardModel::EStageField Field);
		void OnTimeDragBegin(ControlBusMixCardModel::EStageField Field);
		void OnTimeDragEnd(float Value, ControlBusMixCardModel::EStageField Field);

		TWeakObjectPtr<USoundControlBusMix> Mix;
		int32 StageIndex = INDEX_NONE;
		TAttribute<bool> IsEditable;

		TSharedPtr<SSubsonicMixFader> Fader;
		TSharedPtr<SBox> FaderSlot;

		// The spec the fader was built with, so a change to the bus's parameter rebuilds it.
		ControlBusMixCardModel::FFaderSpec BuiltSpec;

		// The target the fader last showed, so an edit from elsewhere (undo, the mix's own editor) moves it.
		float DrawnTarget = 0.0f;

		// The open drag, so it is one undo entry. Destroying the strip mid-drag commits it.
		TUniquePtr<ControlBusMixCardModel::FStageFieldGesture> PendingGesture;
	};

	// Mixer view of a Control Bus Mix's stages.
	class SSubsonicControlBusMixerView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicControlBusMixerView) { }
			SLATE_ARGUMENT(TWeakObjectPtr<USoundControlBusMix>, Mix)

			// Leaves the referencer out of the asset warning, e.g. the collection showing the mixer view.
			SLATE_ARGUMENT(FName, ExcludedReferencer)

			// Empty while the mixer view takes edits; otherwise shown, and the mixer view is read-only.
			SLATE_ATTRIBUTE(FText, ReadOnlyReason)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		// SWidget
		virtual void OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	private:
		TSharedRef<SWidget> BuildAddStageSlot();
		TSharedRef<SWidget> BuildAssetWarning();
		TSharedRef<SWidget> BuildMixSettings();
		TSharedRef<SWidget> BuildReadOnlyHint();

		void AddStage(USoundControlBus* Bus);
		TOptional<float> GetDuration() const;
		ECheckBoxState GetRetriggerState() const;
		ECheckBoxState GetTimedState() const;
		bool IsTimed() const;
		void OnDurationCommitted(float Value, ETextCommit::Type CommitType);
		void OnRetriggerChanged(ECheckBoxState State);
		void OnTimedChanged(ECheckBoxState State);
		EVisibility GetAssetWarningVisibility() const;
		EVisibility GetEditControlVisibility() const;
		EVisibility GetReadOnlyHintVisibility() const;
		bool IsAcceptingBusDrag() const;
		bool IsEditable() const;
		FText GetReadOnlyReason() const;
		void OnBusPicked(const FAssetData& Asset);
		void RebuildStrips();
		bool ShouldFilterBus(const FAssetData& Asset) const;

		TWeakObjectPtr<USoundControlBusMix> Mix;
		TAttribute<FText> ReadOnlyReason;

		// ReadOnlyReason, resolved once per tick because every strip polls it.
		FText CachedReadOnlyReason;

		TSharedPtr<SHorizontalBox> StripBox;

		// Each stage's bus as the strips were built, so a change to the stages rebuilds them.
		TArray<TWeakObjectPtr<USoundControlBus>> BuiltBuses;

		TArray<FName> OtherReferencers;
		bool bIsAssetMix = false;

		// Resolved on drag enter and cleared on leave or drop, so painting never inspects the drag.
		bool bIsAcceptingBusDrag = false;

		// The Duration to restore when Duration is re-checked.
		double LastTimedDuration = 1.0;
	};
} // namespace UE::Subsonic::Editor
