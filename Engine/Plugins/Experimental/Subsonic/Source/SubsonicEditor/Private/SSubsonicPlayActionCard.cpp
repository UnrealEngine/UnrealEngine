// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSubsonicPlayActionCard.h"

#include "Algo/AnyOf.h"
#include "AssetRegistry/AssetData.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "ContentBrowserDelegates.h"
#include "Delegates/Delegate.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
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
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "MetasoundSource.h"
#include "Misc/Attribute.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Optional.h"
#include "PropertyCustomizationHelpers.h"
#include "Rendering/DrawElements.h"
#include "Settings/AudioToolkitFillPainterSettings.h"
#include "Settings/AudioToolkitKnobWidgetSettings.h"
#include "Settings/AudioToolkitValueControlSettings.h"
#include "Sound/SoundWave.h"
#include "SoundWaveLaneDataCache.h"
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
#include "Textures/SlateIcon.h"
#include "Types/PaintArgs.h"
#include "WaveformLaneData.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/InvalidateWidgetReason.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/SAudioToolkitKnobWidget.h"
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

		// A selector row's mini lane, and the editable lane the row opens to.
		constexpr float SelectorRowLaneHeight = 12.0f;
		constexpr float SelectorRowLaneWidth = 52.0f;
		constexpr float SelectorRowOpenLaneHeight = 64.0f;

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

		// The assets the drag carries, or none for any other operation. Points into the event's operation.
		TConstArrayView<FAssetData> GetDraggedAssets(const FDragDropEvent& DragDropEvent)
		{
			const TSharedPtr<FAssetDragDropOp> AssetOperation = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
			return AssetOperation.IsValid() ? TConstArrayView<FAssetData>(AssetOperation->GetAssets()) : TConstArrayView<FAssetData>();
		}

		// Pickers list USoundWave and its subclasses, of which a selector takes only plain waves.
		bool ShouldFilterSelectorAsset(const FAssetData& Asset)
		{
			return !PlayActionCardModel::IsWaveAsset(Asset);
		}

		// Sound mode also takes a MetaSound.
		bool ShouldFilterSoundAsset(const FAssetData& Asset)
		{
			return !PlayActionCardModel::IsPlayableSoundAsset(Asset);
		}

		const FSubsonicEventAction_GeneratorSourcePlay* FindPlayAction(const FActionEventViewContext& Context)
		{
			return Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
		}

		// Gives Action a new mode of ModeType unless its mode is one already, which keeps that mode's settings. Either way
		// its sounds are conformed and the parameters no sound offers any longer dropped, so a MetaSound cleared on the
		// way into Selector mode takes its graph inputs, and any assets they hold, with it.
		void SwitchToMode(FSubsonicEventAction_GeneratorSourcePlay& Action, const UScriptStruct& ModeType)
		{
			const bool bWasSoundMode = Action.Context.IsSoundMode<FGeneratorSourceSoundMode_Sound>();
			if (Action.Context.SoundMode.GetScriptStruct() != &ModeType)
			{
				TInstancedStruct<FGeneratorSourceSoundMode> NewMode;
				NewMode.InitializeAsScriptStruct(&ModeType);
				Action.Context.SetSoundMode(MoveTemp(NewMode));
			}
			else
			{
				Action.Context.ConformSoundsToMode();
			}

			// Sound mode's entry is left empty by a clear, and conforming empties a MetaSound in place; either would stay
			// first in the selector as a row that never plays. It goes unless a binding names it.
			TArray<TObjectPtr<USoundWave>>& Sounds = Action.Context.Sounds;
			if (bWasSoundMode && Action.Context.IsSoundMode<FGeneratorSourceSoundMode_Selector>() && Sounds.Num() == 1 && !Sounds[0]
				&& !PlayActionCardModel::IsSoundBound(Action))
			{
				Sounds.Reset();
			}
			Action.Context.RemoveStaleParameters();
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

		// The edited color while the knob's field is edited, InUneditedColor otherwise. Re-reads the action each frame.
		// ColorType is FLinearColor for the painted layers and FSlateColor for the text.
		template <typename ColorType>
		TAttribute<ColorType> MakeKnobColorAttribute(const FActionEventViewContext& InContext, PlayActionCardModel::EKnob InKnob, const ColorType& InUneditedColor)
		{
			return TAttribute<ColorType>::CreateLambda([InContext, InKnob, InUneditedColor, EditedColor = ColorType(GetColor("SubsonicEditor.Color.Edited").GetSpecifiedColor())]()
			{
				const FSubsonicEventAction_GeneratorSourcePlay* const Action = FindPlayAction(InContext);

				return Action && PlayActionCardModel::IsKnobEdited(Action->Parameters, InKnob) ? EditedColor : InUneditedColor;
			});
		}

		// The v1.9 mock's knob on a 46 px dial: ticks in the outer 2.5 px, the arc 3 to 5 px in, a 14 px disc with a 1 px rim,
		// and a pointer from the center to 1 px short of the rim. The caption and the readout sit under the dial. The toolkit
		// softens every edge with an extra pixel, so the lines are set thinner than the mock's to look as thin.
		FAudioToolkitKnobWidgetSettings MakeKnobSettings(const FText& InCaption)
		{
			return FAudioToolkitKnobWidgetSettings {
				.BackgroundPadding     = FMargin(0.0f),
				.TrackBackground       = FAudioToolkitFillPainterSettings(FLinearColor(FColor(0x2A, 0x2A, 0x2A))),
				.TrackThickness        = 0.67f,
				.TrackToBodyOffset     = 4.5f,
				.bShowTicks            = true,
				.TickLength            = 1.5f,
				.TickToTrackOffset     = 1.5f,
				.MajorTickThickness    = 0.5f,
				.MinorTickThickness    = 0.35f,
				.MajorTickColor        = FLinearColor(FColor(0x4A, 0x4A, 0x4A)),
				.MinorTickColor        = FLinearColor(FColor(0x33, 0x33, 0x33)),
				.Body                  = FAudioToolkitFillPainterSettings(FLinearColor(FColor(0x0F, 0x0F, 0x0F))),
				.BodySize              = 0.7f,
				.BodyOutlineColor      = FLinearColor(FColor(0x3A, 0x3A, 0x3A)),
				.BodyOutlineThickness  = 0.5f,
				.IndicatorSize         = FVector2D(1.0, 13.0),
				.IndicatorRadialOffset = 0.325f,
				.Title                 =
				{
					.Title         = InCaption.ToUpper(),
					.TitlePosition = EAudioToolkitValueControlLabelPosition::Tail,
					.TitleFont     = FCoreStyle::GetDefaultFontStyle("Bold", 7)
				},
				.DesiredSize           = FVector2D(46.0, 46.0),
				.Behavior              =
				{
					.LabelBackgroundColor = FLinearColor::Transparent,
					.LabelPadding         = FMargin(0.0f),
					.LabelFont            = FCoreStyle::GetDefaultFontStyle("Mono", 7)
				},
				.Interaction           = { .bWheelEnabled = false }
			};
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

		// Takes a picked or dropped sound: the Sound while a Single action has none, or another wave for a selector. A
		// click opens a picker of the sounds it takes, and the outline marches while the slot is hovered or its picker
		// open, or while the card is taking a drag.
		class SEmptySoundSlot : public SCompoundWidget
		{
		public:
			SLATE_BEGIN_ARGS(SEmptySoundSlot) { }
				SLATE_ARGUMENT(FText, Hint)
				SLATE_ATTRIBUTE(bool, IsDropTarget)
				SLATE_ARGUMENT(FText, PickerToolTipText)
				SLATE_EVENT(FOnShouldFilterAsset, OnShouldFilterAsset)
				SLATE_EVENT(FOnAssetSelected, OnSoundPicked)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs)
			{
				IsDropTarget = InArgs._IsDropTarget;
				OnShouldFilterAsset = InArgs._OnShouldFilterAsset;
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
					.ToolTipText(InArgs._PickerToolTipText)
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
									.Text(InArgs._Hint)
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

				return PropertyCustomizationHelpers::MakeAssetPickerWithMenu(FAssetData(), false /* AllowClear */, AllowedClasses, NoFactories,
					OnShouldFilterAsset, OnSoundPicked, FSimpleDelegate::CreateSP(this, &SEmptySoundSlot::ClosePicker));
			}

			TAttribute<bool> IsDropTarget;
			FOnShouldFilterAsset OnShouldFilterAsset;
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

		// The view shows no body for any other action, so the card would never show.
		const FSubsonicEventAction_GeneratorSourcePlay* Action = FindPlayAction(Context);
		if (!Action || !HasCard(*Action))
		{
			return;
		}

		KnobTimeLimitSeconds = GetKnobTimeLimit(*Action);

		if (!GetCardWaves(*Action).IsEmpty())
		{
			if (FSoundWaveLaneDataCache* Cache = FSoundWaveLaneDataCache::Get())
			{
				Cache->OnInvalidated().AddSP(this, &SSubsonicPlayActionCard::OnLaneDataInvalidated);
			}
		}

		TSharedRef<SVerticalBox> SoundBox = SNew(SVerticalBox);
		const USoundWave* Sound = Action->Context.GetSound();
		if (Action->Context.IsSoundMode<FGeneratorSourceSoundMode_Selector>())
		{
			SoundBox->AddSlot()
			.FillHeight(1.0f)
			[
				BuildSelector(*Action)
			];
		}
		else if (Sound && ResolveSoundKind(Sound) == ESoundKind::Wave)
		{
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
				BuildEmptySlot(false)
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

	void SSubsonicPlayActionCard::AddWaves(const FActionEventViewContext& Context, TConstArrayView<USoundWave*> Waves)
	{
		using namespace PlayActionCardModel;

		// A selector made from a bound Sound would keep the binding on its first entry, where the card no longer shows it.
		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionCardPrivate::FindPlayAction(Context);
		if (!Action || (!Action->Context.IsSoundMode<FGeneratorSourceSoundMode_Selector>() && IsSoundBound(*Action)))
		{
			return;
		}

		TArray<USoundWave*> NewWaves;
		for (USoundWave* Wave : Waves)
		{
			if (ResolveSoundKind(Wave) == ESoundKind::Wave && !Action->Context.Sounds.Contains(Wave) && !NewWaves.Contains(Wave))
			{
				NewWaves.Add(Wave);
			}
		}

		if (NewWaves.IsEmpty() && Action->Context.IsSoundMode<FGeneratorSourceSoundMode_Selector>())
		{
			return;
		}

		FScopedActionEdit Edit(Context, LOCTEXT("AddWavesTransaction", "Add Waves"), EActionEventViewMutation::Structural);
		if (FSubsonicEventAction_GeneratorSourcePlay* MutableAction = Edit.GetMutableAction<FSubsonicEventAction_GeneratorSourcePlay>())
		{
			const UScriptStruct* SelectorType = MutableAction->Context.IsSoundMode<FGeneratorSourceSoundMode_Selector>()
				? MutableAction->Context.SoundMode.GetScriptStruct()
				: FGeneratorSourceSoundMode_Random::StaticStruct();
			PlayActionCardPrivate::SwitchToMode(*MutableAction, *SelectorType);
			MutableAction->Context.Sounds.Append(NewWaves);
		}
	}

	bool SSubsonicPlayActionCard::CanAcceptSoundDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context)
	{
		using namespace PlayActionCardModel;

		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionCardPrivate::FindPlayAction(Context);
		return Action && ResolveSoundDrop(*Action, PlayActionCardPrivate::GetDraggedAssets(DragDropEvent), Context.bIsReadOnly) != ESoundDrop::None;
	}

	bool SSubsonicPlayActionCard::DropSounds(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context)
	{
		using namespace PlayActionCardModel;

		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionCardPrivate::FindPlayAction(Context);
		if (!Action)
		{
			return false;
		}

		const TConstArrayView<FAssetData> Assets = PlayActionCardPrivate::GetDraggedAssets(DragDropEvent);
		switch (ResolveSoundDrop(*Action, Assets, Context.bIsReadOnly))
		{
			case ESoundDrop::SetSound:
			{
				// A null Sound would clear the action's, so a sound that fails to load is refused instead.
				USoundWave* Sound = Cast<USoundWave>(Assets[0].GetAsset());
				if (!Sound)
				{
					return false;
				}

				SetSound(Context, Sound);
				return true;
			}

			case ESoundDrop::AddWaves:
			{
				TArray<USoundWave*> Waves;
				for (const FAssetData& Asset : FindWavesToAdd(*Action, Assets))
				{
					if (USoundWave* Wave = Cast<USoundWave>(Asset.GetAsset()))
					{
						Waves.Add(Wave);
					}
				}

				if (Waves.IsEmpty())
				{
					return false;
				}

				AddWaves(Context, Waves);
				return true;
			}

			default:
				return false;
		}
	}

	void SSubsonicPlayActionCard::RemoveWave(const FActionEventViewContext& Context, int32 Index)
	{
		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionCardPrivate::FindPlayAction(Context);
		if (!Action || !Action->Context.Sounds.IsValidIndex(Index))
		{
			return;
		}

		FScopedActionEdit Edit(Context, LOCTEXT("RemoveWaveTransaction", "Remove Wave"), EActionEventViewMutation::Structural);
		if (FSubsonicEventAction_GeneratorSourcePlay* MutableAction = Edit.GetMutableAction<FSubsonicEventAction_GeneratorSourcePlay>())
		{
			// A binding names its entry by index, so the removed entry's binding goes with it, and each later one moves down
			// with its wave.
			const int32 NumSounds = MutableAction->Context.Sounds.Num();
			MutableAction->RemovePropertyBinding(FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(Index));
			for (int32 LaterIndex = Index + 1; LaterIndex < NumSounds; ++LaterIndex)
			{
				const FName LaterPath = FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(LaterIndex);
				const FName ParameterName = MutableAction->GetBoundParameterForProperty(LaterPath);
				if (!ParameterName.IsNone())
				{
					MutableAction->RemovePropertyBinding(LaterPath);
					MutableAction->AddPropertyBinding(ParameterName, FSubsonicEventAction_GeneratorSourcePlay::MakeSoundPropertyPath(LaterIndex - 1));
				}
			}
			MutableAction->Context.Sounds.RemoveAt(Index);
		}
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
		using namespace PlayActionCardModel;

		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionCardPrivate::FindPlayAction(Context);
		if (!Action)
		{
			return;
		}

		const TArray<TObjectPtr<USoundWave>>& Sounds = Action->Context.Sounds;
		const bool bIsPlayable = !Sound || ResolveSoundKind(Sound) == ESoundKind::Wave || Sound->IsA<UMetaSoundSource>();
		const bool bIsHeld = Action->Context.IsSoundMode<FGeneratorSourceSoundMode_Sound>() && Sounds.Num() <= 1 && Action->Context.GetSound() == Sound;
		if (!bIsPlayable || bIsHeld)
		{
			return;
		}

		FScopedActionEdit Edit(Context, LOCTEXT("SetSoundTransaction", "Set Sound"), EActionEventViewMutation::Structural);
		if (FSubsonicEventAction_GeneratorSourcePlay* MutableAction = Edit.GetMutableAction<FSubsonicEventAction_GeneratorSourcePlay>())
		{
			// A clear empties the one entry rather than removing it, so a binding on it keeps an entry to drive.
			MutableAction->Context.SoundMode.InitializeAs<FGeneratorSourceSoundMode_Sound>();
			MutableAction->Context.Sounds = { Sound };
			if (Sound)
			{
				// As the action's OnPostLoad does: a MetaSound reports its graph's inputs only once initialized, and
				// pruning against a partial set would drop entries it still exposes.
				Sound->InitResources();
			}
			MutableAction->Context.RemoveStaleParameters();
		}
	}

	void SSubsonicPlayActionCard::SetSoundMode(const FActionEventViewContext& Context, const UScriptStruct& ModeType)
	{
		static const FName AbstractName = "Abstract";
		if (!ensureMsgf(!ModeType.HasMetaData(AbstractName), TEXT("'%s' is an abstract sound mode"), *ModeType.GetName()))
		{
			return;
		}

		const FSubsonicEventAction_GeneratorSourcePlay* Action = PlayActionCardPrivate::FindPlayAction(Context);
		const bool bWouldHideBinding = Action && !Action->Context.IsSoundMode<FGeneratorSourceSoundMode_Selector>()
			&& ModeType.IsChildOf(FGeneratorSourceSoundMode_Selector::StaticStruct()) && PlayActionCardModel::IsSoundBound(*Action);
		if (!Action || Action->Context.SoundMode.GetScriptStruct() == &ModeType || bWouldHideBinding)
		{
			return;
		}

		// One selection rule for another changes nothing the card is built from, as the row's drop-down reads the rule every
		// frame, unless conforming empties entries the card has rows for: a subclass the Details array let in.
		const bool bEmptiesEntries = Algo::AnyOf(Action->Context.Sounds, [](const TObjectPtr<USoundWave>& Sound)
		{
			return PlayActionCardModel::ResolveSoundKind(Sound) == PlayActionCardModel::ESoundKind::Other;
		});
		const bool bIsRuleChange = Action->Context.IsSoundMode<FGeneratorSourceSoundMode_Selector>() && ModeType.IsChildOf(FGeneratorSourceSoundMode_Selector::StaticStruct())
			&& !bEmptiesEntries;
		FScopedActionEdit Edit(Context,
			bIsRuleChange ? LOCTEXT("SetWaveSelectionTransaction", "Set Wave Selection") : LOCTEXT("SetSoundModeTransaction", "Set Sound Mode"),
			bIsRuleChange ? EActionEventViewMutation::Value : EActionEventViewMutation::Structural);
		if (FSubsonicEventAction_GeneratorSourcePlay* MutableAction = Edit.GetMutableAction<FSubsonicEventAction_GeneratorSourcePlay>())
		{
			PlayActionCardPrivate::SwitchToMode(*MutableAction, ModeType);
		}
	}

	void SSubsonicPlayActionCard::OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
	{
		bIsAcceptingSoundDrag = CanAcceptSoundDrop(DragDropEvent, Context);
	}

	void SSubsonicPlayActionCard::OnDragLeave(const FDragDropEvent& DragDropEvent)
	{
		bIsAcceptingSoundDrag = false;
	}

	FReply SSubsonicPlayActionCard::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
	{
		return bIsAcceptingSoundDrag ? FReply::Handled() : FReply::Unhandled();
	}

	FReply SSubsonicPlayActionCard::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
	{
		bIsAcceptingSoundDrag = false;
		return DropSounds(DragDropEvent, Context) ? FReply::Handled() : FReply::Unhandled();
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

	TSharedRef<SWidget> SSubsonicPlayActionCard::BuildEmptySlot(bool bIsSelector)
	{
		using namespace PlayActionCardPrivate;

		// A selector's waves bind to no parameter, so only a read-only row keeps it from adding one.
		return SNew(SEmptySoundSlot)
			.Hint(bIsSelector ? LOCTEXT("AddWavesSlotHint", "drop sounds here") : LOCTEXT("EmptySoundSlotHint", "drop a sound here"))
			.IsDropTarget_Lambda([this]()
			{
				return bIsAcceptingSoundDrag;
			})
			.OnShouldFilterAsset_Static(bIsSelector ? &ShouldFilterSelectorAsset : &ShouldFilterSoundAsset)
			.OnSoundPicked(this, bIsSelector ? &SSubsonicPlayActionCard::OnWavePicked : &SSubsonicPlayActionCard::OnSoundPicked)
			.PickerToolTipText(bIsSelector
				? LOCTEXT("AddWaveTooltip", "Pick a SoundWave to add, or drop several here")
				: LOCTEXT("PickSoundTooltip", "Pick a SoundWave or a MetaSound, or drop one here. Several SoundWaves dropped together make a Selector."))
			.Visibility_Lambda([this, bIsSelector]()
			{
				const bool bCanAdd = bIsSelector ? !Context.bIsReadOnly : CanEditSound(Context);
				return bCanAdd ? EVisibility::Visible : EVisibility::Collapsed;
			});
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::BuildKnob(PlayActionCardModel::EKnob Knob)
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		const FKnobSpec Spec = GetKnobSpec(Knob, KnobTimeLimitSeconds);

		const FLinearColor AccentColor = GetColor("SubsonicEditor.Color.Accent").GetSpecifiedColor();

		// The knob turns in arc positions (0 at the start of the arc, 1 at its end); the spec maps them to the field.
		return SNew(UE::Audio::WidgetToolkit::SAudioToolkitKnobWidget)
			.Settings(MakeKnobSettings(Spec.Caption))
			.FillColor(MakeKnobColorAttribute(Context, Knob, AccentColor))
			.IndicatorColor(MakeKnobColorAttribute(Context, Knob, AccentColor))
			.TitleColor(MakeKnobColorAttribute(Context, Knob, FSlateColor::UseSubduedForeground()))
			.LabelTextColor(MakeKnobColorAttribute(Context, Knob, FSlateColor::UseForeground()))
			.Value_Lambda([this, Spec]()
			{
				const FSubsonicEventAction_GeneratorSourcePlay* Action = FindPlayAction(Context);
				return Action ? KnobValueToArcPosition(Spec, ReadKnobValue(Action->Parameters, Spec.Knob)) : 0.0f;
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
			.OnValueChanged_Lambda([this, Spec](float ArcPosition)
			{
				OnKnobArcPositionChanged(Spec, ArcPosition);
			})
			.OnMouseCaptureEnd_Lambda([this]()
			{
				PendingDragEdit.Reset();
			})
			.OnResetToDefault_Lambda([this, Spec]()
			{
				SetKnobValue(Context, Spec, GetKnobDefaultValue(Spec.Knob));
			})
			.OnValueTextCommitted_Lambda([this, Spec](const FText& Text)
			{
				const TOptional<float> Value = ParseKnobValue(Spec, Text);

				if (Value.IsSet() && CanEditKnob(Context, Spec.Knob))
				{
					SetKnobValue(Context, Spec, *Value);
				}
			})
			.OnContextMenuOpening_Lambda([this, Spec]()
			{
				FMenuBuilder MenuBuilder(true /*bInShouldCloseWindowAfterMenuSelection*/, nullptr);
				MenuBuilder.AddMenuEntry(
					LOCTEXT("ResetKnobToDefault", "Reset to Default"),
					LOCTEXT("ResetKnobToDefault_Tooltip", "Return this value to its default. Ctrl+click the knob does the same."),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateSPLambda(this, [this, Spec]()
						{
							SetKnobValue(Context, Spec, GetKnobDefaultValue(Spec.Knob));
						}),
						FCanExecuteAction::CreateSPLambda(this, [this, Spec]()
						{
							return CanEditKnob(Context, Spec.Knob);
						})));

				return TSharedPtr<SWidget>(MenuBuilder.MakeWidget());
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
			// The v1.9 mock's 58 px knob column
			Bank->AddSlot(Cell.Column, Cell.Row)
			.Padding(2.0f)
			[
				SNew(SBox)
				.WidthOverride(58.0f)
				[
					BuildKnob(Cell.Knob)
				]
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

		return SNew(SBorder)
			.BorderImage_Lambda([this, DragOverBrush, SlotBrush]()
			{
				return bIsAcceptingSoundDrag ? DragOverBrush : SlotBrush;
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
					MakeEditableLane(Wave, MinLaneHeight)
				]
			];
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::BuildSelector(const FSubsonicEventAction_GeneratorSourcePlay& Action)
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		const FSlateBrush* DragOverBrush = GetBrush("SubsonicEventCollection.SlotCard.DragOver");
		const FSlateBrush* SlotBrush = GetBrush("SubsonicEventCollection.SlotCard");

		// The first wave with a lane starts open, so the card shows a lane as it does in Single mode.
		const TArray<TObjectPtr<USoundWave>>& Waves = Action.Context.Sounds;
		ExpandedWaveIndex = Waves.IndexOfByPredicate([](const TObjectPtr<USoundWave>& Wave)
		{
			return ResolveSoundKind(Wave) == ESoundKind::Wave;
		});

		TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
		for (int32 Index = 0; Index < Waves.Num(); ++Index)
		{
			Rows->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 3.0f)
			[
				BuildSelectorRow(Index, Waves[Index])
			];
		}

		Rows->AddSlot()
		.AutoHeight()
		[
			BuildEmptySlot(true)
		];

		if (Waves.IsEmpty() && Context.bIsReadOnly)
		{
			Rows->AddSlot()
			.AutoHeight()
			[
				MakeHint(LOCTEXT("NoWavesHint", "No waves"))
			];
		}

		return SNew(SBorder)
			.BorderImage_Lambda([this, DragOverBrush, SlotBrush]()
			{
				return bIsAcceptingSoundDrag ? DragOverBrush : SlotBrush;
			})
			.Padding(8.0f)
			[
				Rows
			];
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::BuildSelectorRow(int32 Index, const USoundWave* Wave)
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		const FSlateBrush* RowBrush = GetBrush("SubsonicEventCollection.WaveRow");
		const FSlateBrush* OpenRowBrush = GetBrush("SubsonicEventCollection.WaveRow.Expanded");
		const bool bHasLane = Wave && ResolveSoundKind(Wave) == ESoundKind::Wave;

		TSharedRef<SHorizontalBox> Header = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Image_Lambda([this, Index]()
				{
					return ExpandedWaveIndex == Index ? FAppStyle::GetBrush("TreeArrow_Expanded") : FAppStyle::GetBrush("TreeArrow_Collapsed");
				})
				.Visibility(bHasLane ? EVisibility::Visible : EVisibility::Hidden)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
				.Text(Wave ? FText::FromName(Wave->GetFName()) : LOCTEXT("EmptyWaveEntry", "None"))
			];

		if (bHasLane)
		{
			Header->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(6.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SBox)
				.WidthOverride(SelectorRowLaneWidth)
				.HeightOverride(SelectorRowLaneHeight)
				[
					MakeLane(*Wave, SelectorRowLaneHeight, false, MakeLaneEnvelopeAttribute(Context))
				]
			];
			Header->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(6.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(FormatWaveInfo(*Wave))
			];
		}
		else
		{
			Header->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(6.0f, 0.0f, 0.0f, 0.0f)
			[
				MakeHint(Wave ? LOCTEXT("UnplayableWaveHint", "not a plain SoundWave, so never picked") : LOCTEXT("EmptyWaveHint", "empty, so never picked"))
			];
		}

		Header->AddSlot()
		.FillWidth(1.0f)
		[
			SNullWidget::NullWidget
		];
		Header->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ContentPadding(1.0f)
			.IsFocusable(false)
			.ToolTipText(LOCTEXT("RemoveWaveTooltip", "Remove this wave"))
			.Visibility(Context.bIsReadOnly ? EVisibility::Collapsed : EVisibility::Visible)
			.OnClicked_Lambda([this, Index]()
			{
				RemoveWave(Context, Index);
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.DesiredSizeOverride(FVector2D(12.0f, 12.0f))
				.Image(FAppStyle::GetBrush("Icons.X"))
			]
		];

		TSharedRef<SVerticalBox> Row = SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				// Only one row shows its lane at a time, or a long selector runs the card off the screen.
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "NoBorder")
				.ContentPadding(0.0f)
				.Cursor(bHasLane ? EMouseCursor::Hand : EMouseCursor::Default)
				.IsFocusable(false)
				.OnClicked_Lambda([this, Index, bHasLane]()
				{
					if (bHasLane)
					{
						ExpandedWaveIndex = ExpandedWaveIndex == Index ? INDEX_NONE : Index;
					}
					return FReply::Handled();
				})
				[
					Header
				]
			];

		if (bHasLane)
		{
			Row->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 4.0f, 0.0f, 2.0f)
			[
				SNew(SBox)
				.HeightOverride(SelectorRowOpenLaneHeight)
				.Visibility_Lambda([this, Index]()
				{
					return ExpandedWaveIndex == Index ? EVisibility::Visible : EVisibility::Collapsed;
				})
				[
					MakeEditableLane(*Wave, SelectorRowOpenLaneHeight)
				]
			];
		}

		return SNew(SBorder)
			.BorderImage_Lambda([this, Index, RowBrush, OpenRowBrush]()
			{
				return ExpandedWaveIndex == Index ? OpenRowBrush : RowBrush;
			})
			.Padding(FMargin(6.0f, 3.0f))
			[
				Row
			];
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::MakeEditableLane(const USoundWave& Wave, float Height)
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		FLaneHandleEditing HandleEditing;
		HandleEditing.IsHandleEditable = FIsWaveformLaneHandleEditable::CreateLambda([this](EWaveformLaneHandle Handle)
		{
			return CanEditKnob(Context, GetKnobForLaneHandle(Handle));
		});
		HandleEditing.OnHandleDragEnded = FSimpleDelegate::CreateSP(this, &SSubsonicPlayActionCard::OnLaneHandleDragEnded);
		HandleEditing.OnHandleDragged = FOnWaveformLaneHandleDragged::CreateSP(this, &SSubsonicPlayActionCard::OnLaneHandleDragged);

		return MakeLane(Wave, Height, true, MakeLaneEnvelopeAttribute(Context), HandleEditing);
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
		if (Action && PlayActionCardModel::GetCardWaves(*Action).Contains(&Wave))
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
		// The slot's picker offers no clear, so a null here is a sound that failed to load.
		if (USoundWave* Sound = Cast<USoundWave>(Asset.GetAsset()))
		{
			SetSound(Context, Sound);
		}
	}

	void SSubsonicPlayActionCard::OnWavePicked(const FAssetData& Asset)
	{
		if (USoundWave* Wave = Cast<USoundWave>(Asset.GetAsset()))
		{
			USoundWave* const Waves[] = { Wave };
			AddWaves(Context, Waves);
		}
	}

	void SSubsonicPlayActionCardSummary::Construct(const FArguments& InArgs)
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		// Any other Single Sound leaves the view without a body, so the summary would never show.
		const FSubsonicEventAction_GeneratorSourcePlay* Action = FindPlayAction(InArgs._Context);
		if (!Action || !HasCard(*Action))
		{
			return;
		}

		const TArray<const USoundWave*> Waves = GetCardWaves(*Action);
		if (Waves.IsEmpty())
		{
			ChildSlot
			[
				MakeHint(Action->Context.IsSoundMode<FGeneratorSourceSoundMode_Selector>() ? LOCTEXT("NoWavesHint", "No waves") : LOCTEXT("NoSoundHint", "No sound"))
			];
			return;
		}

		const USoundWave* FirstWave = Waves[0];
		TSharedRef<SHorizontalBox> Summary = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(SummaryLaneWidth)
				.HeightOverride(SummaryLaneHeight)
				[
					MakeLane(*FirstWave, SummaryLaneHeight, false, MakeLaneEnvelopeAttribute(InArgs._Context))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.Text(FText::FromName(FirstWave->GetFName()))
			];

		if (Waves.Num() > 1)
		{
			Summary->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(5.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SBorder)
				.BorderImage(GetBrush("SubsonicEventCollection.CountBadge"))
				.Padding(FMargin(4.0f, 0.0f))
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Text(FText::Format(LOCTEXT("OtherWavesBadge", "+{0}"), Waves.Num() - 1))
				]
			];
		}

		ChildSlot
		[
			Summary
		];
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
