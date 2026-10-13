// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSubsonicPlayActionCard.h"

#include "AssetRegistry/AssetData.h"
#include "Containers/Array.h"
#include "ContentBrowserDelegates.h"
#include "Delegates/Delegate.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "GenericPlatform/ICursor.h"
#include "Input/DragAndDrop.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Layout/Geometry.h"
#include "Layout/Margin.h"
#include "Layout/SlateRect.h"
#include "Layout/Visibility.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "PropertyCustomizationHelpers.h"
#include "Rendering/DrawElements.h"
#include "Sound/SoundWave.h"
#include "SoundWaveLaneDataCache.h"
#include "SSubsonicParameterKnob.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/WidgetStyle.h"
#include "SubsonicPlayActionEventViewCustomization.h"
#include "SWaveformLane.h"
#include "Types/PaintArgs.h"
#include "WaveformLaneData.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/InvalidateWidgetReason.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicPlayActionCard"


namespace UE::Subsonic::Editor
{
	namespace PlayActionCardPrivate
	{
		// The body's lane stretches to the height of the card, which the knob bank sets, and never goes below this.
		constexpr float MinLaneHeight = 76.0f;
		constexpr float SummaryLaneHeight = 16.0f;
		constexpr float SummaryLaneWidth = 54.0f;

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

		FSlateColor GetColor(FName Name)
		{
			const ISlateStyle* Style = GetSubsonicStyle();
			return Style ? Style->GetSlateColor(Name) : FSlateColor::UseForeground();
		}

		// Lets drags on a lane's bars and fade ramps edit them; default-constructed, the lane is read-only.
		struct FLaneHandleEditing
		{
			FIsWaveformLaneHandleEditable IsHandleEditable;
			FSimpleDelegate OnHandleDragEnded;
			FOnWaveformLaneHandleDragged OnHandleDragged;
		};

		// The body's full lane shows its axis labels and envelope outline; the collapsed summary's mini lane is too
		// small for either. SWaveformLane checks its style, so a missing style set draws nothing instead.
		TSharedRef<SWidget> MakeLane(const USoundWave& Wave, float Height, bool bIsFullLane, const TAttribute<FWaveformLaneEnvelope>& Envelope, const FLaneHandleEditing& HandleEditing = FLaneHandleEditing())
		{
			const ISlateStyle* Style = GetSubsonicStyle();
			if (!Style)
			{
				return SNullWidget::NullWidget;
			}

			FSoundWaveLaneDataCache* Cache = FSoundWaveLaneDataCache::Get();
			return SNew(SWaveformLane)
				.bShowAxisLabels(bIsFullLane)
				.bShowEnvelope(bIsFullLane)
				.Data(Cache ? Cache->GetOrBuild(Wave) : nullptr)
				.Envelope(Envelope)
				.IsHandleEditable(HandleEditing.IsHandleEditable)
				.LaneHeight(Height)
				.OnHandleDragEnded(HandleEditing.OnHandleDragEnded)
				.OnHandleDragged(HandleEditing.OnHandleDragged)
				.Style(&Style->GetWidgetStyle<FWaveformLaneStyle>("SubsonicEditor.WaveformLane"));
		}

		// Re-reads the action each frame, so the lane follows the knobs and Details edits alike.
		TAttribute<FWaveformLaneEnvelope> MakeLaneEnvelopeAttribute(const FActionEventViewContext& Context)
		{
			return TAttribute<FWaveformLaneEnvelope>::CreateLambda([Context]()
			{
				const FSubsonicEventAction_GeneratorSourcePlay* Action = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
				return Action ? PlayActionCardModel::MakeLaneEnvelope(Action->Parameters) : FWaveformLaneEnvelope();
			});
		}

		// The dragged asset when the operation carries exactly one and it is an exact USoundWave, else null.
		// Points into the event's operation.
		const FAssetData* FindDraggedWave(const FDragDropEvent& DragDropEvent)
		{
			const TSharedPtr<FAssetDragDropOp> AssetOperation = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
			if (!AssetOperation.IsValid())
			{
				return nullptr;
			}

			const TArray<FAssetData>& Assets = AssetOperation->GetAssets();
			return Assets.Num() == 1 && PlayActionCardModel::IsWaveAsset(Assets[0]) ? &Assets[0] : nullptr;
		}

		const FSubsonicEventAction_GeneratorSourcePlay* FindPlayAction(const FActionEventViewContext& Context)
		{
			return Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
		}

		// False on a read-only row, and while a binding drives the knob's field.
		bool CanEditKnob(const FActionEventViewContext& Context, PlayActionCardModel::EKnob Knob)
		{
			const FSubsonicEventAction_GeneratorSourcePlay* Action = FindPlayAction(Context);
			return Action && !Context.bIsReadOnly && !PlayActionCardModel::IsKnobBound(*Action, Knob);
		}

		// False on a read-only row, and while a binding drives the Sound.
		bool CanEditSound(const FActionEventViewContext& Context)
		{
			const FSubsonicEventAction_GeneratorSourcePlay* Action = FindPlayAction(Context);
			return Action && PlayActionCardModel::CanAcceptWave(*Action, Context.bIsReadOnly);
		}

		FText FormatWaveInfo(const USoundWave& Wave)
		{
			FNumberFormattingOptions DurationFormat;
			DurationFormat.MinimumFractionalDigits = 2;
			DurationFormat.MaximumFractionalDigits = 2;

			FText Channels;
			switch (Wave.NumChannels)
			{
				case 1:
					Channels = LOCTEXT("MonoChannels", "Mono");
					break;

				case 2:
					Channels = LOCTEXT("StereoChannels", "Stereo");
					break;

				default:
					Channels = FText::Format(LOCTEXT("MultiChannels", "{0} ch"), Wave.NumChannels);
					break;
			}

			return FText::Format(LOCTEXT("WaveInfo", "{0} s, {1}"), FText::AsNumber(Wave.Duration, &DurationFormat), Channels);
		}

		TSharedRef<SWidget> MakeHint(const FText& Hint)
		{
			return SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(Hint);
		}

		// A one pixel dashed, rounded outline painted over its content. While IsMarching holds, the dashes walk
		// the outline.
		class SDashedBorder : public SCompoundWidget
		{
		public:
			SLATE_BEGIN_ARGS(SDashedBorder)
				: _CornerRadius(0.0f)
			{ }
				SLATE_DEFAULT_SLOT(FArguments, Content)
				SLATE_ATTRIBUTE(FSlateColor, BorderColor)
				SLATE_ARGUMENT(float, CornerRadius)
				SLATE_ATTRIBUTE(bool, IsMarching)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs)
			{
				BorderColor = InArgs._BorderColor;
				CornerRadius = InArgs._CornerRadius;
				IsMarching = InArgs._IsMarching;

				SetCanTick(IsMarching.IsSet());

				ChildSlot
				[
					InArgs._Content.Widget
				];
			}

			virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
			{
				// A cached paint would otherwise hold the dashes still, or keep them marching after the last frame.
				const bool bIsMarchingNow = IsMarching.Get(false);
				if (bIsMarchingNow || bWasMarching)
				{
					Invalidate(EInvalidateWidgetReason::Paint);
				}
				bWasMarching = bIsMarchingNow;
			}

			virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
			{
				constexpr float DashLength = 3.0f;
				constexpr float MarchSpeed = 16.0f;

				const int32 ContentLayerId = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);

				const FVector2f Size = AllottedGeometry.GetLocalSize();
				if (Size.X < 1.0f || Size.Y < 1.0f)
				{
					return ContentLayerId;
				}

				float DashOffset = 0.0f;
				if (IsMarching.Get(false))
				{
					DashOffset = FMath::Fmod(static_cast<float>(Args.GetCurrentTime()) * MarchSpeed, 2.0f * DashLength);
				}

				const ESlateDrawEffect DrawEffects = ShouldBeEnabled(bParentEnabled) ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
				const FLinearColor Tint = BorderColor.Get().GetColor(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint();
				FSlateDrawElement::MakeDashedLines(OutDrawElements, ContentLayerId + 1, AllottedGeometry.ToPaintGeometry(), MakeOutline(Size), DrawEffects, Tint, 1.0f, DashLength, DashOffset);

				return ContentLayerId + 1;
			}

		private:
			// Closed and clockwise, inset half a pixel so the line lands on pixel centers. Each corner is a few
			// chords of its arc.
			TArray<FVector2f> MakeOutline(const FVector2f& Size) const
			{
				constexpr int32 ChordsPerCorner = 4;

				const float Left = 0.5f;
				const float Top = 0.5f;
				const float Right = Size.X - 0.5f;
				const float Bottom = Size.Y - 0.5f;
				const float Radius = FMath::Clamp(CornerRadius, 0.0f, FMath::Min(Right - Left, Bottom - Top) * 0.5f);

				// A zero radius collapses each arc to its corner, which must stay a single point: the line builder
				// has no direction for a zero-length segment.
				const int32 NumChords = Radius > 0.0f ? ChordsPerCorner : 0;
				const float ChordAngle = NumChords > 0 ? HALF_PI / NumChords : 0.0f;

				// Starting top right, each arc begins where the previous edge ends.
				const FVector2f ArcCenters[] =
				{
					FVector2f(Right - Radius, Top + Radius),
					FVector2f(Right - Radius, Bottom - Radius),
					FVector2f(Left + Radius, Bottom - Radius),
					FVector2f(Left + Radius, Top + Radius)
				};

				TArray<FVector2f> Points;
				Points.Reserve(static_cast<int32>(UE_ARRAY_COUNT(ArcCenters)) * (NumChords + 1) + 1);

				float StartAngle = -HALF_PI;
				for (const FVector2f& ArcCenter : ArcCenters)
				{
					for (int32 Chord = 0; Chord <= NumChords; ++Chord)
					{
						const float Angle = StartAngle + Chord * ChordAngle;
						Points.Add(ArcCenter + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius);
					}
					StartAngle += HALF_PI;
				}
				// Copied first: Add refuses an element of the array it grows, which a reallocation would free.
				const FVector2f Start = Points[0];
				Points.Add(Start);

				return Points;
			}

			TAttribute<FSlateColor> BorderColor;
			TAttribute<bool> IsMarching;
			float CornerRadius = 0.0f;
			bool bWasMarching = false;
		};

		// Stands in for the Sound while the action has none. A click opens a picker of plain waves, and the outline
		// marches while the slot is hovered or its picker open, or while the card is taking a wave drag.
		class SEmptySoundSlot : public SCompoundWidget
		{
		public:
			SLATE_BEGIN_ARGS(SEmptySoundSlot) { }
				SLATE_ATTRIBUTE(bool, IsDropTarget)
				SLATE_EVENT(FOnAssetSelected, OnSoundPicked)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs)
			{
				IsDropTarget = InArgs._IsDropTarget;
				OnSoundPicked = InArgs._OnSoundPicked;

				AccentColor = GetColor("SubsonicEditor.Color.Accent");
				DropTargetBrush = GetBrush("SubsonicEventCollection.DropZone.DropTarget");
				OutlineColor = GetColor("SubsonicEventCollection.DropZone.Outline");

				ChildSlot
				[
					SAssignNew(PickerButton, SComboButton)
					.ButtonStyle(FAppStyle::Get(), "NoBorder")
					.ContentPadding(0.0f)
					.Cursor(EMouseCursor::Hand)
					.HasDownArrow(false)
					.IsFocusable(false)
					.ToolTipText(LOCTEXT("PickSoundTooltip", "Pick a SoundWave, or drop one here"))
					.OnGetMenuContent(this, &SEmptySoundSlot::MakePickerMenu)
					.ButtonContent()
					[
						SNew(SDashedBorder)
						.BorderColor_Lambda([this]()
						{
							return IsHighlighted() ? AccentColor : OutlineColor;
						})
						.CornerRadius(5.0f)
						.IsMarching(this, &SEmptySoundSlot::IsHighlighted)
						[
							SNew(SBorder)
							.BorderImage_Lambda([this]()
							{
								return IsDropTarget.Get(false) ? DropTargetBrush : FAppStyle::GetNoBrush();
							})
							.Padding(FMargin(10.0f, 8.0f))
							[
								SNew(SHorizontalBox)
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								[
									SNew(SImage)
									.Image(FAppStyle::GetBrush("Icons.PlusCircle"))
									.DesiredSizeOverride(FVector2D(14.0f, 14.0f))
									.ColorAndOpacity(this, &SEmptySoundSlot::GetContentColor)
								]
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								.Padding(6.0f, 0.0f, 0.0f, 0.0f)
								[
									SNew(STextBlock)
									.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
									.ColorAndOpacity(this, &SEmptySoundSlot::GetContentColor)
									.Text(LOCTEXT("EmptySoundSlotHint", "drop a sound here"))
								]
							]
						]
					]
				];
			}

		private:
			void ClosePicker()
			{
				if (PickerButton.IsValid())
				{
					PickerButton->SetIsOpen(false);
				}
			}

			FSlateColor GetContentColor() const
			{
				return IsHighlighted() ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground();
			}

			bool IsHighlighted() const
			{
				return IsHovered() || IsDropTarget.Get(false) || (PickerButton.IsValid() && PickerButton->IsOpen());
			}

			TSharedRef<SWidget> MakePickerMenu()
			{
				const TArray<const UClass*> AllowedClasses = { USoundWave::StaticClass() };
				const TArray<UFactory*> NoFactories;

				// AllowedClasses admits every subclass, and the action plays none of them.
				FOnShouldFilterAsset ShouldFilterAsset = FOnShouldFilterAsset::CreateLambda([](const FAssetData& Asset)
				{
					return !PlayActionCardModel::IsWaveAsset(Asset);
				});

				return PropertyCustomizationHelpers::MakeAssetPickerWithMenu(FAssetData(), false /* AllowClear */, AllowedClasses, NoFactories,
					MoveTemp(ShouldFilterAsset), OnSoundPicked, FSimpleDelegate::CreateSP(this, &SEmptySoundSlot::ClosePicker));
			}

			TAttribute<bool> IsDropTarget;
			FOnAssetSelected OnSoundPicked;
			TSharedPtr<SComboButton> PickerButton;

			FSlateColor AccentColor;
			const FSlateBrush* DropTargetBrush = nullptr;
			FSlateColor OutlineColor;
		};
	} // namespace PlayActionCardPrivate

	void SSubsonicPlayActionCard::Construct(const FArguments& InArgs)
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		Context = InArgs._Context;

		const FSubsonicEventAction_GeneratorSourcePlay* Action = FindPlayAction(Context);
		const USoundWave* Sound = Action ? Action->Context.GetSound() : nullptr;
		KnobTimeLimitSeconds = GetKnobTimeLimit(Sound);

		// The view is unavailable for any other Sound and for a selector, so the card would never show.
		if (!Action || !HasCard(*Action))
		{
			return;
		}

		TSharedRef<SVerticalBox> SoundBox = SNew(SVerticalBox);
		if (Sound && ResolveSoundKind(Sound) == ESoundKind::Wave)
		{
			if (FSoundWaveLaneDataCache* Cache = FSoundWaveLaneDataCache::Get())
			{
				Cache->OnInvalidated().AddSP(this, &SSubsonicPlayActionCard::OnLaneDataInvalidated);
			}

			SoundBox->AddSlot()
			.FillHeight(1.0f)
			[
				BuildLane(*Sound)
			];
		}
		else
		{
			SoundBox->AddSlot()
			.AutoHeight()
			[
				BuildEmptySlot()
			];
			SoundBox->AddSlot()
			.AutoHeight()
			[
				SNew(SBox)
				.Visibility_Lambda([this]()
				{
					return CanEditSound(Context) ? EVisibility::Collapsed : EVisibility::Visible;
				})
				[
					MakeHint(LOCTEXT("NoSoundHint", "No sound"))
				]
			];
		}

		ChildSlot
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SoundBox
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(12.0f, 0.0f, 0.0f, 0.0f)
			[
				BuildKnobBank()
			]
		];
	}

	bool SSubsonicPlayActionCard::CanAcceptWaveDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context)
	{
		return PlayActionCardPrivate::FindDraggedWave(DragDropEvent) && PlayActionCardPrivate::CanEditSound(Context);
	}

	bool SSubsonicPlayActionCard::DropWave(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context)
	{
		if (!CanAcceptWaveDrop(DragDropEvent, Context))
		{
			return false;
		}

		// A null Sound would clear the action's, so a wave that fails to load is refused instead.
		USoundWave* Sound = Cast<USoundWave>(PlayActionCardPrivate::FindDraggedWave(DragDropEvent)->GetAsset());
		if (!Sound)
		{
			return false;
		}

		SetSound(Context, Sound);
		return true;
	}

	void SSubsonicPlayActionCard::SetKnobValue(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobSpec& Spec, float Value)
	{
		using namespace PlayActionCardModel;

		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionCardPrivate::FindPlayAction(Context);
		if (!Action || IsKnobBound(*Action, Spec.Knob))
		{
			return;
		}

		const float KnobValue = ClampKnobToWindow(Spec, Action->Parameters, ClampKnobValue(Spec, Value));
		if (ReadKnobValue(Action->Parameters, Spec.Knob) == KnobValue)
		{
			return;
		}

		FScopedActionEdit Edit(Context, FText::Format(LOCTEXT("SetKnobTransaction", "Set {0}"), Spec.Caption), EActionEventViewMutation::Value);
		if (FSubsonicEventAction_GeneratorSourcePlay* MutableAction = Edit.GetMutableAction<FSubsonicEventAction_GeneratorSourcePlay>())
		{
			WriteKnobValue(MutableAction->Parameters, Spec.Knob, KnobValue);
		}
	}

	void SSubsonicPlayActionCard::SetSound(const FActionEventViewContext& Context, USoundWave* Sound)
	{
		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionCardPrivate::FindPlayAction(Context);
		const bool bIsHeld = Action && Action->Context.IsSoundMode<FGeneratorSourceSoundMode_Sound>() && Action->Context.GetSound() == Sound;
		if (!Action || bIsHeld || PlayActionCardModel::ResolveSoundKind(Sound) == PlayActionCardModel::ESoundKind::Other)
		{
			return;
		}

		FScopedActionEdit Edit(Context, LOCTEXT("SetSoundTransaction", "Set Sound"), EActionEventViewMutation::Structural);
		if (FSubsonicEventAction_GeneratorSourcePlay* MutableAction = Edit.GetMutableAction<FSubsonicEventAction_GeneratorSourcePlay>())
		{
			// A clear empties the one entry rather than removing it, so a binding on it keeps an entry to drive.
			MutableAction->Context.SetSoundMode(TInstancedStruct<FGeneratorSourceSoundMode>::Make<FGeneratorSourceSoundMode_Sound>());
			MutableAction->Context.Sounds = { Sound };
		}
	}

	void SSubsonicPlayActionCard::OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
	{
		bIsAcceptingWaveDrag = CanAcceptWaveDrop(DragDropEvent, Context);
	}

	void SSubsonicPlayActionCard::OnDragLeave(const FDragDropEvent& DragDropEvent)
	{
		bIsAcceptingWaveDrag = false;
	}

	FReply SSubsonicPlayActionCard::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
	{
		return bIsAcceptingWaveDrag ? FReply::Handled() : FReply::Unhandled();
	}

	FReply SSubsonicPlayActionCard::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
	{
		bIsAcceptingWaveDrag = false;
		return DropWave(DragDropEvent, Context) ? FReply::Handled() : FReply::Unhandled();
	}

	FReply SSubsonicPlayActionCard::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		// The row's own press handling would start an action drag from the body; the right button still
		// reaches the row for its context menu.
		return MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton ? FReply::Handled() : FReply::Unhandled();
	}

	FReply SSubsonicPlayActionCard::OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		// Preview, because the lanes and buttons consume the press before it would bubble here.
		if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			Context.OnRequestSelectRow.ExecuteIfBound();
		}

		return FReply::Unhandled();
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::BuildEmptySlot()
	{
		return SNew(PlayActionCardPrivate::SEmptySoundSlot)
			.IsDropTarget_Lambda([this]()
			{
				return bIsAcceptingWaveDrag;
			})
			.OnSoundPicked(this, &SSubsonicPlayActionCard::OnSoundPicked)
			.Visibility_Lambda([this]()
			{
				return PlayActionCardPrivate::CanEditSound(Context) ? EVisibility::Visible : EVisibility::Collapsed;
			});
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::BuildKnob(PlayActionCardModel::EKnob Knob)
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		const FKnobSpec Spec = GetKnobSpec(Knob, KnobTimeLimitSeconds);

		return SNew(SSubsonicParameterKnob)
			.ArcPosition_Lambda([this, Spec]()
			{
				const FSubsonicEventAction_GeneratorSourcePlay* Action = FindPlayAction(Context);
				return Action ? KnobValueToArcPosition(Spec, ReadKnobValue(Action->Parameters, Spec.Knob)) : 0.0f;
			})
			.Caption(Spec.Caption)
			.IsEdited_Lambda([this, Knob]()
			{
				const FSubsonicEventAction_GeneratorSourcePlay* Action = FindPlayAction(Context);
				return Action && IsKnobEdited(Action->Parameters, Knob);
			})
			.IsEnabled_Lambda([this, Knob]()
			{
				return CanEditKnob(Context, Knob);
			})
			.ToolTipText_Lambda([this, Spec]()
			{
				if (Context.bIsReadOnly)
				{
					return LOCTEXT("KnobReadOnlyTooltip", "Inherited: edit this on the ancestor that authors this action.");
				}

				const FSubsonicEventAction_GeneratorSourcePlay* Action = FindPlayAction(Context);
				const FName BoundParameter = Action ? Action->GetBoundParameterForProperty(GetKnobPropertyPath(Spec.Knob)) : NAME_None;
				if (!BoundParameter.IsNone())
				{
					return FText::Format(LOCTEXT("KnobBoundTooltip", "Parameter is currently bound to {0}"), FText::FromName(BoundParameter));
				}

				return Spec.Tooltip;
			})
			.ValueText_Lambda([this, Spec]()
			{
				const FSubsonicEventAction_GeneratorSourcePlay* Action = FindPlayAction(Context);
				return Action ? FormatKnobValue(Spec, ReadKnobValue(Action->Parameters, Spec.Knob)) : FText::GetEmpty();
			})
			.OnArcPositionChanged_Lambda([this, Spec](float ArcPosition)
			{
				OnKnobArcPositionChanged(Spec, ArcPosition);
			})
			.OnDragEnded_Lambda([this]()
			{
				PendingDragEdit.Reset();
			})
			.OnResetToDefault_Lambda([this, Spec]()
			{
				SetKnobValue(Context, Spec, GetKnobDefaultValue(Spec.Knob));
			})
			.OnValueTextCommitted_Lambda([this, Spec](const FText& Text, ETextCommit::Type)
			{
				if (const TOptional<float> Value = ParseKnobValue(Spec, Text))
				{
					SetKnobValue(Context, Spec, *Value);
				}
			});
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::BuildKnobBank()
	{
		using namespace PlayActionCardModel;

		// Three rows of three: the level and the window on top, pitch and the filters in the middle, the envelope
		// stages at the bottom.
		struct FKnobCell
		{
			EKnob Knob;
			int32 Column;
			int32 Row;
		};

		constexpr FKnobCell Cells[] =
		{
			{ EKnob::Volume, 0, 0 },
			{ EKnob::Start, 1, 0 },
			{ EKnob::Stop, 2, 0 },
			{ EKnob::Pitch, 0, 1 },
			{ EKnob::HighPass, 1, 1 },
			{ EKnob::LowPass, 2, 1 },
			{ EKnob::Attack, 0, 2 },
			{ EKnob::Decay, 1, 2 },
			{ EKnob::Release, 2, 2 }
		};

		TSharedRef<SGridPanel> Bank = SNew(SGridPanel);
		for (const FKnobCell& Cell : Cells)
		{
			Bank->AddSlot(Cell.Column, Cell.Row)
			.Padding(2.0f)
			[
				BuildKnob(Cell.Knob)
			];
		}

		return Bank;
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::BuildLane(const USoundWave& Wave)
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		const FSlateBrush* DragOverBrush = GetBrush("SubsonicEventCollection.SlotCard.DragOver");
		const FSlateBrush* SlotBrush = GetBrush("SubsonicEventCollection.SlotCard");

		FLaneHandleEditing HandleEditing;
		HandleEditing.IsHandleEditable = FIsWaveformLaneHandleEditable::CreateLambda([this](EWaveformLaneHandle Handle)
		{
			return CanEditKnob(Context, GetKnobForLaneHandle(Handle));
		});
		HandleEditing.OnHandleDragEnded = FSimpleDelegate::CreateSP(this, &SSubsonicPlayActionCard::OnLaneHandleDragEnded);
		HandleEditing.OnHandleDragged = FOnWaveformLaneHandleDragged::CreateSP(this, &SSubsonicPlayActionCard::OnLaneHandleDragged);

		return SNew(SBorder)
			.BorderImage_Lambda([this, DragOverBrush, SlotBrush]()
			{
				return bIsAcceptingWaveDrag ? DragOverBrush : SlotBrush;
			})
			.Padding(8.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 2.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						.Text(FText::FromName(Wave.GetFName()))
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					.Padding(6.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Text(FormatWaveInfo(Wave))
					]
				]
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					MakeLane(Wave, MinLaneHeight, true, MakeLaneEnvelopeAttribute(Context), HandleEditing)
				]
			];
	}

	void SSubsonicPlayActionCard::ApplyDragValue(const PlayActionCardModel::FKnobSpec& Spec, float Value)
	{
		using namespace PlayActionCardModel;

		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionCardPrivate::FindPlayAction(Context);
		if (!Action)
		{
			return;
		}

		const float KnobValue = ClampKnobToWindow(Spec, Action->Parameters, ClampKnobValue(Spec, Value));
		if (!PendingDragEdit.IsValid())
		{
			// Opened by the first change, so a press that moves nothing leaves no undo entry.
			if (ReadKnobValue(Action->Parameters, Spec.Knob) == KnobValue)
			{
				return;
			}

			PendingDragEdit = MakeUnique<FScopedActionEdit>(Context, FText::Format(LOCTEXT("SetKnobTransaction", "Set {0}"), Spec.Caption), EActionEventViewMutation::Value);
		}

		if (FSubsonicEventAction_GeneratorSourcePlay* MutableAction = PendingDragEdit->GetMutableAction<FSubsonicEventAction_GeneratorSourcePlay>())
		{
			WriteKnobValue(MutableAction->Parameters, Spec.Knob, KnobValue);
			Context.OnMutated.ExecuteIfBound(Context.ActionHandle, EActionEventViewMutation::Interactive);
		}
	}

	void SSubsonicPlayActionCard::OnKnobArcPositionChanged(const PlayActionCardModel::FKnobSpec& Spec, float ArcPosition)
	{
		ApplyDragValue(Spec, PlayActionCardModel::ArcPositionToKnobValue(Spec, ArcPosition));
	}

	void SSubsonicPlayActionCard::OnLaneDataInvalidated(const USoundWave& Wave)
	{
		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionCardPrivate::FindPlayAction(Context);
		if (Action && Action->Context.GetSound() == &Wave)
		{
			Context.OnRequestRefresh.ExecuteIfBound();
		}
	}

	void SSubsonicPlayActionCard::OnLaneHandleDragEnded()
	{
		PendingDragEdit.Reset();
	}

	void SSubsonicPlayActionCard::OnLaneHandleDragged(EWaveformLaneHandle Handle, float Value)
	{
		using namespace PlayActionCardModel;

		ApplyDragValue(GetKnobSpec(GetKnobForLaneHandle(Handle), KnobTimeLimitSeconds), LaneHandleValueToKnobValue(Handle, Value));
	}

	void SSubsonicPlayActionCard::OnSoundPicked(const FAssetData& Asset)
	{
		// The slot's picker offers no clear, so a null here is a wave that failed to load.
		if (USoundWave* Sound = Cast<USoundWave>(Asset.GetAsset()))
		{
			SetSound(Context, Sound);
		}
	}

	void SSubsonicPlayActionCardSummary::Construct(const FArguments& InArgs)
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		const FSubsonicEventAction_GeneratorSourcePlay* Action = FindPlayAction(InArgs._Context);
		const USoundWave* Sound = Action ? Action->Context.GetSound() : nullptr;

		if (!Sound)
		{
			ChildSlot
			[
				MakeHint(LOCTEXT("NoSoundHint", "No sound"))
			];
		}
		else if (ResolveSoundKind(Sound) == ESoundKind::Wave)
		{
			ChildSlot
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SBox)
					.WidthOverride(SummaryLaneWidth)
					.HeightOverride(SummaryLaneHeight)
					[
						MakeLane(*Sound, SummaryLaneHeight, false, MakeLaneEnvelopeAttribute(InArgs._Context))
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					.Text(FText::FromName(Sound->GetFName()))
				]
			];
		}

		// Any other Sound makes the view unavailable, so the summary would never show.
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
