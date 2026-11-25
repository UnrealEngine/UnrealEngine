// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSubsonicPlayActionCard.h"

#include "Algo/AnyOf.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "ContentBrowserDelegates.h"
#include "ContentBrowserModule.h"
#include "Delegates/Delegate.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Framework/Application/IMenu.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GenericPlatform/ICursor.h"
#include "Input/DragAndDrop.h"
#include "IContentBrowserSingleton.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Layout/Geometry.h"
#include "Layout/Margin.h"
#include "Layout/SlateRect.h"
#include "Layout/Visibility.h"
#include "Layout/WidgetPath.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "MetasoundSource.h"
#include "Misc/Attribute.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Optional.h"
#include "Modules/ModuleManager.h"
#include "Settings/AudioToolkitFillPainterSettings.h"
#include "Settings/AudioToolkitKnobWidgetSettings.h"
#include "Settings/AudioToolkitValueControlSettings.h"
#include "Sound/SoundWave.h"
#include "SoundWaveLaneDataCache.h"
#include "SSubsonicAssetSlot.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"
#include "Styling/WidgetStyle.h"
#include "SubsonicBindingMenu.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicPlayActionEventViewCustomization.h"
#include "SubsonicSoundContainer.h"
#include "SWaveformLane.h"
#include "Textures/SlateIcon.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "WaveformLaneData.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/SAudioToolkitKnobWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicPlayActionCard"


namespace UE::Subsonic::Editor
{
	namespace PlayActionCardPrivate
	{
		// The body's lane stretches to the height of the card, which the knob bank sets, and never goes below this.
		constexpr float MinLaneHeight = 76.0f;

		// A selector row's mini lane, and the editable lane the row opens to, which stretches to the row's bank.
		constexpr float SelectorRowLaneHeight = 12.0f;
		constexpr float SelectorRowLaneWidth = 52.0f;
		constexpr float SelectorRowOpenLaneHeight = 64.0f;

		constexpr float SummaryLaneHeight = 16.0f;
		constexpr float SummaryLaneWidth = 54.0f;

		// The binding button on a knob, the size of a lane box's (see SWaveformLane): a square around its link icon.
		constexpr float BindButtonSize = 12.0f;
		constexpr float BindIconSize = 10.0f;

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

		// The lanes' style, whose binding button the knobs' matches.
		const FWaveformLaneStyle& GetLaneStyle()
		{
			const ISlateStyle* Style = GetSubsonicStyle();
			return Style ? Style->GetWidgetStyle<FWaveformLaneStyle>("SubsonicEditor.WaveformLane") : FWaveformLaneStyle::GetDefault();
		}

		// Lets drags on a lane's bars and boxes edit them, and its boxes bind; default-constructed, the lane is read-only.
		struct FLaneHandleEditing
		{
			FIsWaveformLaneHandleBindable CanBindHandle;
			FGetWaveformLaneHandleLabel GetHandleLabel;
			FIsWaveformLaneHandleBound IsHandleBound;
			FIsWaveformLaneHandleEditable IsHandleEditable;
			FOnWaveformLaneHandleBindRequested OnHandleBindRequested;
			FSimpleDelegate OnHandleDragEnded;
			FOnWaveformLaneHandleDragged OnHandleDragged;
		};

		// The body's full lane shows its axis labels, envelope outline and boxes; the collapsed summary's and the rows'
		// mini lanes are too small for any of them. SWaveformLane checks its style, so a missing style set draws nothing.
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
				.CanBindHandle(HandleEditing.CanBindHandle)
				.Data(Cache ? Cache->GetOrBuild(Wave) : nullptr)
				.Envelope(Envelope)
				.GetHandleLabel(HandleEditing.GetHandleLabel)
				.IsHandleBound(HandleEditing.IsHandleBound)
				.IsHandleEditable(HandleEditing.IsHandleEditable)
				.LaneHeight(Height)
				.OnHandleBindRequested(HandleEditing.OnHandleBindRequested)
				.OnHandleDragEnded(HandleEditing.OnHandleDragEnded)
				.OnHandleDragged(HandleEditing.OnHandleDragged)
				.Style(&Style->GetWidgetStyle<FWaveformLaneStyle>("SubsonicEditor.WaveformLane"));
		}

		// The lane of the entry at EntryIndex, re-reading the action each frame so the lane follows the knobs and Details
		// edits alike. A selector's wave draws its own level stacked on the shared one, and no lane draws a window end or a
		// fade out its action does not apply.
		TAttribute<FWaveformLaneEnvelope> MakeLaneEnvelopeAttribute(const FActionEventViewContext& Context, int32 EntryIndex)
		{
			return TAttribute<FWaveformLaneEnvelope>::CreateLambda([Context, EntryIndex]()
			{
				const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
				return Action
					? PlayActionCardModel::MakeCardLaneEnvelope(*Action, EntryIndex)
					: FWaveformLaneEnvelope();
			});
		}

		// The Loop toggle in a full lane's top right corner, filled while the action loops and struck through while it plays
		// once, which sets its playback mode in place of the Inspector's row. Collapsed for an action without one, or while
		// it hides it.
		TSharedRef<SWidget> MakeLoopToggle(const FActionEventViewContext& Context)
		{
			auto GetPlaybackMode = [Context]()
			{
				const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
				return Action ? PlayActionCardModel::GetPlaybackMode(*Action) : TOptional<ESubsonicPlaybackMode>();
			};

			return SNew(SCheckBox)
				.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
				.Padding(FMargin(3.0f))
				// A click leaves the keyboard focus where it was, so the space bar still auditions.
				.IsFocusable(false)
				.IsEnabled(!Context.bIsReadOnly)
				.ToolTipText_Lambda([GetPlaybackMode]()
				{
					return GetPlaybackMode() == ESubsonicPlaybackMode::Loop
						? LOCTEXT("LoopOnTooltip", "Loop: plays until stopped. Click to play once.")
						: LOCTEXT("LoopOffTooltip", "One Shot: plays once. Click to loop.");
				})
				.Visibility_Lambda([GetPlaybackMode]()
				{
					return GetPlaybackMode().IsSet() ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.IsChecked_Lambda([GetPlaybackMode]()
				{
					return GetPlaybackMode() == ESubsonicPlaybackMode::Loop ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([Context](const ECheckBoxState NewState)
				{
					SSubsonicPlayActionCard::SetPlaybackMode(Context, NewState == ECheckBoxState::Checked ? ESubsonicPlaybackMode::Loop : ESubsonicPlaybackMode::OneShot);
				})
				[
					SNew(SImage)
					.Image_Lambda([GetPlaybackMode]()
					{
						return GetPlaybackMode() == ESubsonicPlaybackMode::Loop ? FAppStyle::Get().GetBrush("Animation.Loop.Enabled") : GetBrush("SubsonicEditor.Loop.Off");
					})
					.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
					.ColorAndOpacity(FSlateColor::UseForeground())
				];
		}

		// Wraps a selector row, which takes a wave dropped on it in place of its own: OnDropped decides and writes, and
		// CanAcceptDrop decides as the drag enters. While it would take one, it outlines the row, and counts itself in
		// AcceptingRows, so the selector's own drop outline, which adds waves, gives way.
		class SSelectorRowDropTarget : public SCompoundWidget
		{
		public:
			SLATE_BEGIN_ARGS(SSelectorRowDropTarget) { }
				SLATE_ARGUMENT(TFunction<bool(const FDragDropEvent&)>, CanAcceptDrop)
				SLATE_ARGUMENT(TFunction<bool(const FDragDropEvent&)>, OnDropped)
				SLATE_ARGUMENT(TSharedPtr<int32>, AcceptingRows)
				SLATE_ARGUMENT(const FSlateBrush*, DragOverBrush)
				SLATE_DEFAULT_SLOT(FArguments, Content)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs)
			{
				CanAcceptDrop = InArgs._CanAcceptDrop;
				OnDropped = InArgs._OnDropped;
				AcceptingRows = InArgs._AcceptingRows;
				ChildSlot
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					[
						InArgs._Content.Widget
					]
					+ SOverlay::Slot()
					[
						SNew(SBorder)
						.BorderImage(InArgs._DragOverBrush)
						.Visibility_Lambda([this]()
						{
							return bIsAcceptingDrop ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
						})
					]
				];
			}

			virtual void OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
			{
				SetAcceptingDrop(CanAcceptDrop && CanAcceptDrop(DragDropEvent));
			}

			virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override
			{
				SetAcceptingDrop(false);
			}

			virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
			{
				return bIsAcceptingDrop ? FReply::Handled() : FReply::Unhandled();
			}

			virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
			{
				const bool bWasAccepting = bIsAcceptingDrop;
				SetAcceptingDrop(false);
				return bWasAccepting && OnDropped && OnDropped(DragDropEvent) ? FReply::Handled() : FReply::Unhandled();
			}

		private:
			void SetAcceptingDrop(const bool bAccepting)
			{
				if (bAccepting != bIsAcceptingDrop && AcceptingRows.IsValid())
				{
					*AcceptingRows += bAccepting ? 1 : -1;
				}
				bIsAcceptingDrop = bAccepting;
			}

			TFunction<bool(const FDragDropEvent&)> CanAcceptDrop;
			TFunction<bool(const FDragDropEvent&)> OnDropped;
			TSharedPtr<int32> AcceptingRows;
			bool bIsAcceptingDrop = false;
		};

		// The button beside a full lane's Loop toggle that shows Wave in the Content Browser. It finds the wave by its path,
		// so it still finds it once the wave is unloaded.
		TSharedRef<SWidget> MakeBrowseToWaveButton(const USoundWave& Wave)
		{
			const FSoftObjectPath WavePath(&Wave);
			return SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(3.0f))
				.IsFocusable(false)
				.ToolTipText(LOCTEXT("BrowseToWaveTooltip", "Browse to the wave in the Content Browser."))
				.OnClicked_Lambda([WavePath]()
				{
					const IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
					const FAssetData WaveAsset = AssetRegistry.GetAssetByObjectPath(WavePath);
					if (WaveAsset.IsValid())
					{
						FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
						ContentBrowserModule.Get().SyncBrowserToAssets(TArray<FAssetData>({ WaveAsset }));
					}
					return FReply::Handled();
				})
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.BrowseContent"))
					.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
					.ColorAndOpacity(FSlateColor::UseForeground())
				];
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

		// The action an edit writes and its sound container (see PlayActionCardModel::FindMutableCardSounds).
		struct FMutableCardSounds
		{
			Core::FSubsonicEventActionBase* Action = nullptr;
			const UScriptStruct* ActionStruct = nullptr;
			FSoundContainer* Sounds = nullptr;
			const FSoundContainerConsumer* Consumer = nullptr;

			explicit operator bool() const
			{
				return Action && ActionStruct && Sounds && Consumer && Consumer->Rules;
			}

			PlayActionCardModel::FCardAction AsCardAction() const
			{
				return PlayActionCardModel::FCardAction(*Action, *ActionStruct, *Sounds, *Consumer);
			}
		};

		// Empty when the edit opened no transaction or the action plays from no container.
		FMutableCardSounds FindMutableCardSounds(FScopedActionEdit& Edit, const FActionEventViewContext& Context)
		{
			FMutableCardSounds Found;
			const TInstancedStruct<Core::FSubsonicEventActionBase>* Action = Context.FindActionStruct();
			Found.ActionStruct = Action ? Action->GetScriptStruct() : nullptr;
			Found.Action = Found.ActionStruct ? Edit.GetMutableActionBase(*Found.ActionStruct) : nullptr;
			Found.Sounds = Found.Action ? PlayActionCardModel::FindMutableCardSounds(*Found.Action, *Found.ActionStruct, Found.Consumer) : nullptr;
			return Found;
		}

		// Reads an entry binding path, "<ContainerPath>.SoundData[N]" and what follows it: the entry's index, and the rest,
		// such as ".SoundWave" or ".Metadata.Volume". False for any other path.
		bool ParseEntryBindingPath(FName ContainerPath, FName Path, int32& OutEntryIndex, FString& OutRest)
		{
			const FString Prefix = FString::Printf(TEXT("%s.%s["), *ContainerPath.ToString(), *GET_MEMBER_NAME_CHECKED(FSoundContainer, SoundData).ToString());

			const FString PathString = Path.ToString();
			if (!PathString.StartsWith(Prefix, ESearchCase::CaseSensitive))
			{
				return false;
			}

			const int32 CloseIndex = PathString.Find(TEXT("]"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Prefix.Len());
			const FString Digits = CloseIndex == INDEX_NONE ? FString() : PathString.Mid(Prefix.Len(), CloseIndex - Prefix.Len());
			if (Digits.IsEmpty() || !Digits.IsNumeric())
			{
				return false;
			}

			OutEntryIndex = FCString::Atoi(*Digits);
			OutRest = PathString.RightChop(CloseIndex + 1);
			return true;
		}

		// Whether a binding names the entry at EntryIndex: its wave or one of its values.
		bool IsEntryBound(const PlayActionCardModel::FCardAction& Action, int32 EntryIndex)
		{
			for (const TPair<FName, Core::FSubsonicEventActionBoundProperties>& Binding : Action.Action.GetBindings())
			{
				for (const FName& Path : Binding.Value.Properties)
				{
					int32 BoundIndex = INDEX_NONE;
					FString Rest;
					if (ParseEntryBindingPath(Action.Consumer.ContainerPath, Path, BoundIndex, Rest) && BoundIndex == EntryIndex)
					{
						return true;
					}
				}
			}
			return false;
		}

		// Drops the parameters the action holds for a MetaSound its sound no longer offers, for an action that holds them.
		void RemoveStaleParameters(const FMutableCardSounds& Action)
		{
			if (Action.Consumer->RemoveStaleParameters)
			{
				Action.Consumer->RemoveStaleParameters(*Action.Action);
			}
		}

		// Gives Action a new mode of ModeType unless its mode is one already, which keeps that mode's settings. Either way
		// its entries are conformed and the parameters no sound offers any longer dropped, so a MetaSound cleared on the
		// way into Selector mode takes its graph inputs, and any assets they hold, with it.
		void SwitchToMode(const FMutableCardSounds& Action, const UScriptStruct& ModeType)
		{
			FSoundContainer& Sounds = *Action.Sounds;
			const bool bWasSoundMode = Sounds.IsMode<FSoundContainerMode_Sound>();
			if (Sounds.Mode.GetScriptStruct() != &ModeType)
			{
				TInstancedStruct<FSoundContainerMode> NewMode;
				NewMode.InitializeAsScriptStruct(&ModeType);
				Sounds.SetMode(MoveTemp(NewMode), *Action.Consumer->Rules);
			}
			else
			{
				Sounds.Conform(*Action.Consumer->Rules);
			}

			// Sound mode's entry is left empty by a clear, and conforming empties a MetaSound in place; either would stay
			// first in the selector as a row that never plays. It goes unless a binding names it, on its wave or a value.
			TArray<FSoundContainerEntry>& Entries = Sounds.SoundData;
			if (bWasSoundMode && Sounds.IsMode<FSoundContainerMode_Selector>() && Entries.Num() == 1 && Entries[0].SoundWave.IsNull()
				&& !IsEntryBound(Action.AsCardAction(), 0))
			{
				Entries.Reset();
			}
			RemoveStaleParameters(Action);
		}

		// The binding path of the knob's value in the context's action; None while it has no card.
		FName GetKnobBindingPath(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action ? PlayActionCardModel::GetKnobPropertyPath(Action->Consumer.ContainerPath, Target) : NAME_None;
		}

		// False on a read-only row, and while a binding drives the knob's value.
		bool CanEditKnob(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action && !Context.bIsReadOnly && PlayActionCardModel::IsKnobApplied(*Action, Target.Knob) && !PlayActionCardModel::IsKnobBound(*Action, Target);
		}

		// False on a read-only row, and while a binding on what holds the value at BindingPath, such as its entry, drives it:
		// the Inspector offers no binding under a bound one. A binding of the value's own can still be changed or removed.
		bool CanBindValue(const FActionEventViewContext& Context, FName BindingPath)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			FName BoundPath;
			return Action && !Context.bIsReadOnly
				&& (PlayActionCardModel::FindBoundParameter(*Action, BindingPath, &BoundPath).IsNone() || BoundPath == BindingPath);
		}

		// False on a read-only row, and while a binding drives the Sound.
		bool CanEditSound(const FActionEventViewContext& Context)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action && PlayActionCardModel::CanAcceptWave(*Action, Context.bIsReadOnly);
		}

		// The parameter driving the value at BindingPath, or None.
		FName GetBoundParameter(const FActionEventViewContext& Context, FName BindingPath)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action ? Action->Action.GetBoundParameterForProperty(BindingPath) : NAME_None;
		}

		// Names the parameter ParameterName a binding on the knob reads, and the level it reads it from, as the runtime binds
		// it (see BindingMenu::FindParameterLevel). The binding copies the parameter's default into the knob's value (see
		// FSubsonicEventCollectionDefinition::BindAllParameters), which the knob shows.
		FText MakeBoundParameterText(const FActionEventViewContext& Context, FName ParameterName, const FProperty* TargetProperty)
		{
			const USubsonicEventCollection* Collection = Context.Collection.Get();
			const BindingMenu::EParameterLevel Level = Collection
				? BindingMenu::FindParameterLevel(Collection->GetDefinition(), Context.ActionHandle.Event.EventName, ParameterName, TargetProperty)
				: BindingMenu::EParameterLevel::None;

			switch (Level)
			{
				case BindingMenu::EParameterLevel::Event:
					return FText::Format(LOCTEXT("BoundToEventParameter", "Bound to the Event parameter {0}, whose default the knob shows."), FText::FromName(ParameterName));

				case BindingMenu::EParameterLevel::Collection:
					return FText::Format(LOCTEXT("BoundToCollectionParameter", "Bound to the Collection parameter {0}, whose default the knob shows."), FText::FromName(ParameterName));

				default:
					return FText::Format(LOCTEXT("BoundToMissingParameter", "Bound to {0}, which neither the Event nor the Collection defines."), FText::FromName(ParameterName));
			}
		}

		// Live, so an asset rename shows without a rebuild.
		TAttribute<FText> MakeWaveNameText(const USoundWave* Wave)
		{
			return TAttribute<FText>::CreateLambda([WeakWave = TWeakObjectPtr<const USoundWave>(Wave)]()
			{
				const USoundWave* LiveWave = WeakWave.Get();
				return LiveWave ? FText::FromName(LiveWave->GetFName()) : LOCTEXT("EmptyWaveEntry", "None");
			});
		}

		// The edited color while the knob's value is edited, InUneditedColor otherwise. Re-reads the action each frame.
		// ColorType is FLinearColor for the painted layers and FSlateColor for the text.
		template <typename ColorType>
		TAttribute<ColorType> MakeKnobColorAttribute(const FActionEventViewContext& InContext, const PlayActionCardModel::FKnobTarget& InTarget, const ColorType& InUneditedColor)
		{
			return TAttribute<ColorType>::CreateLambda([InContext, InTarget, InUneditedColor, EditedColor = ColorType(GetColor("SubsonicEditor.Color.Edited").GetSpecifiedColor())]()
			{
				const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(InContext);

				return Action && PlayActionCardModel::IsKnobEdited(Action->Sounds, InTarget) ? EditedColor : InUneditedColor;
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
	} // namespace PlayActionCardPrivate

	void SSubsonicPlayActionCard::Construct(const FArguments& InArgs)
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		Context = InArgs._Context;

		// The view shows no body for any other action, so the card would never show.
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action || !HasCard(*Action))
		{
			return;
		}

		if (!GetCardWaves(*Action).IsEmpty())
		{
			if (FSoundWaveLaneDataCache* Cache = FSoundWaveLaneDataCache::Get())
			{
				Cache->OnInvalidated().AddSP(this, &SSubsonicPlayActionCard::OnLaneDataInvalidated);
			}
		}

		TSharedRef<SVerticalBox> SoundBox = SNew(SVerticalBox);
		const bool bIsSelector = Action->Sounds.IsMode<FSoundContainerMode_Selector>();
		const USoundWave* Sound = bIsSelector ? nullptr : PlayActionCardModel::LoadSound(*Action);
		if (bIsSelector)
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
			// Centred beside the sounds, which a selector's rows can make much taller than the bank.
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(12.0f, 0.0f, 0.0f, 0.0f)
			[
				BuildKnobBank(bIsSelector ? EKnobBank::Shared : EKnobBank::Sound)
			]
		];
	}

	void SSubsonicPlayActionCard::AddWaves(const FActionEventViewContext& Context, TConstArrayView<USoundWave*> Waves)
	{
		using namespace PlayActionCardModel;

		// A selector made from a bound Sound would keep the binding on its first entry, where the card no longer shows it.
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action || (!Action->Sounds.IsMode<FSoundContainerMode_Selector>() && IsSoundBound(*Action)))
		{
			return;
		}

		TArray<USoundWave*> NewWaves;
		for (USoundWave* Wave : Waves)
		{
			// By the loaded object too, which a redirect from a renamed asset leads to where the stored path does not.
			const bool bIsHeld = Algo::AnyOf(Action->Sounds.SoundData, [Wave](const FSoundContainerEntry& Entry)
			{
				return Entry.SoundWave.Get() == Wave || Entry.SoundWave.ToSoftObjectPath() == FSoftObjectPath(Wave);
			});
			if (ResolveSoundKind(Wave) == ESoundKind::Wave && !bIsHeld && !NewWaves.Contains(Wave))
			{
				NewWaves.Add(Wave);
			}
		}

		if (NewWaves.IsEmpty() && Action->Sounds.IsMode<FSoundContainerMode_Selector>())
		{
			return;
		}

		FScopedActionEdit Edit(Context, LOCTEXT("AddWavesTransaction", "Add Waves"), EActionEventViewMutation::Structural);
		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(Edit, Context))
		{
			const UScriptStruct* SelectorType = MutableAction.Sounds->IsMode<FSoundContainerMode_Selector>()
				? MutableAction.Sounds->Mode.GetScriptStruct()
				: FSoundContainerMode_Random::StaticStruct();
			PlayActionCardPrivate::SwitchToMode(MutableAction, *SelectorType);

			// An empty entry, which no play picks, takes a new wave before any is appended, keeping its values and any binding
			// on them, as Sound mode's empty entry a knob was bound on does. One whose wave a binding supplies keeps it.
			TArray<FSoundContainerEntry>& Entries = MutableAction.Sounds->SoundData;
			const auto IsOpenEntry = [&MutableAction, &Entries](int32 Index)
			{
				return Entries[Index].SoundWave.IsNull() && FindBoundParameter(MutableAction.AsCardAction(), SoundContainer::MakeWavePropertyPath(MutableAction.Consumer->ContainerPath, Index)).IsNone();
			};
			int32 NextOpen = 0;
			for (USoundWave* Wave : NewWaves)
			{
				while (NextOpen < Entries.Num() && !IsOpenEntry(NextOpen))
				{
					++NextOpen;
				}

				FSoundContainerEntry& Entry = NextOpen < Entries.Num() ? Entries[NextOpen++] : Entries.AddDefaulted_GetRef();
				Entry.SoundWave = Wave;
			}

			// Each new entry takes the playback values the action reads.
			MutableAction.Sounds->Conform(*MutableAction.Consumer->Rules);
		}
	}

	bool SSubsonicPlayActionCard::CanAcceptSoundDrop(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context)
	{
		using namespace PlayActionCardModel;

		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		return Action && ResolveSoundDrop(*Action, PlayActionCardPrivate::GetDraggedAssets(DragDropEvent), Context.bIsReadOnly) != ESoundDrop::None;
	}

	bool SSubsonicPlayActionCard::DropSounds(const FDragDropEvent& DragDropEvent, const FActionEventViewContext& Context)
	{
		using namespace PlayActionCardModel;

		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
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

	void SSubsonicPlayActionCard::RemoveKnobBinding(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target)
	{
		using namespace PlayActionCardModel;

		const FName BindingPath = PlayActionCardPrivate::GetKnobBindingPath(Context, Target);
		if (Context.bIsReadOnly || PlayActionCardPrivate::GetBoundParameter(Context, BindingPath).IsNone())
		{
			return;
		}

		// Asked before the edit opens, as a confirmation dialog runs a nested loop that ticks the editor.
		if (Context.OnConfirmBindingEdit.IsBound() && !Context.OnConfirmBindingEdit.Execute())
		{
			return;
		}

		FScopedActionEdit Edit(Context, FText::Format(LOCTEXT("UnbindKnobTransaction", "Unbind {0}"), GetKnobSpec(Target.Knob, 0.0f).Caption), EActionEventViewMutation::Value);
		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(Edit, Context))
		{
			MutableAction.Action->RemovePropertyBinding(BindingPath);
		}
	}

	void SSubsonicPlayActionCard::RemoveWave(const FActionEventViewContext& Context, int32 Index)
	{
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action || !Action->Sounds.SoundData.IsValidIndex(Index))
		{
			return;
		}

		FScopedActionEdit Edit(Context, LOCTEXT("RemoveWaveTransaction", "Remove Wave"), EActionEventViewMutation::Structural);
		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(Edit, Context))
		{
			// A binding names its entry by index, so the removed entry's bindings go with it and each later entry's move down
			// with it, in index order, so a move never lands on a binding still to move.
			struct FEntryBinding
			{
				FName Parameter;
				FName Path;
				int32 EntryIndex = INDEX_NONE;
				FString Rest;
			};

			TArray<FEntryBinding> EntryBindings;
			for (const TPair<FName, Core::FSubsonicEventActionBoundProperties>& Binding : MutableAction.Action->GetBindings())
			{
				for (const FName& Path : Binding.Value.Properties)
				{
					FEntryBinding EntryBinding{ .Parameter = Binding.Key, .Path = Path };
					if (PlayActionCardPrivate::ParseEntryBindingPath(MutableAction.Consumer->ContainerPath, Path, EntryBinding.EntryIndex, EntryBinding.Rest) && EntryBinding.EntryIndex >= Index)
					{
						EntryBindings.Add(MoveTemp(EntryBinding));
					}
				}
			}

			EntryBindings.Sort([](const FEntryBinding& A, const FEntryBinding& B)
			{
				return A.EntryIndex < B.EntryIndex;
			});

			for (const FEntryBinding& EntryBinding : EntryBindings)
			{
				MutableAction.Action->RemovePropertyBinding(EntryBinding.Path);
				if (EntryBinding.EntryIndex > Index)
				{
					const FString MovedPath = SoundContainer::MakeEntryPropertyPath(MutableAction.Consumer->ContainerPath, EntryBinding.EntryIndex - 1).ToString() + EntryBinding.Rest;
					MutableAction.Action->AddPropertyBinding(EntryBinding.Parameter, FName(*MovedPath));
				}
			}

			MutableAction.Sounds->SoundData.RemoveAt(Index);
		}
	}

	void SSubsonicPlayActionCard::SetKnobBinding(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target, FName ParameterName)
	{
		using namespace PlayActionCardModel;

		const FName BindingPath = PlayActionCardPrivate::GetKnobBindingPath(Context, Target);
		if (ParameterName.IsNone() || !PlayActionCardPrivate::CanBindValue(Context, BindingPath) || PlayActionCardPrivate::GetBoundParameter(Context, BindingPath) == ParameterName)
		{
			return;
		}

		// Asked before the edit opens, as a confirmation dialog runs a nested loop that ticks the editor.
		if (Context.OnConfirmBindingEdit.IsBound() && !Context.OnConfirmBindingEdit.Execute())
		{
			return;
		}

		const USubsonicEventCollection* Collection = Context.Collection.Get();
		if (!Collection)
		{
			return;
		}

		FScopedActionEdit Edit(Context, FText::Format(LOCTEXT("BindKnobTransaction", "Bind {0}"), GetKnobSpec(Target.Knob, 0.0f).Caption), EActionEventViewMutation::Value);
		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(Edit, Context))
		{
			MutableAction.Action->AddPropertyBinding(ParameterName, BindingPath);
			BindingMenu::SeedBoundValues(Collection->GetDefinition(), Context.ActionHandle.Event.EventName, *MutableAction.Action, *MutableAction.ActionStruct);
		}
	}

	void SSubsonicPlayActionCard::SetKnobValue(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec, float Value)
	{
		using namespace PlayActionCardModel;

		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action || IsKnobBound(*Action, Target))
		{
			return;
		}

		const float KnobValue = ClampKnobToWindow(Spec, GetEditableEntryTimes(*Action, Target.EntryIndex), ClampKnobValue(Spec, Value));
		if (ReadKnobValue(Action->Sounds, Target) == KnobValue)
		{
			return;
		}

		FScopedActionEdit Edit(Context, FText::Format(LOCTEXT("SetKnobTransaction", "Set {0}"), Spec.Caption), EActionEventViewMutation::Value);
		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(Edit, Context))
		{
			WriteKnobValue(*MutableAction.Sounds, Target, KnobValue);
		}
	}

	void SSubsonicPlayActionCard::SetSound(const FActionEventViewContext& Context, USoundWave* Sound)
	{
		using namespace PlayActionCardModel;

		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action)
		{
			return;
		}

		const TArray<FSoundContainerEntry>& Entries = Action->Sounds.SoundData;
		const bool bIsPlayable = !Sound || ResolveSoundKind(Sound) == ESoundKind::Wave || Sound->IsA<UMetaSoundSource>();
		const bool bIsHeld = Action->Sounds.IsMode<FSoundContainerMode_Sound>() && Entries.Num() <= 1 && PlayActionCardModel::LoadSound(*Action) == Sound;
		if (!bIsPlayable || bIsHeld)
		{
			return;
		}

		FScopedActionEdit Edit(Context, LOCTEXT("SetSoundTransaction", "Set Sound"), EActionEventViewMutation::Structural);
		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(Edit, Context))
		{
			// A clear empties the one entry rather than removing it, so a binding on it keeps an entry to drive, and the entry
			// keeps the values it played with.
			FSoundContainer& Sounds = *MutableAction.Sounds;
			FSoundContainerEntry Entry = Sounds.SoundData.IsEmpty() ? FSoundContainerEntry() : Sounds.SoundData[0];
			const USoundWave* OldWave = Entry.SoundWave.IsNull() ? nullptr : Entry.SoundWave.LoadSynchronous();
			Entry.SoundWave = Sound;
			Sounds.Mode.InitializeAs<FSoundContainerMode_Sound>();
			Sounds.SoundData = { MoveTemp(Entry) };
			Sounds.Conform(*MutableAction.Consumer->Rules);

			// A wave in place of a wave keeps the window, fades and release where they were in it.
			if (OldWave && Sound && ResolveSoundKind(OldWave) == ESoundKind::Wave && ResolveSoundKind(Sound) == ESoundKind::Wave)
			{
				ScaleEntryTimeValues(MutableAction.AsCardAction(), Sounds, 0, OldWave->Duration, Sound->Duration);
			}
			if (Sound)
			{
				// As the action's OnPostLoad does: a MetaSound reports its graph's inputs only once initialized, and
				// pruning against a partial set would drop entries it still exposes.
				Sound->InitResources();
			}
			PlayActionCardPrivate::RemoveStaleParameters(MutableAction);
		}
	}

	void SSubsonicPlayActionCard::ReplaceWave(const FActionEventViewContext& Context, const int32 Index, USoundWave* Wave)
	{
		using namespace PlayActionCardModel;

		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action || !Wave || !Action->Sounds.IsMode<FSoundContainerMode_Selector>() || !Action->Sounds.SoundData.IsValidIndex(Index)
			|| ResolveSoundKind(Wave) != ESoundKind::Wave || !CanSelectWave(*Action, *Wave)
			|| !FindBoundParameter(*Action, SoundContainer::MakeWavePropertyPath(Action->Consumer.ContainerPath, Index)).IsNone())
		{
			return;
		}

		// By the loaded object too, which a redirect from a renamed asset leads to where the stored path does not.
		const TSoftObjectPtr<USoundWave>& HeldWave = Action->Sounds.SoundData[Index].SoundWave;
		if (HeldWave.Get() == Wave || HeldWave.ToSoftObjectPath() == FSoftObjectPath(Wave))
		{
			return;
		}

		FScopedActionEdit Edit(Context, LOCTEXT("ReplaceWaveTransaction", "Replace Wave"), EActionEventViewMutation::Structural);
		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(Edit, Context))
		{
			FSoundContainerEntry& Entry = MutableAction.Sounds->SoundData[Index];
			const USoundWave* OldWave = Entry.SoundWave.IsNull() ? nullptr : Entry.SoundWave.LoadSynchronous();
			Entry.SoundWave = Wave;

			// The new wave keeps the window, fades and release where they were in the old one.
			if (OldWave && ResolveSoundKind(OldWave) == ESoundKind::Wave)
			{
				ScaleEntryTimeValues(MutableAction.AsCardAction(), *MutableAction.Sounds, Index, OldWave->Duration, Wave->Duration);
			}
		}
	}

	void SSubsonicPlayActionCard::SetPlaybackMode(const FActionEventViewContext& Context, const ESubsonicPlaybackMode Mode)
	{
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		const TOptional<ESubsonicPlaybackMode> CurrentMode = Action ? PlayActionCardModel::GetPlaybackMode(*Action) : TOptional<ESubsonicPlaybackMode>();
		if (!CurrentMode.IsSet() || CurrentMode.GetValue() == Mode)
		{
			return;
		}

		// The knobs and lanes read which values a loop leaves out every frame, so nothing the card is built from changes.
		FScopedActionEdit Edit(Context, LOCTEXT("SetPlaybackModeTransaction", "Set Playback Mode"), EActionEventViewMutation::Value);
		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(Edit, Context))
		{
			PlayActionCardModel::WritePlaybackMode(*MutableAction.Action, *MutableAction.ActionStruct, Mode);
		}
	}

	void SSubsonicPlayActionCard::SetSoundMode(const FActionEventViewContext& Context, const UScriptStruct& ModeType)
	{
		static const FName AbstractName = "Abstract";
		if (!ensureMsgf(!ModeType.HasMetaData(AbstractName), TEXT("'%s' is an abstract sound mode"), *ModeType.GetName()))
		{
			return;
		}

		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		const bool bWouldHideBinding = Action && !Action->Sounds.IsMode<FSoundContainerMode_Selector>()
			&& ModeType.IsChildOf(FSoundContainerMode_Selector::StaticStruct()) && PlayActionCardModel::IsSoundBound(*Action);
		if (!Action || Action->Sounds.Mode.GetScriptStruct() == &ModeType || bWouldHideBinding)
		{
			return;
		}

		// One selection rule for another changes nothing the card is built from, as the row's drop-down reads the rule every
		// frame, unless conforming empties entries the card has rows for: a wave the action's rules do not select, which the Details
		// array let in.
		const bool bEmptiesEntries = Algo::AnyOf(Action->Sounds.SoundData, [&Action](const FSoundContainerEntry& Entry)
		{
			const USoundWave* Wave = Entry.SoundWave.IsNull() ? nullptr : Entry.SoundWave.LoadSynchronous();
			return Wave && !PlayActionCardModel::CanSelectWave(*Action, *Wave);
		});
		const bool bIsRuleChange = Action->Sounds.IsMode<FSoundContainerMode_Selector>() && ModeType.IsChildOf(FSoundContainerMode_Selector::StaticStruct())
			&& !bEmptiesEntries;
		FScopedActionEdit Edit(Context,
			bIsRuleChange ? LOCTEXT("SetWaveSelectionTransaction", "Set Wave Selection") : LOCTEXT("SetSoundModeTransaction", "Set Sound Mode"),
			bIsRuleChange ? EActionEventViewMutation::Value : EActionEventViewMutation::Structural);
		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(Edit, Context))
		{
			PlayActionCardPrivate::SwitchToMode(MutableAction, ModeType);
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
		return SNew(SSubsonicAssetSlot)
			.AllowedClass(USoundWave::StaticClass())
			.Hint(bIsSelector ? LOCTEXT("AddWavesSlotHint", "drop sounds here") : LOCTEXT("EmptySoundSlotHint", "drop a sound here"))
			.IsDropTarget_Lambda([this]()
			{
				return bIsAcceptingSoundDrag;
			})
			.OnShouldFilterAsset_Static(bIsSelector ? &ShouldFilterSelectorAsset : &ShouldFilterSoundAsset)
			.OnAssetPicked(this, bIsSelector ? &SSubsonicPlayActionCard::OnWavePicked : &SSubsonicPlayActionCard::OnSoundPicked)
			.PickerToolTipText(bIsSelector
				? LOCTEXT("AddWaveTooltip", "Pick a SoundWave to add, or drop several here")
				: LOCTEXT("PickSoundTooltip", "Pick a SoundWave or a MetaSound, or drop one here. Several SoundWaves dropped together make a Selector."))
			.Visibility_Lambda([this, bIsSelector]()
			{
				const bool bCanAdd = bIsSelector ? !Context.bIsReadOnly : CanEditSound(Context);
				return bCanAdd ? EVisibility::Visible : EVisibility::Collapsed;
			});
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::BuildKnob(const PlayActionCardModel::FKnobTarget& Target)
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		const TOptional<PlayActionCardModel::FCardAction> ActionAtBuild = PlayActionCardModel::FindCardAction(Context);
		const float TimeLimitSeconds = ActionAtBuild ? GetKnobTimeLimit(*ActionAtBuild, Target.EntryIndex) : 0.0f;
		const FKnobSpec Spec = GetKnobSpec(Target.Knob, TimeLimitSeconds, Target.EntryIndex != INDEX_NONE && !IsTimeKnob(Target.Knob));
		const FName BindingPath = PlayActionCardPrivate::GetKnobBindingPath(Context, Target);

		const FLinearColor AccentColor = GetColor("SubsonicEditor.Color.Accent").GetSpecifiedColor();

		// The knob turns in arc positions (0 at the start of the arc, 1 at its end); the spec maps them to the value. A bound
		// knob shows the parameter's default, which the binding copies into the value, and names the parameter in its tooltip.
		const TSharedRef<SWidget> Knob = SNew(UE::Audio::WidgetToolkit::SAudioToolkitKnobWidget)
			.Settings(MakeKnobSettings(Spec.Caption))
			.FillColor(MakeKnobColorAttribute(Context, Target, AccentColor))
			.IndicatorColor(MakeKnobColorAttribute(Context, Target, AccentColor))
			.TitleColor(MakeKnobColorAttribute(Context, Target, FSlateColor::UseSubduedForeground()))
			.LabelTextColor(MakeKnobColorAttribute(Context, Target, FSlateColor::UseForeground()))
			.Value_Lambda([this, Spec, Target]()
			{
				const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
				return Action ? KnobValueToArcPosition(Spec, ReadKnobValue(Action->Sounds, Target)) : 0.0f;
			})
			.IsEnabled_Lambda([this, Target]()
			{
				return CanEditKnob(Context, Target);
			})
			.ToolTipText_Lambda([this, Spec, Target, BindingPath]()
			{
				const TOptional<PlayActionCardModel::FCardAction> AppliedAction = PlayActionCardModel::FindCardAction(Context);
				if (AppliedAction && !IsKnobApplied(*AppliedAction, Target.Knob))
				{
					return FText::Format(LOCTEXT("KnobNotAppliedTooltip", "Not used while the Playback Mode is Loop.\n\n{0}"), Spec.Tooltip);
				}

				const FText About = Context.bIsReadOnly ? LOCTEXT("KnobReadOnlyTooltip", "Inherited: edit this on the ancestor that authors this action.") : Spec.Tooltip;
				const FName BoundParameter = GetBoundParameter(Context, BindingPath);
				if (BoundParameter.IsNone())
				{
					// A binding on what holds the value, such as its entry or the container, drives it too.
					const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
					FName HolderPath;
					const FName HolderParameter = Action ? FindBoundParameter(*Action, BindingPath, &HolderPath) : NAME_None;
					return HolderParameter.IsNone()
						? About
						: FText::Format(LOCTEXT("KnobHolderBoundTooltip", "Driven by the binding of {0} to {1}; change it in the Inspector.\n\n{2}"),
							FText::FromName(HolderPath), FText::FromName(HolderParameter), About);
				}

				return FText::Format(LOCTEXT("KnobBoundTooltip", "{0}\n\n{1}"), MakeBoundParameterText(Context, BoundParameter, GetKnobProperty(Target)), About);
			})
			.ValueText_Lambda([this, Spec, Target]()
			{
				const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
				return Action ? FormatKnobValue(Spec, ReadKnobValue(Action->Sounds, Target)) : FText::GetEmpty();
			})
			.OnValueChanged_Lambda([this, Spec, Target](float ArcPosition)
			{
				OnKnobArcPositionChanged(Target, Spec, ArcPosition);
			})
			.OnMouseCaptureEnd_Lambda([this]()
			{
				PendingDragEdit.Reset();
			})
			.OnResetToDefault_Lambda([this, Spec, Target]()
			{
				SetKnobValue(Context, Target, Spec, GetKnobDefaultValue(Target.Knob));
			})
			.OnValueTextCommitted_Lambda([this, Spec, Target](const FText& Text)
			{
				const TOptional<float> Value = ParseKnobValue(Spec, Text);

				if (Value.IsSet() && CanEditKnob(Context, Target))
				{
					SetKnobValue(Context, Target, Spec, *Value);
				}
			})
			.OnContextMenuOpening_Lambda([this, Spec, Target]()
			{
				FMenuBuilder MenuBuilder(true /*bInShouldCloseWindowAfterMenuSelection*/, nullptr);
				MenuBuilder.AddMenuEntry(
					LOCTEXT("ResetKnobToDefault", "Reset to Default"),
					LOCTEXT("ResetKnobToDefault_Tooltip", "Return this value to its default. Ctrl+click the knob does the same."),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateSPLambda(this, [this, Spec, Target]()
						{
							SetKnobValue(Context, Target, Spec, GetKnobDefaultValue(Target.Knob));
						}),
						FCanExecuteAction::CreateSPLambda(this, [this, Target]()
						{
							return CanEditKnob(Context, Target);
						})));

				return TSharedPtr<SWidget>(MenuBuilder.MakeWidget());
			});

		// The binding button over the knob's top right, as the mock places it, drawn as a lane box's: shown while the knob
		// is hovered, while its menu is open, and while the value is bound, when it turns blue. An inherited row shows only a
		// binding, and a knob a binding on its entry or container drives offers none (see CanBindValue).
		TSharedPtr<SComboButton> BindButton;
		const TSharedRef<SOverlay> KnobWithButton = SNew(SOverlay)
			+ SOverlay::Slot()
			[
				Knob
			]
			+ SOverlay::Slot()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Top)
			[
				SAssignNew(BindButton, SComboButton)
				.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
				.HasDownArrow(false)
				.ContentPadding(FMargin(0.0f))
				.IsEnabled_Lambda([this, BindingPath]()
				{
					return CanBindValue(Context, BindingPath);
				})
				.ToolTipText_Lambda([this, Target, BindingPath]()
				{
					const FName BoundParameter = GetBoundParameter(Context, BindingPath);
					return BoundParameter.IsNone()
						? LOCTEXT("BindKnobTooltip", "Bind this value to a parameter.")
						: FText::Format(LOCTEXT("ChangeKnobBindingTooltip", "{0} Click to change or remove the binding."), MakeBoundParameterText(Context, BoundParameter, GetKnobProperty(Target)));
				})
				.OnGetMenuContent_Lambda([this, Target]()
				{
					return MakeBindingMenu(Target);
				})
				.ButtonContent()
				[
					SNew(SBorder)
					.BorderImage(&GetLaneStyle().BindButtonBrush)
					.BorderBackgroundColor_Lambda([this, BindingPath]()
					{
						const FWaveformLaneStyle& LaneStyle = GetLaneStyle();
						return FSlateColor(GetBoundParameter(Context, BindingPath).IsNone() ? LaneStyle.BindButtonColor : LaneStyle.BoundColor);
					})
					.Padding(0.5f * (BindButtonSize - BindIconSize))
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Link"))
						.DesiredSizeOverride(FVector2D(BindIconSize, BindIconSize))
						.ColorAndOpacity_Lambda([this, BindingPath]()
						{
							const FWaveformLaneStyle& LaneStyle = GetLaneStyle();
							return FSlateColor(GetBoundParameter(Context, BindingPath).IsNone() ? LaneStyle.BindIconColor : LaneStyle.BoundIconColor);
						})
					]
				]
			];

		BindButton->SetVisibility(TAttribute<EVisibility>::CreateLambda([this, BindingPath, WeakKnob = TWeakPtr<SOverlay>(KnobWithButton), WeakButton = TWeakPtr<SComboButton>(BindButton)]()
		{
			if (!GetBoundParameter(Context, BindingPath).IsNone())
			{
				return EVisibility::Visible;
			}

			const TSharedPtr<SOverlay> KnobOverlay = WeakKnob.Pin();
			const TSharedPtr<SComboButton> Button = WeakButton.Pin();
			const bool bIsInUse = (KnobOverlay.IsValid() && KnobOverlay->IsHovered()) || (Button.IsValid() && Button->IsOpen());
			return bIsInUse && CanBindValue(Context, BindingPath) ? EVisibility::Visible : EVisibility::Hidden;
		}));

		return KnobWithButton;
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::BuildKnobBank(EKnobBank Bank, int32 EntryIndex)
	{
		using namespace PlayActionCardModel;

		// Three rows of three: the level and the window on top, pitch and the filters in the middle, the envelope
		// stages at the bottom. A selector's shared bank leaves the window and the envelope to each wave's row, so its
		// level, pitch and filters make a square of their own: the level and pitch over the filters.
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

		constexpr FKnobCell SharedCells[] =
		{
			{ EKnob::Volume, 0, 0 },
			{ EKnob::Pitch, 1, 0 },
			{ EKnob::HighPass, 0, 1 },
			{ EKnob::LowPass, 1, 1 }
		};

		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		TSharedRef<SGridPanel> Grid = SNew(SGridPanel);
		for (const FKnobCell& Cell : Bank == EKnobBank::Shared ? TConstArrayView<FKnobCell>(SharedCells) : TConstArrayView<FKnobCell>(Cells))
		{
			TOptional<FKnobTarget> Target;
			switch (Bank)
			{
				case EKnobBank::Sound:
					Target = Action ? GetBankKnobTarget(*Action, Cell.Knob) : TOptional<FKnobTarget>();
					break;

				case EKnobBank::Shared:
					Target = FKnobTarget{ .Knob = Cell.Knob, .EntryIndex = INDEX_NONE };
					break;

				case EKnobBank::Entry:
					Target = FKnobTarget{ .Knob = Cell.Knob, .EntryIndex = EntryIndex };
					break;
			}

			// A value the action's rules never apply has no knob, and leaves its cell empty. One its settings leave out, as a
			// loop leaves out its window's fade out, grays out instead (see CanEditKnob).
			if (!Target.IsSet() || !Action || !IsKnobAppliedByRules(*Action, Cell.Knob))
			{
				continue;
			}

			// The v1.9 mock's 58 px knob column
			Grid->AddSlot(Cell.Column, Cell.Row)
			.Padding(2.0f)
			[
				SNew(SBox)
				.WidthOverride(58.0f)
				[
					BuildKnob(*Target)
				]
			];
		}

		return Grid;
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
						.Text(MakeWaveNameText(&Wave))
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
					// Sound mode's one wave is the first entry.
					MakeEditableLane(Wave, MinLaneHeight, 0)
				]
			];
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::BuildSelector(const PlayActionCardModel::FCardAction& Action)
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		const FSlateBrush* DragOverBrush = GetBrush("SubsonicEventCollection.SlotCard.DragOver");
		const FSlateBrush* SlotBrush = GetBrush("SubsonicEventCollection.SlotCard");
		const FSlateBrush* RowDragOverBrush = GetBrush("SubsonicEventCollection.WaveRow.DragOver");

		// The rows a drag would replace the wave of now, while the selector's outline, which adds waves, gives way to them.
		const TSharedRef<int32> AcceptingRows = MakeShared<int32>(0);

		// The first wave with a lane starts open, so the card shows a lane as it does in Sound mode.
		const TArray<FSoundContainerEntry>& Entries = Action.Sounds.SoundData;
		ExpandedWaveIndex = INDEX_NONE;
		for (int32 Index = 0; Index < Entries.Num() && ExpandedWaveIndex == INDEX_NONE; ++Index)
		{
			if (GetEntryWave(Action, Index))
			{
				ExpandedWaveIndex = Index;
			}
		}

		TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			// A wave dropped on a row takes the place of its wave; one dropped anywhere else on the card is added, as the empty
			// slot at the end shows.
			Rows->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 3.0f)
			[
				SNew(SSelectorRowDropTarget)
				.AcceptingRows(AcceptingRows)
				.DragOverBrush(RowDragOverBrush)
				.CanAcceptDrop([this, Index](const FDragDropEvent& DragDropEvent)
				{
					const TOptional<FCardAction> RowAction = FindCardAction(Context);
					return RowAction && FindReplacementWave(*RowAction, Index, GetDraggedAssets(DragDropEvent), Context.bIsReadOnly) != nullptr;
				})
				.OnDropped([this, Index](const FDragDropEvent& DragDropEvent)
				{
					const TOptional<FCardAction> RowAction = FindCardAction(Context);
					const FAssetData* Asset = RowAction ? FindReplacementWave(*RowAction, Index, GetDraggedAssets(DragDropEvent), Context.bIsReadOnly) : nullptr;
					USoundWave* Wave = Asset ? Cast<USoundWave>(Asset->GetAsset()) : nullptr;
					if (!Wave)
					{
						return false;
					}

					// The row takes the drop, so the card, which would add it, never sees it to clear its own outline.
					bIsAcceptingSoundDrag = false;
					ReplaceWave(Context, Index, Wave);
					return true;
				})
				[
					BuildSelectorRow(Index, Entries[Index].SoundWave.IsNull() ? nullptr : Entries[Index].SoundWave.LoadSynchronous())
				]
			];
		}

		FillSelectorRow(ExpandedWaveIndex);

		Rows->AddSlot()
		.AutoHeight()
		[
			BuildEmptySlot(true)
		];

		if (Entries.IsEmpty() && Context.bIsReadOnly)
		{
			Rows->AddSlot()
			.AutoHeight()
			[
				MakeHint(LOCTEXT("NoWavesHint", "No waves"))
			];
		}

		return SNew(SBorder)
			.BorderImage_Lambda([this, DragOverBrush, SlotBrush, AcceptingRows]()
			{
				return bIsAcceptingSoundDrag && *AcceptingRows == 0 ? DragOverBrush : SlotBrush;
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
				.Text(MakeWaveNameText(Wave))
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
					MakeLane(*Wave, SelectorRowLaneHeight, false, MakeLaneEnvelopeAttribute(Context, Index))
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
			.ToolTipText(LOCTEXT("RemoveWaveTooltip", "Remove this wave (or middle-click its row)"))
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
						FillSelectorRow(ExpandedWaveIndex);
					}
					return FReply::Handled();
				})
				[
					Header
				]
			];

		if (bHasLane)
		{
			// Filled as the row first opens (see FillSelectorRow).
			const TSharedRef<SBox> OpenArea = SNew(SBox)
				.Visibility_Lambda([this, Index]()
				{
					return ExpandedWaveIndex == Index ? EVisibility::Visible : EVisibility::Collapsed;
				});
			SelectorRowAreas.Add(Index, FSelectorRowArea{ .Area = OpenArea, .Wave = Wave });

			Row->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 4.0f, 0.0f, 2.0f)
			[
				OpenArea
			];
		}

		// A middle click anywhere on the row, its lanes included, removes its wave, as its X button does, and a right click
		// opens a menu whose Delete does the same. The middle button works as a button does: the row takes the mouse as it
		// goes down, and removes the wave only if it comes up over the row again.
		const TSharedRef<TWeakPtr<SWidget>> RowWidget = MakeShared<TWeakPtr<SWidget>>();
		TSharedRef<SBorder> RowBorder = SNew(SBorder)
			.BorderImage_Lambda([this, Index, RowBrush, OpenRowBrush]()
			{
				return ExpandedWaveIndex == Index ? OpenRowBrush : RowBrush;
			})
			.Padding(FMargin(6.0f, 3.0f))
			.OnMouseButtonDown_Lambda([this, RowWidget](const FGeometry&, const FPointerEvent& MouseEvent)
			{
				const FKey Button = MouseEvent.GetEffectingButton();
				const TSharedPtr<SWidget> PressedRow = RowWidget->Pin();
				if (Context.bIsReadOnly || !PressedRow.IsValid())
				{
					return FReply::Unhandled();
				}

				if (Button == EKeys::MiddleMouseButton)
				{
					return FReply::Handled().CaptureMouse(PressedRow.ToSharedRef());
				}

				// The right button opens the row's own menu as it comes up, rather than the action row's.
				return Button == EKeys::RightMouseButton ? FReply::Handled() : FReply::Unhandled();
			})
			.OnMouseButtonUp_Lambda([this, Index, RowWidget](const FGeometry& RowGeometry, const FPointerEvent& MouseEvent)
			{
				if (Context.bIsReadOnly)
				{
					return FReply::Unhandled();
				}

				if (MouseEvent.GetEffectingButton() == EKeys::MiddleMouseButton)
				{
					const TSharedPtr<SWidget> ReleasedRow = RowWidget->Pin();
					if (!ReleasedRow.IsValid() || !ReleasedRow->HasMouseCapture())
					{
						return FReply::Unhandled();
					}

					if (RowGeometry.IsUnderLocation(MouseEvent.GetScreenSpacePosition()))
					{
						RemoveWave(Context, Index);
					}
					return FReply::Handled().ReleaseMouseCapture();
				}

				if (MouseEvent.GetEffectingButton() != EKeys::RightMouseButton)
				{
					return FReply::Unhandled();
				}

				// Its Delete removes this wave alone, where the action row's would delete the whole action.
				FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection*/ true, nullptr);
				MenuBuilder.AddMenuEntry(
					LOCTEXT("DeleteWaveMenuEntry", "Delete"),
					LOCTEXT("DeleteWaveMenuTooltip", "Remove this wave from the selector."),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
					FUIAction(FExecuteAction::CreateSPLambda(this, [this, Index]()
					{
						RemoveWave(Context, Index);
					})));

				const FWidgetPath WidgetPath = MouseEvent.GetEventPath() ? *MouseEvent.GetEventPath() : FWidgetPath();
				FSlateApplication::Get().PushMenu(AsShared(), WidgetPath, MenuBuilder.MakeWidget(), MouseEvent.GetScreenSpacePosition(), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
				return FReply::Handled();
			})
			[
				Row
			];
		*RowWidget = RowBorder;
		return RowBorder;
	}

	void SSubsonicPlayActionCard::FillSelectorRow(int32 Index)
	{
		FSelectorRowArea* RowArea = SelectorRowAreas.Find(Index);
		const USoundWave* Wave = RowArea ? RowArea->Wave.Get() : nullptr;
		if (!RowArea || !RowArea->Area.IsValid() || RowArea->bIsFilled || !Wave)
		{
			return;
		}

		// The open row reads as a Sound mode card: the wave's lane, stretched to the height of a bank of its own values.
		RowArea->bIsFilled = true;
		RowArea->Area->SetContent(
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				MakeEditableLane(*Wave, PlayActionCardPrivate::SelectorRowOpenLaneHeight, Index)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(8.0f, 0.0f, 0.0f, 0.0f)
			[
				BuildKnobBank(EKnobBank::Entry, Index)
			]);
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::MakeBindingMenu(const PlayActionCardModel::FKnobTarget& Target) const
	{
		using namespace PlayActionCardModel;

		// The menu can outlive a rebuild of the card, so it holds the context, never the card.
		const USubsonicEventCollection* Collection = Context.Collection.Get();
		const FName BindingPath = PlayActionCardPrivate::GetKnobBindingPath(Context, Target);

		BindingMenu::FMenuArgs Args;
		Args.Collection = Collection ? &Collection->GetDefinition() : nullptr;
		Args.EventName = Context.ActionHandle.Event.EventName;
		Args.TargetProperty = GetKnobProperty(Target);
		Args.GetCurrentBinding = [MenuContext = Context, BindingPath]()
		{
			return PlayActionCardPrivate::GetBoundParameter(MenuContext, BindingPath);
		};
		Args.OnBind = [MenuContext = Context, Target](FName ParameterName)
		{
			SetKnobBinding(MenuContext, Target, ParameterName);
		};
		Args.OnUnbind = [MenuContext = Context, Target]()
		{
			RemoveKnobBinding(MenuContext, Target);
		};
		return BindingMenu::MakeMenu(Args);
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::MakeEditableLane(const USoundWave& Wave, float Height, int32 EntryIndex)
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		const TOptional<PlayActionCardModel::FCardAction> ActionAtBuild = PlayActionCardModel::FindCardAction(Context);
		const float TimeLimitSeconds = ActionAtBuild ? GetKnobTimeLimit(*ActionAtBuild, EntryIndex) : 0.0f;

		FLaneHandleEditing HandleEditing;
		HandleEditing.CanBindHandle = FIsWaveformLaneHandleBindable::CreateSPLambda(this, [this, EntryIndex](EWaveformLaneHandle Handle)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action && IsKnobApplied(*Action, GetKnobForLaneHandle(Handle))
				&& CanBindValue(Context, GetKnobPropertyPath(Action->Consumer.ContainerPath, GetLaneHandleTarget(*Action, Handle, EntryIndex)));
		});
		HandleEditing.GetHandleLabel = FGetWaveformLaneHandleLabel::CreateSPLambda(this, [this, EntryIndex, TimeLimitSeconds](EWaveformLaneHandle Handle)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			if (!Action)
			{
				return FText::GetEmpty();
			}

			const FKnobTarget Target = GetLaneHandleTarget(*Action, Handle, EntryIndex);
			const FName BoundParameter = Action->Action.GetBoundParameterForProperty(GetKnobPropertyPath(Action->Consumer.ContainerPath, Target));
			if (!BoundParameter.IsNone())
			{
				return FText::FromName(BoundParameter);
			}

			const FKnobSpec Spec = GetKnobSpec(Target.Knob, TimeLimitSeconds);
			return FText::Format(LOCTEXT("LaneBoxLabel", "{0} {1}"), Spec.Caption, FormatKnobValue(Spec, ReadKnobValue(Action->Sounds, Target)));
		});
		// Bound by a binding of its own, whose button changes or removes it. A box a binding on its entry or container
		// drives shows no button, as its knob shows none, and only stops taking drags (see IsHandleEditable).
		HandleEditing.IsHandleBound = FIsWaveformLaneHandleBound::CreateSPLambda(this, [this, EntryIndex](EWaveformLaneHandle Handle)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action && !Action->Action.GetBoundParameterForProperty(GetKnobPropertyPath(Action->Consumer.ContainerPath, GetLaneHandleTarget(*Action, Handle, EntryIndex))).IsNone();
		});
		HandleEditing.IsHandleEditable = FIsWaveformLaneHandleEditable::CreateSPLambda(this, [this, EntryIndex](EWaveformLaneHandle Handle)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			// A bar or a box of a value the action does not apply never drags.
			return Action && IsKnobApplied(*Action, GetKnobForLaneHandle(Handle)) && CanEditKnob(Context, GetLaneHandleTarget(*Action, Handle, EntryIndex));
		});
		HandleEditing.OnHandleBindRequested = FOnWaveformLaneHandleBindRequested::CreateSP(this, &SSubsonicPlayActionCard::OnLaneHandleBindRequested, EntryIndex);
		HandleEditing.OnHandleDragEnded = FSimpleDelegate::CreateSP(this, &SSubsonicPlayActionCard::OnLaneHandleDragEnded);
		HandleEditing.OnHandleDragged = FOnWaveformLaneHandleDragged::CreateSP(this, &SSubsonicPlayActionCard::OnLaneHandleDragged, EntryIndex);

		return SNew(SOverlay)
			+ SOverlay::Slot()
			[
				MakeLane(Wave, Height, true, MakeLaneEnvelopeAttribute(Context, EntryIndex), HandleEditing)
			]
			+ SOverlay::Slot()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Top)
			.Padding(0.0f, 2.0f, 4.0f, 0.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.0f, 0.0f, 2.0f, 0.0f)
				[
					MakeBrowseToWaveButton(Wave)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					MakeLoopToggle(Context)
				]
			];
	}

	void SSubsonicPlayActionCard::ApplyDragValue(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec, float Value)
	{
		using namespace PlayActionCardModel;

		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action)
		{
			return;
		}

		const float KnobValue = ClampKnobToWindow(Spec, GetEditableEntryTimes(*Action, Target.EntryIndex), ClampKnobValue(Spec, Value));
		if (!PendingDragEdit.IsValid())
		{
			// Opened by the first change, so a press that moves nothing leaves no undo entry.
			if (ReadKnobValue(Action->Sounds, Target) == KnobValue)
			{
				return;
			}

			PendingDragStartValue = ReadKnobValue(Action->Sounds, Target);
			PendingDragEdit = MakeUnique<FScopedActionEdit>(Context, FText::Format(LOCTEXT("SetKnobTransaction", "Set {0}"), Spec.Caption), EActionEventViewMutation::Value);
		}

		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(*PendingDragEdit, Context))
		{
			WriteKnobValue(*MutableAction.Sounds, Target, KnobValue);
			Context.OnMutated.ExecuteIfBound(Context.ActionHandle, EActionEventViewMutation::Interactive);
		}
	}

	void SSubsonicPlayActionCard::OnKnobArcPositionChanged(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec, float ArcPosition)
	{
		ApplyDragValue(Target, Spec, PlayActionCardModel::ArcPositionToKnobValue(Spec, ArcPosition));
	}

	void SSubsonicPlayActionCard::OnLaneDataInvalidated(const USoundWave& Wave)
	{
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (Action && PlayActionCardModel::GetCardWaves(*Action).Contains(&Wave))
		{
			Context.OnRequestRefresh.ExecuteIfBound();
		}
	}

	void SSubsonicPlayActionCard::OnLaneHandleBindRequested(EWaveformLaneHandle Handle, const FVector2D& ScreenPosition, int32 EntryIndex)
	{
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action)
		{
			return;
		}

		const PlayActionCardModel::FKnobTarget Target = PlayActionCardModel::GetLaneHandleTarget(*Action, Handle, EntryIndex);
		if (!PlayActionCardPrivate::CanBindValue(Context, PlayActionCardPrivate::GetKnobBindingPath(Context, Target)))
		{
			return;
		}

		FSlateApplication::Get().PushMenu(AsShared(), FWidgetPath(), MakeBindingMenu(Target), FVector2f(ScreenPosition), FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
	}

	void SSubsonicPlayActionCard::OnLaneHandleDragEnded()
	{
		PendingDragEdit.Reset();
	}

	void SSubsonicPlayActionCard::OnLaneHandleDragged(EWaveformLaneHandle Handle, float Value, int32 EntryIndex)
	{
		using namespace PlayActionCardModel;

		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action)
		{
			return;
		}

		// A selector's lane draws its wave's level stacked on the shared one, so the shared level comes off what the drag
		// reports before it reaches the wave's own.
		const FKnobTarget Target = GetLaneHandleTarget(*Action, Handle, EntryIndex);
		const bool bEditsStackedLevel = Target.Knob == EKnob::Volume && Target.EntryIndex != INDEX_NONE;
		const float LevelOffsetDecibels = bEditsStackedLevel ? ReadKnobValue(Action->Sounds, FKnobTarget{ .Knob = EKnob::Volume, .EntryIndex = INDEX_NONE }) : 0.0f;

		// A level typed in above the knob's range drags down from where it was at the press rather than jump to the range's
		// top; the first change of a drag reads it before writing.
		const float ValueAtPress = PendingDragEdit.IsValid() ? PendingDragStartValue : ReadKnobValue(Action->Sounds, Target);
		ApplyDragValue(Target, GetKnobSpec(Target.Knob, GetKnobTimeLimit(*Action, EntryIndex)), LaneHandleValueToKnobValue(Handle, Value, LevelOffsetDecibels, ValueAtPress));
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

		// Any other Single Sound shows no sound on its card, so the summary has none to show either.
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(InArgs._Context);
		if (!Action || !HasCard(*Action))
		{
			return;
		}

		const TArray<const USoundWave*> Waves = GetCardWaves(*Action);
		if (Waves.IsEmpty())
		{
			ChildSlot
			[
				MakeHint(Action->Sounds.IsMode<FSoundContainerMode_Selector>() ? LOCTEXT("NoWavesHint", "No waves") : LOCTEXT("NoSoundHint", "No sound"))
			];
			return;
		}

		// The entry the first wave belongs to, whose own values its lane draws; Sound mode's one wave is the first entry.
		const USoundWave* FirstWave = Waves[0];
		int32 FirstEntryIndex = 0;
		if (Action->Sounds.IsMode<FSoundContainerMode_Selector>())
		{
			for (int32 Index = 0; Index < Action->Sounds.SoundData.Num(); ++Index)
			{
				if (GetEntryWave(*Action, Index) == FirstWave)
				{
					FirstEntryIndex = Index;
					break;
				}
			}
		}

		TSharedRef<SHorizontalBox> Summary = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(SummaryLaneWidth)
				.HeightOverride(SummaryLaneHeight)
				[
					MakeLane(*FirstWave, SummaryLaneHeight, false, MakeLaneEnvelopeAttribute(InArgs._Context, FirstEntryIndex))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.Text(MakeWaveNameText(FirstWave))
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
