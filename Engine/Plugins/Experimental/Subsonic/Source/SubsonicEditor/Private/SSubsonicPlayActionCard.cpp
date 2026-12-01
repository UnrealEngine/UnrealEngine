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
#include "Dialog/SMessageDialog.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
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
#include "Styling/StyleColors.h"
#include "Styling/WidgetStyle.h"
#include "SubsonicBindingMenu.h"
#include "SubsonicBindingUtils.h"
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
#include "Widgets/SAudioToolkitRangeKnobWidget.h"
#include "Widgets/SAudioToolkitValueTextWidget.h"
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
			FGetWaveformLaneHandleLabel GetHandleBindBlockedReason;
			FSimpleDelegate OnHandleDragEnded;
			FOnWaveformLaneHandleDragged OnHandleDragged;
		};

		// The body's full lane shows its axis labels, envelope outline and boxes; the collapsed summary's and the rows'
		// mini lanes are too small for any of them. SWaveformLane checks its style, so a missing style set draws nothing. A
		// lane draws in the binding color while IsWaveBound says a binding supplies its wave.
		TSharedRef<SWidget> MakeLane(const USoundWave& Wave, float Height, bool bIsFullLane, const TAttribute<FWaveformLaneEnvelope>& Envelope, const FLaneHandleEditing& HandleEditing = FLaneHandleEditing(), const TAttribute<bool>& IsWaveBound = false, const bool bShowEnvelope = true)
		{
			const ISlateStyle* Style = GetSubsonicStyle();
			if (!Style)
			{
				return SNullWidget::NullWidget;
			}

			FSoundWaveLaneDataCache* Cache = FSoundWaveLaneDataCache::Get();
			return SNew(SWaveformLane)
				.bShowAxisLabels(bIsFullLane)
				.bShowEnvelope(bIsFullLane && bShowEnvelope)
				.CanBindHandle(HandleEditing.CanBindHandle)
				.Data(Cache ? Cache->GetOrBuild(Wave) : nullptr)
				.Envelope(Envelope)
				.GetHandleLabel(HandleEditing.GetHandleLabel)
				.IsHandleBound(HandleEditing.IsHandleBound)
				.IsHandleEditable(HandleEditing.IsHandleEditable)
				.IsWaveBound(IsWaveBound)
				.LaneHeight(Height)
				.OnHandleBindRequested(HandleEditing.OnHandleBindRequested)
				.GetHandleBindBlockedReason(HandleEditing.GetHandleBindBlockedReason)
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

		// Whether a binding supplies the wave of the entry at EntryIndex, on the wave or anything that holds it, re-read each
		// frame, so the lane draws in the binding color while one does.
		TAttribute<bool> MakeWaveBoundAttribute(const FActionEventViewContext& Context, int32 EntryIndex)
		{
			return TAttribute<bool>::CreateLambda([Context, EntryIndex]()
			{
				const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
				return Action && !PlayActionCardModel::FindBoundParameter(*Action, SoundContainer::MakeWavePropertyPath(Action->Consumer.ContainerPath, EntryIndex)).IsNone();
			});
		}

		// Where a Loop toggle sits: in a full lane's top right corner, for Sound mode's one wave, or at the top right of a
		// selector's shared knobs, as every wave of a selector shares the container's playback mode.
		enum class ELoopTogglePlace : uint8
		{
			Lane,
			SharedKnobs
		};

		// The Loop toggle at Place, filled while the action loops and struck through while it plays once, which sets its
		// playback mode in place of the Inspector's row. Collapsed for an action without one, and where its mode puts the
		// toggle elsewhere: in a lane of a selector, and over Sound mode's knobs.
		TSharedRef<SWidget> MakeLoopToggle(const FActionEventViewContext& Context, const ELoopTogglePlace Place)
		{
			auto GetPlaybackMode = [Context]()
			{
				const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
				return Action ? PlayActionCardModel::GetPlaybackMode(*Action) : TOptional<ESubsonicPlaybackMode>();
			};
			auto IsPlacedHere = [Context, Place]()
			{
				const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
				const bool bIsSelector = Action && Action->Sounds.IsMode<FSoundContainerMode_Selector>();
				return bIsSelector == (Place == ELoopTogglePlace::SharedKnobs);
			};

			return SNew(SCheckBox)
				.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox"))
				.Padding(FMargin(3.0f))
				// A click leaves the keyboard focus where it was, so the space bar still auditions.
				.IsFocusable(false)
				// If a binding drives the whole container, then the toggle is disabled, since the binding supplies the playback mode.
				.IsEnabled_Lambda([Context]()
				{
					const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
					return !Context.bIsReadOnly && Action && !PlayActionCardModel::IsContainerBound(*Action);
				})
				.ToolTipText_Lambda([GetPlaybackMode]()
				{
					return GetPlaybackMode() == ESubsonicPlaybackMode::Loop
						? LOCTEXT("LoopOnTooltip", "Loop: plays until stopped. Click to play once.")
						: LOCTEXT("LoopOffTooltip", "One Shot: plays once. Click to loop.");
				})
				.Visibility_Lambda([GetPlaybackMode, IsPlacedHere]()
				{
					return GetPlaybackMode().IsSet() && IsPlacedHere() ? EVisibility::Visible : EVisibility::Collapsed;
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
		// Shows Reason on the dragged operation's tooltip with the error icon, as the editor's other drop targets do when they
		// refuse a drop, or restores the operation's own tooltip while Reason is empty.
		void SetDropRefusalTooltip(const FDragDropEvent& DragDropEvent, const FText& Reason)
		{
			const TSharedPtr<FDecoratedDragDropOp> Operation = DragDropEvent.GetOperationAs<FDecoratedDragDropOp>();
			if (!Operation.IsValid())
			{
				return;
			}

			if (Reason.IsEmpty())
			{
				Operation->ResetToDefaultToolTip();
			}
			else
			{
				Operation->SetToolTip(Reason, FAppStyle::GetBrush(TEXT("Graph.ConnectorFeedback.Error")));
			}
		}

		class SSelectorRowDropTarget : public SCompoundWidget
		{
		public:
			SLATE_BEGIN_ARGS(SSelectorRowDropTarget) { }
				SLATE_ARGUMENT(TFunction<bool(const FDragDropEvent&)>, CanAcceptDrop)
				SLATE_ARGUMENT(TFunction<bool(const FDragDropEvent&)>, OnDropped)
				// Why the row refuses a drag it can't take, shown on the drag, or empty to let the drag pass to the card.
				SLATE_ARGUMENT(TFunction<FText(const FDragDropEvent&)>, GetRefusal)
				SLATE_ARGUMENT(TFunction<void()>, OnRefused)
				SLATE_ARGUMENT(TSharedPtr<int32>, AcceptingRows)
				SLATE_ARGUMENT(const FSlateBrush*, DragOverBrush)
				SLATE_DEFAULT_SLOT(FArguments, Content)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs)
			{
				CanAcceptDrop = InArgs._CanAcceptDrop;
				OnDropped = InArgs._OnDropped;
				GetRefusal = InArgs._GetRefusal;
				OnRefused = InArgs._OnRefused;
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
				const bool bAccepts = CanAcceptDrop && CanAcceptDrop(DragDropEvent);
				Refusal = bAccepts || !GetRefusal ? FText::GetEmpty() : GetRefusal(DragDropEvent);
				SetTakingDrag(bAccepts, !Refusal.IsEmpty());
			}

			virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override
			{
				if (bIsRefusingDrop)
				{
					SetDropRefusalTooltip(DragDropEvent, FText::GetEmpty());
				}
				SetTakingDrag(false, false);
			}

			virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
			{
				// Shown on each move, since leaving a row hands the drag's tooltip back to the card.
				if (bIsRefusingDrop)
				{
					SetDropRefusalTooltip(DragDropEvent, Refusal);
				}
				return bIsAcceptingDrop || bIsRefusingDrop ? FReply::Handled() : FReply::Unhandled();
			}

			virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
			{
				const bool bWasAccepting = bIsAcceptingDrop;
				const bool bWasRefusing = bIsRefusingDrop;
				SetTakingDrag(false, false);

				// A refused drop is taken all the same, so the card, which would add the wave, never sees it.
				if (bWasRefusing)
				{
					SetDropRefusalTooltip(DragDropEvent, FText::GetEmpty());
					if (OnRefused)
					{
						OnRefused();
					}
					return FReply::Handled();
				}
				return bWasAccepting && OnDropped && OnDropped(DragDropEvent) ? FReply::Handled() : FReply::Unhandled();
			}

		private:
			// A row that takes the drag, accepting it or refusing it, counts among AcceptingRows, so the card's outline gives way.
			void SetTakingDrag(const bool bAccepting, const bool bRefusing)
			{
				const bool bWasTaking = bIsAcceptingDrop || bIsRefusingDrop;
				const bool bIsTaking = bAccepting || bRefusing;
				if (bIsTaking != bWasTaking && AcceptingRows.IsValid())
				{
					*AcceptingRows += bIsTaking ? 1 : -1;
				}
				bIsAcceptingDrop = bAccepting;
				bIsRefusingDrop = bRefusing;
			}

			TFunction<bool(const FDragDropEvent&)> CanAcceptDrop;
			TFunction<bool(const FDragDropEvent&)> OnDropped;
			TFunction<FText(const FDragDropEvent&)> GetRefusal;
			TFunction<void()> OnRefused;
			TSharedPtr<int32> AcceptingRows;
			FText Refusal;
			bool bIsAcceptingDrop = false;
			bool bIsRefusingDrop = false;
		};

		// The button in a full lane's top right, before Sound mode's Loop toggle, that shows Wave in the Content Browser. It
		// finds the wave by its path, so it still finds it once the wave is unloaded. Disabled with no wave, as a binding whose
		// default leaves it empty.
		TSharedRef<SWidget> MakeBrowseToWaveButton(const USoundWave* Wave)
		{
			const FSoftObjectPath WavePath(Wave);
			return SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(FMargin(3.0f))
				.IsFocusable(false)
				.IsEnabled(Wave != nullptr)
				.ToolTipText(Wave ? LOCTEXT("BrowseToWaveTooltip", "Browse to the wave in the Content Browser.") : LOCTEXT("NoWaveToBrowseToTooltip", "There is no wave to browse to."))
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
		// such as ".SoundWave" or ".EntryData.Volume". False for any other path.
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

		// False on a read-only row, while a binding drives the knob's value, and while a binding of its own supplies the wave
		// of its entry, which holds the entry's values at their defaults.
		bool CanEditKnob(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action && !Context.bIsReadOnly && PlayActionCardModel::IsKnobApplied(*Action, Target.Knob) && !PlayActionCardModel::IsKnobBound(*Action, Target)
				&& !PlayActionCardModel::IsKnobHeldAtDefault(*Action, Target);
		}

		// Whether the action loops and so leaves out the value at BindingPath, an entry's stop or decay, which then takes no
		// binding (see SoundContainer::IsBindingLeftOutByLoop).
		bool IsLeftOutByLoop(const FActionEventViewContext& Context, FName BindingPath)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action && SoundContainer::IsBindingLeftOutByLoop(Action->Sounds, Action->Consumer.ContainerPath, BindingPath);
		}

		// False on a read-only row, while a binding on what holds the value at BindingPath, such as its entry or the whole
		// container, drives it, as the Inspector offers no binding under a bound one, and for a value a loop leaves out. A
		// binding of the value's own can still be changed or removed.
		bool CanBindValue(const FActionEventViewContext& Context, FName BindingPath)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			if (!Action || Context.bIsReadOnly)
			{
				return false;
			}

			// If the container loops, then an entry's stop and decay take no binding, since a loop never reaches its window's end.
			if (IsLeftOutByLoop(Context, BindingPath))
			{
				return false;
			}

			// If a binding of the value's own drives it, then it can be changed or removed. If a binding drives the whole
			// container, then nothing inside it takes a binding of its own, since the container's binding supplies all of it.
			FName BoundPath;
			if (!PlayActionCardModel::FindBoundParameter(*Action, BindingPath, &BoundPath).IsNone())
			{
				return BoundPath == BindingPath
					|| (BoundPath == Action->Consumer.ContainerPath && SoundContainer::CanBindInContainer(Action->Action, BoundPath, BindingPath));
			}

			// If a binding of its own supplies the wave of the entry the value belongs to, then the value takes no binding, since
			// it stays at its default while the wave can be any wave.
			int32 EntryIndex = INDEX_NONE;
			FString Rest;
			return !ParseEntryBindingPath(Action->Consumer.ContainerPath, BindingPath, EntryIndex, Rest)
				|| !Rest.StartsWith(FString(TEXT(".")) + GET_MEMBER_NAME_STRING_CHECKED(FSoundContainerEntry, EntryData), ESearchCase::CaseSensitive)
				|| Action->Action.GetBoundParameterForProperty(SoundContainer::MakeWavePropertyPath(Action->Consumer.ContainerPath, EntryIndex)).IsNone();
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
					return FText::Format(LOCTEXT("BoundToEventParameter", "Bound to the Event parameter '{0}', whose default the knob shows."), FText::FromName(ParameterName));

				case BindingMenu::EParameterLevel::Collection:
					return FText::Format(LOCTEXT("BoundToCollectionParameter", "Bound to the Collection parameter '{0}', whose default the knob shows."), FText::FromName(ParameterName));

				default:
					return FText::Format(LOCTEXT("BoundToMissingParameter", "Bound to '{0}', which neither the Event nor the Collection defines."), FText::FromName(ParameterName));
			}
		}

		// Names the parameter a binding on a lane's wave, or on the whole container, reads, and the level it reads it from, as
		// MakeBoundParameterText does for a knob.
		FText MakeBoundSoundText(const FActionEventViewContext& Context, FName ParameterName, const FProperty* TargetProperty, bool bIsContainer)
		{
			const USubsonicEventCollection* Collection = Context.Collection.Get();
			const BindingMenu::EParameterLevel Level = Collection
				? BindingMenu::FindParameterLevel(Collection->GetDefinition(), Context.ActionHandle.Event.EventName, ParameterName, TargetProperty)
				: BindingMenu::EParameterLevel::None;

			switch (Level)
			{
				case BindingMenu::EParameterLevel::Event:
					return bIsContainer
						? FText::Format(LOCTEXT("SoundsBoundToEventParameter", "Bound to the Event parameter '{0}', whose default the card shows."), FText::FromName(ParameterName))
						: FText::Format(LOCTEXT("WaveBoundToEventParameter", "Bound to the Event parameter '{0}', whose default the lane shows."), FText::FromName(ParameterName));

				case BindingMenu::EParameterLevel::Collection:
					return bIsContainer
						? FText::Format(LOCTEXT("SoundsBoundToCollectionParameter", "Bound to the Collection parameter '{0}', whose default the card shows."), FText::FromName(ParameterName))
						: FText::Format(LOCTEXT("WaveBoundToCollectionParameter", "Bound to the Collection parameter '{0}', whose default the lane shows."), FText::FromName(ParameterName));

				default:
					return FText::Format(LOCTEXT("SoundBoundToMissingParameter", "Bound to '{0}', which neither the Event nor the Collection defines."), FText::FromName(ParameterName));
			}
		}

		// The property a binding on BindingPath sets, whose type the parameters a menu offers must fit.
		const FProperty* FindBindingTargetProperty(const FActionEventViewContext& Context, FName BindingPath)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action && !BindingPath.IsNone()
				? Core::BindingUtils::ResolvePropertyByPath(&Action->Action, &Action->ActionStruct, BindingPath).Property
				: nullptr;
		}

		// Whether a parameter the action's event can read could drive TargetProperty: one of the Event's own or the
		// Collection's, as the binding menu would offer it (see BindingMenu::HasCompatibleParameter).
		bool HasBindableParameter(const FActionEventViewContext& Context, const FProperty* TargetProperty)
		{
			const USubsonicEventCollection* Collection = Context.Collection.Get();
			return Collection && TargetProperty && BindingMenu::HasCompatibleParameter(Collection->GetDefinition(), Context.ActionHandle.Event.EventName, *TargetProperty);
		}

		// The parameter type that can drive TargetProperty, named as the Variables tab names it: Float, Sound Wave, and so on.
		FText GetParameterTypeText(const FProperty& TargetProperty)
		{
			if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(&TargetProperty); ObjectProperty && ObjectProperty->PropertyClass)
			{
				return ObjectProperty->PropertyClass->GetDisplayNameText();
			}
			if (const FStructProperty* StructProperty = CastField<FStructProperty>(&TargetProperty); StructProperty && StructProperty->Struct)
			{
				return StructProperty->Struct->GetDisplayNameText();
			}
			if (TargetProperty.IsA<FFloatProperty>() || TargetProperty.IsA<FDoubleProperty>())
			{
				return LOCTEXT("FloatParameterType", "Float");
			}
			if (TargetProperty.IsA<FIntProperty>())
			{
				return LOCTEXT("IntegerParameterType", "Integer");
			}
			if (TargetProperty.IsA<FBoolProperty>())
			{
				return LOCTEXT("BooleanParameterType", "Boolean");
			}
			return FText::FromString(TargetProperty.GetCPPType());
		}

		// Why a value with no binding of its own can't be bound: no Event or Collection parameter can drive it.
		FText MakeNoBindableParameterText(const FProperty* TargetProperty)
		{
			return TargetProperty
				? FText::Format(LOCTEXT("NoBindableParameterTooltip", "No Event or Collection parameter can drive this. Add a {0} parameter in the Variables tab to bind it."), GetParameterTypeText(*TargetProperty))
				: LOCTEXT("NoBindableParameterUntypedTooltip", "No Event or Collection parameter can drive this.");
		}

		// Whether the bind button for the value at BindingPath, which TargetProperty holds, takes a press: where the value
		// can take a binding (see CanBindValue), and while it has one of its own or a parameter could drive it.
		bool CanOpenBindingMenu(const FActionEventViewContext& Context, const FName BindingPath, const FProperty* TargetProperty)
		{
			return CanBindValue(Context, BindingPath) && (!GetBoundParameter(Context, BindingPath).IsNone() || HasBindableParameter(Context, TargetProperty));
		}

		// The path of the wave of the entry at EntryIndex, and of the whole container. None for an action with no card.
		FName GetWaveBindingPath(const FActionEventViewContext& Context, int32 EntryIndex)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action ? SoundContainer::MakeWavePropertyPath(Action->Consumer.ContainerPath, EntryIndex) : NAME_None;
		}

		FName GetContainerBindingPath(const FActionEventViewContext& Context)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action ? Action->Consumer.ContainerPath : NAME_None;
		}

		// Whether a binding drives the whole container of the context's action.
		bool IsContainerBound(const FActionEventViewContext& Context)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action && PlayActionCardModel::IsContainerBound(*Action);
		}

		// The parameter a binding supplies the wave of the entry at EntryIndex from, on the wave or anything that holds it, or
		// None.
		FName FindWaveParameter(const FActionEventViewContext& Context, int32 EntryIndex)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action ? PlayActionCardModel::FindBoundParameter(*Action, SoundContainer::MakeWavePropertyPath(Action->Consumer.ContainerPath, EntryIndex)) : NAME_None;
		}

		// A hash of the bindings that decide what the card builds: on the container and on its entries and their waves, but
		// not on the playback values inside them, whose knobs follow their bindings as they draw.
		uint32 HashStructuralBindings(const PlayActionCardModel::FCardAction& Action)
		{
			static const FString ContainerDataSegment = FString(TEXT(".")) + GET_MEMBER_NAME_STRING_CHECKED(FSoundContainer, ContainerData);
			static const FString EntryDataSegment = FString(TEXT("].")) + GET_MEMBER_NAME_STRING_CHECKED(FSoundContainerEntry, EntryData);
			const FString ContainerPath = Action.Consumer.ContainerPath.ToString();
			uint32 Hash = 0;
			for (const TPair<FName, Core::FSubsonicEventActionBoundProperties>& Binding : Action.Action.GetBindings())
			{
				for (const FName& Path : Binding.Value.Properties)
				{
					const FString PathString = Path.ToString();
					const bool bIsInContainer = PathString.Equals(ContainerPath, ESearchCase::IgnoreCase) || PathString.StartsWith(ContainerPath + TEXT("."), ESearchCase::IgnoreCase);
					const bool bIsOnPlaybackValues = PathString.Contains(ContainerDataSegment, ESearchCase::IgnoreCase) || PathString.Contains(EntryDataSegment, ESearchCase::IgnoreCase);
					if (bIsInContainer && !bIsOnPlaybackValues)
					{
						// XOR, so the order the bindings are kept in does not matter.
						Hash ^= HashCombineFast(GetTypeHash(Path), GetTypeHash(Binding.Key));
					}
				}
			}
			return Hash;
		}

		// Whether the cursor is over Widget while it is hovered. A widget can stay marked hovered after a menu it opened takes
		// the mouse and closes, so the bind buttons that show on hover check where the cursor is too. The cursor is in desktop
		// space, as is only the tick space geometry: the paint space one is in its window's space, so it matches the cursor
		// only in a window whose origin is the desktop's.
		bool IsUnderCursor(const TSharedPtr<SWidget>& Widget)
		{
			return Widget.IsValid() && Widget->IsHovered() && Widget->GetTickSpaceGeometry().IsUnderLocation(FSlateApplication::Get().GetCursorPos());
		}

		// The binding blue, desaturated, as a lane draws a wave a binding supplies (see SWaveformLane's IsWaveBound).
		FLinearColor GetBoundWaveColor()
		{
			return GetLaneStyle().BoundColor.Desaturate(0.5f).CopyWithNewOpacity(1.0f);
		}

		// "Wave 2" for a binding on the wave of the entry at index 2, "Wave 2 Volume" for one on a value inside it, "Shared
		// Volume" for one on a shared value, and the path itself for anything else.
		FText MakeEntryBindingLabel(FName ContainerPath, FName Path)
		{
			const FString Prefix = FString::Printf(TEXT("%s.%s["), *ContainerPath.ToString(), *GET_MEMBER_NAME_CHECKED(FSoundContainer, SoundData).ToString());
			const FString SharedPrefix = FString::Printf(TEXT("%s.%s."), *ContainerPath.ToString(), *GET_MEMBER_NAME_CHECKED(FSoundContainer, ContainerData).ToString());
			const FString PathString = Path.ToString();
			if (PathString.StartsWith(SharedPrefix, ESearchCase::CaseSensitive))
			{
				return FText::Format(LOCTEXT("SharedValueBindingLabel", "Shared {0}"), FText::FromString(FName::NameToDisplayString(PathString.Mid(SharedPrefix.Len()), false)));
			}

			const int32 CloseIndex = PathString.StartsWith(Prefix, ESearchCase::CaseSensitive)
				? PathString.Find(TEXT("]"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Prefix.Len())
				: INDEX_NONE;
			if (CloseIndex == INDEX_NONE)
			{
				return FText::FromName(Path);
			}

			const FText Index = FText::FromString(PathString.Mid(Prefix.Len(), CloseIndex - Prefix.Len()));
			FString Field = PathString.Mid(CloseIndex + 1);
			int32 LastDot = INDEX_NONE;
			if (Field.FindLastChar(TEXT('.'), LastDot))
			{
				Field = Field.Mid(LastDot + 1);
			}

			if (Field.IsEmpty() || Field == GET_MEMBER_NAME_CHECKED(FSoundContainerEntry, SoundWave).ToString())
			{
				return FText::Format(LOCTEXT("EntryBindingLabel", "Wave {0}"), Index);
			}
			return FText::Format(LOCTEXT("EntryValueBindingLabel", "Wave {0} {1}"), Index, FText::FromString(FName::NameToDisplayString(Field, false)));
		}

		// Asks, with Bind and Cancel, whether binding the value at BindingPath may remove the bindings it replaces: those inside
		// the whole container, its shared values' included, which it then supplies, or those on its entry's values, for a wave,
		// which holds them at their defaults. True, asking nothing, while there are none. The dialog runs a nested loop that
		// ticks the editor, so the action is read before it opens and not after.
		bool ConfirmBindingReplacements(const FActionEventViewContext& Context, FName BindingPath)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			if (!Action)
			{
				return true;
			}

			const FName ContainerPath = Action->Consumer.ContainerPath;
			const bool bIsContainer = BindingPath == ContainerPath;
			int32 EntryIndex = INDEX_NONE;
			FString Rest;
			const bool bIsWave = !bIsContainer && ParseEntryBindingPath(ContainerPath, BindingPath, EntryIndex, Rest)
				&& BindingPath == SoundContainer::MakeWavePropertyPath(ContainerPath, EntryIndex);
			const TArray<FName> ReplacedPaths = bIsContainer ? SoundContainer::FindBindingsInContainer(Action->Action, ContainerPath)
				: bIsWave ? SoundContainer::FindEntryValueBindings(Action->Action, ContainerPath, EntryIndex)
				: TArray<FName>();
			if (ReplacedPaths.IsEmpty())
			{
				return true;
			}

			TArray<FText> Lines;
			for (const FName& Path : ReplacedPaths)
			{
				Lines.Add(FText::Format(LOCTEXT("EntryBindingLine", "{0}, bound to '{1}'"), MakeEntryBindingLabel(ContainerPath, Path), FText::FromName(Action->Action.GetBoundParameterForProperty(Path))));
			}

			const FText List = FText::Join(FText::FromString(TEXT("\n")), Lines);
			const TSharedRef<SMessageDialog> Dialog = SNew(SMessageDialog)
				.Title(bIsContainer ? LOCTEXT("ConfirmContainerBindingTitle", "Bind the Sounds") : LOCTEXT("ConfirmWaveBindingTitle", "Bind the Wave"))
				.Message(bIsContainer
					? FText::Format(LOCTEXT("ConfirmContainerBinding", "Binding the sounds removes the bindings inside them, since the parameter then supplies everything in them:\n\n{0}"), List)
					: FText::Format(LOCTEXT("ConfirmWaveBinding", "Binding the wave removes the bindings on its values, which stay at their defaults while a parameter supplies the wave:\n\n{0}"), List))
				.Buttons({
					SCustomDialog::FButton(LOCTEXT("ConfirmContainerBindingBind", "Bind")).SetPrimary(true),
					SCustomDialog::FButton(LOCTEXT("ConfirmContainerBindingCancel", "Cancel"))
				});

			// Bind is the first button. Closing the dialog, or an unattended run, which answers INDEX_NONE, cancels.
			return Dialog->ShowModal() == 0;
		}

		// Binds the value at BindingPath to ParameterName in one Structural edit, as SetWaveBinding and SetContainerBinding do.
		// In the same edit, a binding on the whole container removes the bindings inside it, and one on a wave holds its
		// entry's values at their defaults, with no bindings (see SoundContainer::ResetValuesOfBoundWaves).
		void SetPathBinding(const FActionEventViewContext& Context, FName BindingPath, FName ParameterName, const FText& Description)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			if (!Action || BindingPath.IsNone() || ParameterName.IsNone() || !CanBindValue(Context, BindingPath) || GetBoundParameter(Context, BindingPath) == ParameterName)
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

			// Structural, as the binding's default can change the waves the card is built over.
			FScopedActionEdit Edit(Context, Description, EActionEventViewMutation::Structural);
			if (const FMutableCardSounds MutableAction = FindMutableCardSounds(Edit, Context))
			{
				const FName ContainerPath = MutableAction.Consumer->ContainerPath;
				MutableAction.Action->AddPropertyBinding(ParameterName, BindingPath);
				SoundContainer::RemoveBindingsUnderBoundContainer(*MutableAction.Action, ContainerPath);
				SoundContainer::ResetValuesOfBoundWaves(*MutableAction.Action, *MutableAction.Sounds, ContainerPath);
				BindingMenu::SeedBoundValues(Collection->GetDefinition(), Context.ActionHandle.Event.EventName, *MutableAction.Action, *MutableAction.ActionStruct);

				// The default can give Sound mode another sound, whose parameters it then offers, as Set Sound finds. A MetaSound
				// reports its graph's inputs only once initialized, as the action's OnPostLoad notes.
				const FSoundContainer& Sounds = *MutableAction.Sounds;
				if (USoundWave* Sound = Sounds.IsMode<FSoundContainerMode_Sound>() && !Sounds.SoundData.IsEmpty() ? Sounds.SoundData[0].SoundWave.LoadSynchronous() : nullptr)
				{
					Sound->InitResources();
				}
				RemoveStaleParameters(MutableAction);
			}
		}

		// Removes the binding on BindingPath in one Structural edit, as RemoveWaveBinding and RemoveContainerBinding do.
		void RemovePathBinding(const FActionEventViewContext& Context, FName BindingPath, const FText& Description)
		{
			if (Context.bIsReadOnly || BindingPath.IsNone() || GetBoundParameter(Context, BindingPath).IsNone())
			{
				return;
			}

			if (Context.OnConfirmBindingEdit.IsBound() && !Context.OnConfirmBindingEdit.Execute())
			{
				return;
			}

			// Structural, as a lane the binding drew, such as an empty one that named it, goes with it.
			FScopedActionEdit Edit(Context, Description, EActionEventViewMutation::Structural);
			if (const FMutableCardSounds MutableAction = FindMutableCardSounds(Edit, Context))
			{
				MutableAction.Action->RemovePropertyBinding(BindingPath);
			}
		}

		// Binds the value at BindingPath to ParameterName in one Value edit, as a knob's value binds, once the context's
		// OnConfirmBindingEdit agrees. The value takes the parameter's, as an Inspector binding does (see
		// BindingMenu::SeedBoundValues). A read-only row, or a parameter the value is bound to already, writes nothing.
		void BindValue(const FActionEventViewContext& Context, FName BindingPath, FName ParameterName, const FText& Description)
		{
			if (BindingPath.IsNone() || ParameterName.IsNone() || !CanBindValue(Context, BindingPath) || GetBoundParameter(Context, BindingPath) == ParameterName)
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

			FScopedActionEdit Edit(Context, Description, EActionEventViewMutation::Value);
			if (const FMutableCardSounds MutableAction = FindMutableCardSounds(Edit, Context))
			{
				MutableAction.Action->AddPropertyBinding(ParameterName, BindingPath);
				BindingMenu::SeedBoundValues(Collection->GetDefinition(), Context.ActionHandle.Event.EventName, *MutableAction.Action, *MutableAction.ActionStruct);
			}
		}

		// Removes the binding on BindingPath in one Value edit, as a knob's value unbinds, once the context's
		// OnConfirmBindingEdit agrees. A value no binding of its own drives, or a read-only row, writes nothing.
		void UnbindValue(const FActionEventViewContext& Context, FName BindingPath, const FText& Description)
		{
			if (Context.bIsReadOnly || BindingPath.IsNone() || GetBoundParameter(Context, BindingPath).IsNone())
			{
				return;
			}

			// Asked before the edit opens, as a confirmation dialog runs a nested loop that ticks the editor.
			if (Context.OnConfirmBindingEdit.IsBound() && !Context.OnConfirmBindingEdit.Execute())
			{
				return;
			}

			FScopedActionEdit Edit(Context, Description, EActionEventViewMutation::Value);
			if (const FMutableCardSounds MutableAction = FindMutableCardSounds(Edit, Context))
			{
				MutableAction.Action->RemovePropertyBinding(BindingPath);
			}
		}

		// Whether the knob's randomizing takes an edit, turning it on or off or setting its offset from the readout or an Alt
		// drag: on an editable row, for a knob that can randomize and a value the action applies, while no binding drives the
		// whole container, which then supplies every value with its randomizing, nor the wave of the knob's entry, which holds
		// the entry's values at their defaults. A binding on the value itself leaves its randomizing to edit, as each play moves
		// the bound value by the offset.
		bool CanEditKnobRandomization(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target)
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action && !Context.bIsReadOnly && PlayActionCardModel::CanRandomizeKnob(Target) && PlayActionCardModel::IsKnobApplied(*Action, Target.Knob)
				&& !PlayActionCardModel::IsContainerBound(*Action) && !PlayActionCardModel::IsKnobHeldAtDefault(*Action, Target);
		}

		// The parameter menu for the value at BindingPath, as SSubsonicPlayActionCard::MakeBindingMenu builds a knob's.
		TSharedRef<SWidget> MakePathBindingMenu(const FActionEventViewContext& Context, FName BindingPath, TFunction<void(FName)> OnBind, TFunction<void()> OnUnbind)
		{
			const USubsonicEventCollection* Collection = Context.Collection.Get();
			BindingMenu::FMenuArgs Args;
			Args.Collection = Collection ? &Collection->GetDefinition() : nullptr;
			Args.EventName = Context.ActionHandle.Event.EventName;
			Args.TargetProperty = FindBindingTargetProperty(Context, BindingPath);
			Args.GetCurrentBinding = [Context, BindingPath]()
			{
				return GetBoundParameter(Context, BindingPath);
			};
			Args.OnBind = MoveTemp(OnBind);
			Args.OnUnbind = MoveTemp(OnUnbind);
			return BindingMenu::MakeMenu(Args);
		}

		// The chain-link button over a knob's top right, drawn as a lane box's, for the value at BindingPath, which
		// TargetProperty holds: shown while IsHoverSpaceHovered says the knob's column is hovered, while its menu is open, and
		// always while the value has a binding of its own, when it turns blue. Not shown where CanBindValue refuses, as an
		// inherited row shows only a binding and a knob a binding on its entry or container drives offers none, and disabled,
		// saying why, while no parameter could drive the value.
		TSharedRef<SWidget> MakeKnobBindButton(const FActionEventViewContext& Context, FName BindingPath, const FProperty* TargetProperty, TFunction<TSharedRef<SWidget>()> MakeMenu, TFunction<bool()> IsHoverSpaceHovered)
		{
			const TSharedRef<SComboButton> Button = SNew(SComboButton)
				.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
				// No padding or hover background of the button's own, which drew a ring around the fill below.
				.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder"))
				.HasDownArrow(false)
				.ContentPadding(FMargin(0.0f))
				.IsEnabled_Lambda([Context, BindingPath, TargetProperty]()
				{
					return CanOpenBindingMenu(Context, BindingPath, TargetProperty);
				})
				.ToolTipText_Lambda([Context, BindingPath, TargetProperty]()
				{
					const FName BoundParameter = GetBoundParameter(Context, BindingPath);
					if (!BoundParameter.IsNone())
					{
						return FText::Format(LOCTEXT("ChangeKnobBindingTooltip", "{0} Click to change or remove the binding."), MakeBoundParameterText(Context, BoundParameter, TargetProperty));
					}

					// If no parameter could drive the value, then the button says so, since that is why it takes no press.
					return HasBindableParameter(Context, TargetProperty)
						? LOCTEXT("BindKnobTooltip", "Bind this value to a parameter.")
						: MakeNoBindableParameterText(TargetProperty);
				})
				.OnGetMenuContent_Lambda([MakeMenu]()
				{
					return MakeMenu();
				})
				.ButtonContent()
				[
					SNew(SBorder)
					.BorderImage(&GetLaneStyle().BindButtonBrush)
					.BorderBackgroundColor_Lambda([Context, BindingPath]()
					{
						const FWaveformLaneStyle& LaneStyle = GetLaneStyle();
						return FSlateColor(GetBoundParameter(Context, BindingPath).IsNone() ? LaneStyle.BindButtonColor : LaneStyle.BoundColor);
					})
					.Padding(0.5f * (BindButtonSize - BindIconSize))
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Link"))
						.DesiredSizeOverride(FVector2D(BindIconSize, BindIconSize))
						.ColorAndOpacity_Lambda([Context, BindingPath]()
						{
							const FWaveformLaneStyle& LaneStyle = GetLaneStyle();
							return FSlateColor(GetBoundParameter(Context, BindingPath).IsNone() ? LaneStyle.BindIconColor : LaneStyle.BoundIconColor);
						})
					]
				];

			Button->SetVisibility(TAttribute<EVisibility>::CreateLambda([Context, BindingPath, IsHoverSpaceHovered, WeakButton = Button.ToWeakPtr()]()
			{
				// If the action loops, then an entry's stop and decay show no button at all, since the loop leaves the value out
				// and turning it on removed the value's binding (see SSubsonicPlayActionCard::SetPlaybackMode).
				if (IsLeftOutByLoop(Context, BindingPath))
				{
					return EVisibility::Collapsed;
				}

				if (!GetBoundParameter(Context, BindingPath).IsNone())
				{
					return EVisibility::Visible;
				}

				const TSharedPtr<SComboButton> PinnedButton = WeakButton.Pin();
				const bool bIsInUse = IsHoverSpaceHovered() || (PinnedButton.IsValid() && PinnedButton->IsOpen());
				return bIsInUse && CanBindValue(Context, BindingPath) ? EVisibility::Visible : EVisibility::Collapsed;
			}));

			return Button;
		}

		// A chain-link bind button for the value at the path GetPath returns, as a knob's, sized to sit beside a lane's
		// browse-to button and Loop toggle: BindButtonColor while the path has no binding of its own, and BoundColor while it
		// has. As a knob's, it shows while IsHoverSpaceHovered says its lane or row is hovered or its menu is open, and always
		// while the path has a binding of its own. Hidden, and disabled, where CanBindValue refuses, as under a binding on the
		// whole container. It never takes the keyboard focus, so the space bar still auditions after a click. Its background
		// is clear while unbound, as the lane's other buttons and the header's words have none.
		TSharedRef<SWidget> MakeBindButton(const FActionEventViewContext& Context, TFunction<FName()> GetPath, TFunction<TSharedRef<SWidget>()> MakeMenu, TFunction<FText()> GetToolTip, TFunction<bool()> IsHoverSpaceHovered)
		{
			constexpr float IconSize = 16.0f;
			const TSharedRef<SComboButton> Button = SNew(SComboButton)
				.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
				// No padding or hover background of the button's own, which drew a ring around the fill below.
				.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder"))
				.HasDownArrow(false)
				.ContentPadding(FMargin(0.0f))
				.IsFocusable(false)
				.IsEnabled_Lambda([Context, GetPath]()
				{
					const FName Path = GetPath();
					return CanOpenBindingMenu(Context, Path, FindBindingTargetProperty(Context, Path));
				})
				.ToolTipText_Lambda([Context, GetPath, GetToolTip]()
				{
					// If no parameter could drive the value, then the button says so, since that is why it takes no press.
					const FName Path = GetPath();
					const FProperty* TargetProperty = FindBindingTargetProperty(Context, Path);
					if (CanBindValue(Context, Path) && !CanOpenBindingMenu(Context, Path, TargetProperty))
					{
						return MakeNoBindableParameterText(TargetProperty);
					}
					return GetToolTip();
				})
				.OnGetMenuContent_Lambda([MakeMenu]()
				{
					return MakeMenu();
				})
				// Selects the action's row as the menu opens, as a press inside the card does, so the Inspector shows the action it
				// edits.
				.OnMenuOpenChanged_Lambda([Context](const bool bIsOpen)
				{
					if (bIsOpen)
					{
						Context.OnRequestSelectRow.ExecuteIfBound();
					}
				})
				.ButtonContent()
				[
					SNew(SBorder)
					.BorderImage(&GetLaneStyle().BindButtonBrush)
					.BorderBackgroundColor_Lambda([Context, GetPath]()
					{
						return FSlateColor(GetBoundParameter(Context, GetPath()).IsNone() ? FLinearColor::Transparent : GetLaneStyle().BoundColor);
					})
					.Padding(3.0f)
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Link"))
						.DesiredSizeOverride(FVector2D(IconSize, IconSize))
						.ColorAndOpacity_Lambda([Context, GetPath]()
						{
							return GetBoundParameter(Context, GetPath()).IsNone() ? FSlateColor::UseForeground() : FSlateColor(GetLaneStyle().BoundIconColor);
						})
					]
				];

			// Hidden rather than collapsed, so what sits beside it holds its place as it shows and hides.
			Button->SetVisibility(TAttribute<EVisibility>::CreateLambda([Context, GetPath, IsHoverSpaceHovered, WeakButton = Button.ToWeakPtr()]()
			{
				const FName Path = GetPath();
				if (!GetBoundParameter(Context, Path).IsNone())
				{
					return EVisibility::Visible;
				}

				const TSharedPtr<SComboButton> PinnedButton = WeakButton.Pin();
				const bool bIsInUse = (IsHoverSpaceHovered && IsHoverSpaceHovered()) || (PinnedButton.IsValid() && PinnedButton->IsOpen());
				return bIsInUse && CanBindValue(Context, Path) ? EVisibility::Visible : EVisibility::Hidden;
			}));
			return Button;
		}

		// The bind button of the wave of the entry at EntryIndex, before a lane's browse-to button and Sound mode's Loop
		// toggle. It shows while IsLaneHovered says anywhere on the lane is hovered, and always while the wave has a binding of
		// its own.
		TSharedRef<SWidget> MakeWaveBindButton(const FActionEventViewContext& Context, int32 EntryIndex, TFunction<bool()> IsLaneHovered)
		{
			return MakeBindButton(Context,
				[Context, EntryIndex]()
				{
					return GetWaveBindingPath(Context, EntryIndex);
				},
				[Context, EntryIndex]()
				{
					return MakePathBindingMenu(Context, GetWaveBindingPath(Context, EntryIndex),
						[Context, EntryIndex](FName ParameterName)
						{
							// Asked once the menu has closed, before the binding removes any binding on the entry's values.
							if (ConfirmBindingReplacements(Context, GetWaveBindingPath(Context, EntryIndex)))
							{
								SSubsonicPlayActionCard::SetWaveBinding(Context, EntryIndex, ParameterName);
							}
						},
						[Context, EntryIndex]()
						{
							SSubsonicPlayActionCard::RemoveWaveBinding(Context, EntryIndex);
						});
				},
				[Context, EntryIndex]()
				{
					const FName Path = GetWaveBindingPath(Context, EntryIndex);
					const FName BoundParameter = GetBoundParameter(Context, Path);
					if (!BoundParameter.IsNone())
					{
						return FText::Format(LOCTEXT("ChangeWaveBindingTooltip", "{0} Click to change or remove the binding."), MakeBoundSoundText(Context, BoundParameter, FindBindingTargetProperty(Context, Path), false));
					}

					return IsContainerBound(Context)
						? LOCTEXT("WaveBoundWithSoundsTooltip", "The sounds are bound to a parameter, which supplies this wave.")
						: LOCTEXT("BindWaveTooltip", "Bind the wave to a parameter.");
				},
				MoveTemp(IsLaneHovered));
		}

		// An entry with no wave, hinted as never picked, unless a binding supplies its wave, which its row's "(Bound to ...)"
		// names (see MakeBoundToSuffix).
		TSharedRef<SWidget> MakeEmptyEntryLabel(const FActionEventViewContext& Context, int32 EntryIndex)
		{
			return SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Visibility_Lambda([Context, EntryIndex]()
				{
					return FindWaveParameter(Context, EntryIndex).IsNone() ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.Text(LOCTEXT("EmptyWaveHint", "empty, so never picked"));
		}

		// "(Bound to <Parameter>)", ending a lane's header while a binding supplies the wave of the entry at EntryIndex, on
		// the wave or anything that holds it; collapsed otherwise.
		TSharedRef<SWidget> MakeBoundToSuffix(const FActionEventViewContext& Context, int32 EntryIndex)
		{
			return SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
				.ColorAndOpacity(FSlateColor(GetBoundWaveColor()))
				.Visibility_Lambda([Context, EntryIndex]()
				{
					return FindWaveParameter(Context, EntryIndex).IsNone() ? EVisibility::Collapsed : EVisibility::Visible;
				})
				.Text_Lambda([Context, EntryIndex]()
				{
					return FText::Format(LOCTEXT("BoundToSuffix", "(Bound to '{0}')"), FText::FromName(FindWaveParameter(Context, EntryIndex)));
				});
		}

		// Why a drag of sounds over the card, or over the selector row of the entry at EntryIndex (INDEX_NONE for the card),
		// can't set them: a binding supplies them. Empty for a drag that carries no sound, or one no binding refuses.
		FText FindBoundDropRefusal(const FActionEventViewContext& Context, const FDragDropEvent& DragDropEvent, int32 EntryIndex)
		{
			const bool bCarriesSound = Algo::AnyOf(GetDraggedAssets(DragDropEvent), [](const FAssetData& Asset)
			{
				return PlayActionCardModel::IsPlayableSoundAsset(Asset);
			});
			const TOptional<PlayActionCardModel::FCardAction> Action = bCarriesSound ? PlayActionCardModel::FindCardAction(Context) : TOptional<PlayActionCardModel::FCardAction>();
			if (!Action || Context.bIsReadOnly)
			{
				return FText::GetEmpty();
			}

			const FName ContainerParameter = GetBoundParameter(Context, Action->Consumer.ContainerPath);
			if (!ContainerParameter.IsNone())
			{
				return FText::Format(LOCTEXT("SoundsBoundDropRefusal", "The sounds are bound to '{0}', so they can't be set directly."), FText::FromName(ContainerParameter));
			}

			// A row sets its own wave; the card sets Sound mode's one wave, and adds to a selector.
			const int32 WaveIndex = EntryIndex != INDEX_NONE ? EntryIndex : (Action->Sounds.IsMode<FSoundContainerMode_Selector>() ? INDEX_NONE : 0);
			const FName WaveParameter = WaveIndex == INDEX_NONE ? NAME_None : FindWaveParameter(Context, WaveIndex);
			return WaveParameter.IsNone()
				? FText::GetEmpty()
				: FText::Format(LOCTEXT("WaveBoundDropRefusal", "The wave is bound to '{0}', so it can't be set directly."), FText::FromName(WaveParameter));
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

		// The edited color while the knob's value is edited, InUneditedColor otherwise. While a binding drives the value, which
		// the knob then shows but takes no edit of, InBoundColor if set, else InUneditedColor, as the authored value is not
		// what plays. Re-reads the action each frame. ColorType is FLinearColor for the painted layers and FSlateColor for the
		// text.
		template <typename ColorType>
		TAttribute<ColorType> MakeKnobColorAttribute(const FActionEventViewContext& InContext, const PlayActionCardModel::FKnobTarget& InTarget, const ColorType& InUneditedColor, const TOptional<ColorType>& InBoundColor = TOptional<ColorType>())
		{
			return TAttribute<ColorType>::CreateLambda([InContext, InTarget, InUneditedColor, InBoundColor, EditedColor = ColorType(GetColor("SubsonicEditor.Color.Edited").GetSpecifiedColor())]() -> ColorType
			{
				const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(InContext);
				if (Action && PlayActionCardModel::IsKnobBound(*Action, InTarget))
				{
					return InBoundColor.Get(InUneditedColor);
				}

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
				// The card draws the value's readout itself, under the caption, with its bind button after it (see BuildKnob).
				.Behavior              =
				{
					.bShowLabel           = false,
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
		Context = InArgs._Context;

		// A reimport or edit of a wave a lane draws refreshes the view (see OnLaneDataInvalidated).
		if (FSoundWaveLaneDataCache* Cache = FSoundWaveLaneDataCache::Get())
		{
			Cache->OnInvalidated().AddSP(this, &SSubsonicPlayActionCard::OnLaneDataInvalidated);
		}

		BuildContent();
	}

	void SSubsonicPlayActionCard::BuildContent()
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		// What an earlier build left.
		SelectorRowAreas.Reset();
		ExpandedWaveIndex = INDEX_NONE;
		BuiltWavePaths.Reset();
		BuiltModeType = nullptr;
		BuiltBindingsHash = 0;

		// The view shows no body for any other action, so the card would never show.
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action || !HasCard(*Action))
		{
			ChildSlot
			[
				SNullWidget::NullWidget
			];
			return;
		}

		// What Tick compares the action against, to rebuild once a binding gives the entries other waves.
		BuiltModeType = Action->Sounds.Mode.GetScriptStruct();
		for (const FSoundContainerEntry& Entry : Action->Sounds.SoundData)
		{
			BuiltWavePaths.Add(Entry.SoundWave.ToSoftObjectPath());
		}
		BuiltBindingsHash = HashStructuralBindings(*Action);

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
			// If a binding supplies the Sound and its default leaves it empty, then an empty lane names the parameter, as a bound
			// lane shows the binding's default wave.
			if (PlayActionCardModel::IsSoundBound(*Action))
			{
				SoundBox->AddSlot()
				.AutoHeight()
				[
					BuildBoundEmptyLane(0)
				];
			}
			else
			{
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
				SNew(SVerticalBox)
				// A selector's Loop toggle, at the shared knobs' top right, as every wave shares the playback mode. Collapsed in
				// Sound mode, whose lane holds it.
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Right)
				.Padding(0.0f, 0.0f, 0.0f, 4.0f)
				[
					MakeLoopToggle(Context, ELoopTogglePlace::SharedKnobs)
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					BuildKnobBank(bIsSelector ? EKnobBank::Shared : EKnobBank::Sound)
				]
			]
		];
	}

	void SSubsonicPlayActionCard::AddWaves(const FActionEventViewContext& Context, TConstArrayView<USoundWave*> Waves)
	{
		using namespace PlayActionCardModel;

		// A selector made from a bound Sound would keep the binding on its first entry, where the card no longer shows it.
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action || PlayActionCardModel::IsContainerBound(*Action) || (!Action->Sounds.IsMode<FSoundContainerMode_Selector>() && IsSoundBound(*Action)))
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

				// An empty entry's values stay where they were on its knobs, which spanned the default limit with no wave.
				if (NextOpen < Entries.Num())
				{
					Entries[NextOpen].SoundWave = Wave;
					ScaleEntryTimeValues(MutableAction.AsCardAction(), *MutableAction.Sounds, NextOpen, GetWaveTimeLimit(nullptr), Wave->Duration);
					++NextOpen;
				}
				else
				{
					Entries.AddDefaulted_GetRef().SoundWave = Wave;
				}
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

		PlayActionCardPrivate::UnbindValue(Context, PlayActionCardPrivate::GetKnobBindingPath(Context, Target),
			FText::Format(LOCTEXT("UnbindKnobTransaction", "Unbind {0}"), GetKnobSpec(Target.Knob, 0.0f).Caption));
	}

	void SSubsonicPlayActionCard::RemoveWave(const FActionEventViewContext& Context, int32 Index)
	{
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action || !Action->Sounds.SoundData.IsValidIndex(Index) || PlayActionCardModel::IsContainerBound(*Action))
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

		PlayActionCardPrivate::BindValue(Context, PlayActionCardPrivate::GetKnobBindingPath(Context, Target), ParameterName,
			FText::Format(LOCTEXT("BindKnobTransaction", "Bind {0}"), GetKnobSpec(Target.Knob, 0.0f).Caption));
	}

	void SSubsonicPlayActionCard::SetKnobRandomOffset(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target, float Offset)
	{
		using namespace PlayActionCardModel;

		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		const float NewOffset = FMath::Max(0.0f, Offset);
		if (!Action || !IsKnobRandomized(Action->Sounds, Target) || !PlayActionCardPrivate::CanEditKnobRandomization(Context, Target)
			|| ReadKnobRandomOffset(Action->Sounds, Target) == NewOffset)
		{
			return;
		}

		FScopedActionEdit Edit(Context, FText::Format(LOCTEXT("SetKnobRandomOffsetTransaction", "Set {0} Random Offset"), GetKnobSpec(Target.Knob, 0.0f).Caption), EActionEventViewMutation::Value);
		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(Edit, Context))
		{
			WriteKnobRandomOffset(*MutableAction.Sounds, Target, NewOffset);
		}
	}

	void SSubsonicPlayActionCard::SetKnobRandomized(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target, bool bRandomize)
	{
		using namespace PlayActionCardModel;

		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action || !PlayActionCardPrivate::CanEditKnobRandomization(Context, Target) || IsKnobRandomized(Action->Sounds, Target) == bRandomize)
		{
			return;
		}

		const FText Caption = GetKnobSpec(Target.Knob, 0.0f).Caption;
		const FText Description = bRandomize
			? FText::Format(LOCTEXT("RandomizeKnobTransaction", "Randomize {0}"), Caption)
			: FText::Format(LOCTEXT("StopRandomizingKnobTransaction", "Stop Randomizing {0}"), Caption);
		FScopedActionEdit Edit(Context, Description, EActionEventViewMutation::Value);
		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(Edit, Context))
		{
			WriteKnobRandomized(*MutableAction.Sounds, Target, bRandomize);
		}
	}

	void SSubsonicPlayActionCard::ResetKnob(const FActionEventViewContext& Context, const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec)
	{
		using namespace PlayActionCardModel;

		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action)
		{
			return;
		}

		// If the value can randomize, then its randomizing goes back to its default too: off, with no offset, so the knob returns
		// to its value alone. A value the knob cannot edit, such as one a binding drives, keeps it.
		const float KnobValue = ClampKnobToWindow(Spec, GetEditableEntryTimes(*Action, Target.EntryIndex), ClampKnobValue(Spec, GetKnobDefaultValue(Target.Knob)));
		const bool bResetsValue = PlayActionCardPrivate::CanEditKnob(Context, Target) && ReadKnobValue(Action->Sounds, Target) != KnobValue;
		const bool bResetsRandomizing = PlayActionCardPrivate::CanEditKnobRandomization(Context, Target) && IsKnobRandomized(Action->Sounds, Target);
		if (!bResetsValue && !bResetsRandomizing)
		{
			return;
		}

		FScopedActionEdit Edit(Context, FText::Format(LOCTEXT("ResetKnobTransaction", "Reset {0}"), Spec.Caption), EActionEventViewMutation::Value);
		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(Edit, Context))
		{
			if (bResetsValue)
			{
				WriteKnobValue(*MutableAction.Sounds, Target, KnobValue);
			}
			if (bResetsRandomizing)
			{
				WriteKnobRandomized(*MutableAction.Sounds, Target, false);
			}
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
		if (!Action || PlayActionCardModel::IsContainerBound(*Action))
		{
			return;
		}

		const TArray<FSoundContainerEntry>& Entries = Action->Sounds.SoundData;
		const bool bIsHeld = Action->Sounds.IsMode<FSoundContainerMode_Sound>() && Entries.Num() <= 1 && PlayActionCardModel::LoadSound(*Action) == Sound;
		if (!CanPlaySound(Sound) || bIsHeld)
		{
			return;
		}

		FScopedActionEdit Edit(Context, LOCTEXT("SetSoundTransaction", "Set Sound"), EActionEventViewMutation::Structural);
		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(Edit, Context))
		{
			ApplySound(*MutableAction.Action, *MutableAction.ActionStruct, Sound);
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

			// The new wave keeps the window, fades and release where they were on the knobs, over the old wave or, for an entry
			// with none, the default limit.
			if (!OldWave || ResolveSoundKind(OldWave) == ESoundKind::Wave)
			{
				ScaleEntryTimeValues(MutableAction.AsCardAction(), *MutableAction.Sounds, Index, GetWaveTimeLimit(OldWave), Wave->Duration);
			}
		}
	}

	void SSubsonicPlayActionCard::SetWaveBinding(const FActionEventViewContext& Context, int32 EntryIndex, FName ParameterName)
	{
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (Action && Action->Sounds.SoundData.IsValidIndex(EntryIndex))
		{
			PlayActionCardPrivate::SetPathBinding(Context, PlayActionCardPrivate::GetWaveBindingPath(Context, EntryIndex), ParameterName, LOCTEXT("BindWaveTransaction", "Bind Wave"));
		}
	}

	void SSubsonicPlayActionCard::SetContainerBinding(const FActionEventViewContext& Context, FName ParameterName)
	{
		PlayActionCardPrivate::SetPathBinding(Context, PlayActionCardPrivate::GetContainerBindingPath(Context), ParameterName, LOCTEXT("BindSoundsTransaction", "Bind Sounds"));
	}

	void SSubsonicPlayActionCard::RemoveWaveBinding(const FActionEventViewContext& Context, int32 EntryIndex)
	{
		PlayActionCardPrivate::RemovePathBinding(Context, PlayActionCardPrivate::GetWaveBindingPath(Context, EntryIndex), LOCTEXT("UnbindWaveTransaction", "Unbind Wave"));
	}

	void SSubsonicPlayActionCard::RemoveContainerBinding(const FActionEventViewContext& Context)
	{
		PlayActionCardPrivate::RemovePathBinding(Context, PlayActionCardPrivate::GetContainerBindingPath(Context), LOCTEXT("UnbindSoundsTransaction", "Unbind Sounds"));
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::MakeContainerBindButton(const FActionEventViewContext& Context, TFunction<bool()> IsRowHovered)
	{
		using namespace PlayActionCardPrivate;

		return MakeBindButton(Context,
			[Context]()
			{
				return GetContainerBindingPath(Context);
			},
			[Context]()
			{
				return MakePathBindingMenu(Context, GetContainerBindingPath(Context),
					[Context](FName ParameterName)
					{
						// Asked once the menu has closed, before the binding removes any binding on the entries.
						if (PlayActionCardPrivate::ConfirmBindingReplacements(Context, GetContainerBindingPath(Context)))
						{
							SetContainerBinding(Context, ParameterName);
						}
					},
					[Context]()
					{
						RemoveContainerBinding(Context);
					});
			},
			[Context]()
			{
				const FName Path = GetContainerBindingPath(Context);
				const FName BoundParameter = GetBoundParameter(Context, Path);
				return BoundParameter.IsNone()
					? LOCTEXT("BindSoundsTooltip", "Bind the sounds to a parameter. The parameter then supplies everything in them, the values every wave plays with included, so nothing in them takes a binding of its own.")
					: FText::Format(LOCTEXT("ChangeSoundsBindingTooltip", "{0} Click to change or remove the binding."), MakeBoundSoundText(Context, BoundParameter, FindBindingTargetProperty(Context, Path), true));
			},
			MoveTemp(IsRowHovered));
	}

	void SSubsonicPlayActionCard::SetPlaybackMode(const FActionEventViewContext& Context, const ESubsonicPlaybackMode Mode)
	{
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		const TOptional<ESubsonicPlaybackMode> CurrentMode = Action ? PlayActionCardModel::GetPlaybackMode(*Action) : TOptional<ESubsonicPlaybackMode>();
		if (!CurrentMode.IsSet() || CurrentMode.GetValue() == Mode || PlayActionCardModel::IsContainerBound(*Action))
		{
			return;
		}

		// The knobs and lanes read which values a loop leaves out every frame, so nothing the card is built from changes. In
		// the same edit, a loop drops the bindings on the values it leaves out, as they no longer take one.
		FScopedActionEdit Edit(Context, LOCTEXT("SetPlaybackModeTransaction", "Set Playback Mode"), EActionEventViewMutation::Value);
		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(Edit, Context))
		{
			PlayActionCardModel::WritePlaybackMode(*MutableAction.Action, *MutableAction.ActionStruct, Mode);
			SoundContainer::RemoveBindingsLeftOutByLoop(*MutableAction.Action, *MutableAction.Sounds, MutableAction.Consumer->ContainerPath);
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
		if (!Action || Action->Sounds.Mode.GetScriptStruct() == &ModeType || bWouldHideBinding || PlayActionCardModel::IsContainerBound(*Action))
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

		// If a binding supplies the sounds the drop would set, then the card takes the drag only to say so on it.
		SoundDragRefusal = bIsAcceptingSoundDrag ? FText::GetEmpty() : PlayActionCardPrivate::FindBoundDropRefusal(Context, DragDropEvent, INDEX_NONE);
	}

	void SSubsonicPlayActionCard::OnDragLeave(const FDragDropEvent& DragDropEvent)
	{
		if (!SoundDragRefusal.IsEmpty())
		{
			PlayActionCardPrivate::SetDropRefusalTooltip(DragDropEvent, FText::GetEmpty());
			SoundDragRefusal = FText::GetEmpty();
		}
		bIsAcceptingSoundDrag = false;
	}

	FReply SSubsonicPlayActionCard::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
	{
		// Shown on each move, since leaving a selector row hands the drag's tooltip back to the card.
		if (!SoundDragRefusal.IsEmpty())
		{
			PlayActionCardPrivate::SetDropRefusalTooltip(DragDropEvent, SoundDragRefusal);
			return FReply::Handled();
		}
		return bIsAcceptingSoundDrag ? FReply::Handled() : FReply::Unhandled();
	}

	FReply SSubsonicPlayActionCard::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
	{
		bIsAcceptingSoundDrag = false;

		// A refused drop is taken all the same, so the row the card sits in does not take it either.
		if (!SoundDragRefusal.IsEmpty())
		{
			PlayActionCardPrivate::SetDropRefusalTooltip(DragDropEvent, FText::GetEmpty());
			SoundDragRefusal = FText::GetEmpty();
			return FReply::Handled();
		}
		return DropSounds(DragDropEvent, Context) ? FReply::Handled() : FReply::Unhandled();
	}

	void SSubsonicPlayActionCard::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
	{
		SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

		// If the entries name other waves, the mode changed, or the bindings that decide what the card builds did, since the
		// card was built over them, as when a binding's new default reaches the action through the collection's rebind,
		// then the card rebuilds itself in place, since its lanes draw the waves they were built with. The view's refresh
		// would rebuild the whole event tree, which flickers.
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action)
		{
			return;
		}

		// Built with no card, as for a sound no card shows, it builds once the action has one.
		if (!BuiltModeType)
		{
			if (PlayActionCardModel::HasCard(*Action) && !PendingDragEdit.IsValid())
			{
				BuildContent();
			}
			return;
		}

		const TArray<FSoundContainerEntry>& Entries = Action->Sounds.SoundData;
		bool bIsAsBuilt = Action->Sounds.Mode.GetScriptStruct() == BuiltModeType && Entries.Num() == BuiltWavePaths.Num()
			&& PlayActionCardPrivate::HashStructuralBindings(*Action) == BuiltBindingsHash;
		for (int32 Index = 0; bIsAsBuilt && Index < Entries.Num(); ++Index)
		{
			bIsAsBuilt = Entries[Index].SoundWave.ToSoftObjectPath() == BuiltWavePaths[Index];
		}

		// Not mid-drag, as the drag's edit holds the lanes and knobs it drags.
		if (!bIsAsBuilt && !PendingDragEdit.IsValid())
		{
			BuildContent();
		}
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
				const bool bCanAdd = bIsSelector ? !Context.bIsReadOnly && !IsContainerBound(Context) : CanEditSound(Context);
				return bCanAdd ? EVisibility::Visible : EVisibility::Collapsed;
			});
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::BuildBoundEmptyLane(int32 EntryIndex)
	{
		using namespace PlayActionCardPrivate;

		return SNew(SBorder)
			.BorderImage(GetBrush("SubsonicEventCollection.SlotCard"))
			.Padding(8.0f)
			[
				MakeBoundEmptyLane(EntryIndex, MinLaneHeight)
			];
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::MakeBoundEmptyLane(int32 EntryIndex, float Height)
	{
		using namespace PlayActionCardPrivate;

		// The box takes the mouse, so the whole lane, empty as it is, is its bind button's hover space.
		const FActionEventViewContext LaneContext = Context;
		const TSharedRef<SOverlay> Lane = SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(SBox)
				.Visibility(EVisibility::Visible)
				.HeightOverride(Height)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
					.ColorAndOpacity(FSlateColor(GetBoundWaveColor()))
					.Text_Lambda([LaneContext, EntryIndex]()
					{
						// As a lane's header reads for a bound wave: the default's name, None when it holds no wave, then the parameter.
						const FName Parameter = EntryIndex == INDEX_NONE
							? GetBoundParameter(LaneContext, GetContainerBindingPath(LaneContext))
							: FindWaveParameter(LaneContext, EntryIndex);
						const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(LaneContext);
						const bool bHasDefault = Action && Action->Sounds.SoundData.IsValidIndex(EntryIndex) && !Action->Sounds.SoundData[EntryIndex].SoundWave.IsNull();
						const FText DefaultName = bHasDefault
							? FText::FromString(Action->Sounds.SoundData[EntryIndex].SoundWave.GetAssetName())
							: LOCTEXT("EmptyWaveEntry", "None");
						return FText::Format(LOCTEXT("BoundEmptyLaneLabel", "{0} (Bound to '{1}')"), DefaultName, FText::FromName(Parameter));
					})
				]
			];

		// An entry's lane carries a full lane's buttons, though there is no wave to browse to.
		if (EntryIndex != INDEX_NONE)
		{
			Lane->AddSlot()
				.HAlign(HAlign_Right)
				.VAlign(VAlign_Top)
				.Padding(0.0f, 2.0f, 4.0f, 0.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.0f, 0.0f, 2.0f, 0.0f)
					[
						MakeWaveBindButton(LaneContext, EntryIndex, [WeakLane = Lane.ToWeakPtr()]()
						{
							return IsUnderCursor(WeakLane.Pin());
						})
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.0f, 0.0f, 2.0f, 0.0f)
					[
						MakeBrowseToWaveButton(nullptr)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						MakeLoopToggle(LaneContext, ELoopTogglePlace::Lane)
					]
				];
		}
		return Lane;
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

		// The knob's and its readout's: what the value does, and the binding that drives it, if any.
		const auto GetToolTipText = [this, Spec, Target, BindingPath]()
		{
			const TOptional<PlayActionCardModel::FCardAction> AppliedAction = PlayActionCardModel::FindCardAction(Context);
			if (AppliedAction && !IsKnobApplied(*AppliedAction, Target.Knob))
			{
				return FText::Format(LOCTEXT("KnobNotAppliedTooltip", "Not used while the Playback Mode is Loop.\n\n{0}"), Spec.Tooltip);
			}

			FText About = Context.bIsReadOnly ? LOCTEXT("KnobReadOnlyTooltip", "Inherited: edit this on the ancestor that authors this action.") : Spec.Tooltip;

			// If the value randomizes, then the tooltip says how far a play can move it.
			if (AppliedAction && IsKnobRandomized(AppliedAction->Sounds, Target))
			{
				About = FText::Format(LOCTEXT("KnobRandomizedTooltip", "{0}\n\nEach play moves it by a random amount within {1}. Alt+drag the knob sets the offset."),
					About, FormatKnobRandomOffset(Spec, ReadKnobRandomOffset(AppliedAction->Sounds, Target)));
			}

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
		};

		// The knob turns in arc positions (0 at the start of the arc, 1 at its end); the spec maps them to the value. A bound
		// knob shows the parameter's default, which the binding copies into the value, and names the parameter in its tooltip.
		// Its readout is the card's, under the caption (see ValueReadout).
		UE::Audio::WidgetToolkit::SAudioToolkitKnobWidget::FArguments KnobArgs;
		KnobArgs
			.Settings(MakeKnobSettings(Spec.Caption))
			.FillColor(MakeKnobColorAttribute(Context, Target, AccentColor, TOptional<FLinearColor>(GetBoundWaveColor())))
			.IndicatorColor(MakeKnobColorAttribute(Context, Target, AccentColor, TOptional<FLinearColor>(GetBoundWaveColor())))
			.TitleColor(MakeKnobColorAttribute(Context, Target, FSlateColor::UseSubduedForeground()))
			.Value_Lambda([this, Spec, Target]()
			{
				const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
				return Action ? KnobValueToArcPosition(Spec, ReadKnobValue(Action->Sounds, Target)) : 0.0f;
			})
			.OnValueChanged_Lambda([this, Spec, Target](float ArcPosition)
			{
				// If Alt is held as the drag of a knob whose value can randomize begins, then the drag sets the random offset
				// instead of the value until its release, with or without Alt. A bypassed filter has no span to set, as a play
				// leaves it bypassed.
				if (!PendingOffsetDrag.IsSet() && !PendingDragEdit.IsValid() && FSlateApplication::Get().GetModifierKeys().IsAltDown()
					&& PlayActionCardPrivate::CanEditKnobRandomization(Context, Target))
				{
					const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
					if (Action && !IsKnobBypassed(Spec, ReadKnobValue(Action->Sounds, Target)))
					{
						// The drag starts from the value's own arc position, where the knob anchors it, rather than from
						// ArcPosition, which already holds the first movement.
						PendingOffsetDrag = FPendingOffsetDrag
						{
							.UpperArcAtPress = KnobValueToArcPosition(Spec, ReadKnobValue(Action->Sounds, Target) + (IsKnobRandomized(Action->Sounds, Target) ? ReadKnobRandomOffset(Action->Sounds, Target) : 0.0f)),
							.DragArcAtPress = KnobValueToArcPosition(Spec, ReadKnobValue(Action->Sounds, Target))
						};
					}
				}

				if (PendingOffsetDrag.IsSet())
				{
					ApplyOffsetDrag(Target, Spec, ArcPosition);
					return;
				}

				// If a binding drives the value, then a drag without Alt moves nothing, since the knob takes edits only for its
				// randomizing.
				if (CanEditKnob(Context, Target))
				{
					OnKnobArcPositionChanged(Target, Spec, ArcPosition);
				}
			})
			.OnMouseCaptureEnd_Lambda([this]()
			{
				PendingDragEdit.Reset();
				PendingOffsetDrag.Reset();
			})
			.OnResetToDefault_Lambda([this, Spec, Target]()
			{
				ResetKnob(Context, Target, Spec);
			})
			.OnContextMenuOpening_Lambda([this, Spec, Target]()
			{
				FMenuBuilder MenuBuilder(true /*bInShouldCloseWindowAfterMenuSelection*/, nullptr);
				MenuBuilder.AddMenuEntry(
					LOCTEXT("ResetKnobToDefault", "Reset to Default"),
					CanRandomizeKnob(Target)
						? LOCTEXT("ResetRandomizableKnobToDefault_Tooltip", "Return this value to its default and stop randomizing it. Ctrl+click the knob does the same.")
						: LOCTEXT("ResetKnobToDefault_Tooltip", "Return this value to its default. Ctrl+click the knob does the same."),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateSPLambda(this, [this, Spec, Target]()
						{
							ResetKnob(Context, Target, Spec);
						}),
						FCanExecuteAction::CreateSPLambda(this, [this, Target]()
						{
							return CanEditKnob(Context, Target) || PlayActionCardPrivate::CanEditKnobRandomization(Context, Target);
						})));

				// A value can randomize: each play then moves it within the offset shown under the knob.
				if (CanRandomizeKnob(Target))
				{
					MenuBuilder.AddMenuEntry(
						LOCTEXT("RandomizeKnob", "Randomize"),
						LOCTEXT("RandomizeKnob_Tooltip", "Each play moves this value by a random amount within the offset under the knob, either way. Alt+drag the knob sets the offset."),
						FSlateIcon(),
						FUIAction(
							FExecuteAction::CreateSPLambda(this, [this, Target]()
							{
								const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
								SetKnobRandomized(Context, Target, !(Action && IsKnobRandomized(Action->Sounds, Target)));
							}),
							FCanExecuteAction::CreateSPLambda(this, [this, Target]()
							{
								return PlayActionCardPrivate::CanEditKnobRandomization(Context, Target);
							}),
							FGetActionCheckState::CreateSPLambda(this, [this, Target]()
							{
								const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
								return Action && IsKnobRandomized(Action->Sounds, Target) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
							})),
						NAME_None,
						EUserInterfaceActionType::ToggleButton);
				}

				return TSharedPtr<SWidget>(MenuBuilder.MakeWidget());
			});

		// A value that randomizes draws the span a play picks within as a band just outside the arc, in the default text color
		// its random offset's readout takes too.
		const TSharedRef<SWidget> Knob = SNew(UE::Audio::WidgetToolkit::SAudioToolkitRangeKnobWidget)
			.KnobArgs(KnobArgs)
			.RangeIndicator_Lambda([this, Spec, Target]() -> TOptional<FVector2f>
			{
				const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
				return Action && IsKnobRandomized(Action->Sounds, Target)
					? GetKnobRandomArcSpan(Spec, ReadKnobValue(Action->Sounds, Target), ReadKnobRandomOffset(Action->Sounds, Target))
					: TOptional<FVector2f>();
			})
			.RangeIndicatorColor(FStyleColors::Foreground.GetSpecifiedColor())
			// Enabled while its value or its randomizing takes edits, so a value a binding drives can still randomize, turned on
			// from the menu and its offset set by an Alt drag.
			.IsEnabled_Lambda([this, Target]()
			{
				return CanEditKnob(Context, Target) || CanEditKnobRandomization(Context, Target);
			})
			.ToolTipText_Lambda(GetToolTipText);

		// The value's readout under the caption, typed into as the knob's own was, a value past the knob's bounds clamping to
		// them. It takes no typing where the knob takes no edit of its value, as while a binding drives it.
		const TSharedRef<UE::Audio::WidgetToolkit::SAudioToolkitValueTextWidget> ValueReadout = SNew(UE::Audio::WidgetToolkit::SAudioToolkitValueTextWidget)
			.ValueText_Lambda([this, Spec, Target]()
			{
				const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
				return Action ? FormatKnobValue(Spec, ReadKnobValue(Action->Sounds, Target)) : FText::GetEmpty();
			})
			.OnValueTextCommitted_Lambda([this, Spec, Target](const FText& Text)
			{
				const TOptional<float> Value = ParseKnobValue(Spec, Text);
				if (Value.IsSet() && CanEditKnob(Context, Target))
				{
					SetKnobValue(Context, Target, Spec, ClampKnobToBounds(Spec, *Value));
				}
			})
			.IsEnabled_Lambda([this, Target]()
			{
				return CanEditKnob(Context, Target);
			})
			.ToolTipText_Lambda(GetToolTipText);
		ValueReadout->SetTextColor(MakeKnobColorAttribute(Context, Target, FSlateColor::UseForeground()));
		ValueReadout->SetTextFont(FCoreStyle::GetDefaultFontStyle("Mono", 7));
		ValueReadout->SetBackgroundColor(FLinearColor::Transparent);
		ValueReadout->SetPadding(FMargin(0.0f));

		// The value's bind button over the knob's top right (see MakeKnobBindButton), shown while the knob's column, the knob
		// and its readouts, is hovered.
		const TSharedRef<TWeakPtr<SWidget>> ColumnSpace = MakeShared<TWeakPtr<SWidget>>();
		const TSharedRef<SOverlay> KnobWithButton = SNew(SOverlay)
			+ SOverlay::Slot()
			[
				Knob
			]
			+ SOverlay::Slot()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Top)
			[
				MakeKnobBindButton(Context, BindingPath, GetKnobProperty(Target),
					[this, Target]()
					{
						return MakeBindingMenu(Target);
					},
					[ColumnSpace]()
					{
						const TSharedPtr<SWidget> Column = ColumnSpace->Pin();
						return Column.IsValid() && Column->IsHovered();
					})
			];

		const TSharedRef<SVerticalBox> Column = SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				KnobWithButton
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			[
				ValueReadout
			];

		if (CanRandomizeKnob(Target))
		{
			Column->AddSlot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			[
				BuildKnobRandomOffset(Target, Spec)
			];
		}

		// The column takes the mouse along its whole width, so it is hovered beside its readouts too.
		const TSharedRef<SBox> ColumnBox = SNew(SBox)
			.Visibility(EVisibility::Visible)
			[
				Column
			];
		*ColumnSpace = ColumnBox;
		return ColumnBox;
	}

	TSharedRef<SWidget> SSubsonicPlayActionCard::BuildKnobRandomOffset(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec)
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		// The offset types in as the knob's readout does, with the sign and the units optional, while the value's randomizing
		// takes an edit, a binding on the value included.
		const TSharedRef<UE::Audio::WidgetToolkit::SAudioToolkitValueTextWidget> Readout = SNew(UE::Audio::WidgetToolkit::SAudioToolkitValueTextWidget)
			.ValueText_Lambda([this, Spec, Target]()
			{
				const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
				return Action ? FormatKnobRandomOffset(Spec, ReadKnobRandomOffset(Action->Sounds, Target)) : FText::GetEmpty();
			})
			.OnValueTextCommitted_Lambda([this, Spec, Target](const FText& Text)
			{
				if (const TOptional<float> Offset = ParseKnobRandomOffset(Spec, Text))
				{
					SetKnobRandomOffset(Context, Target, ClampKnobRandomOffset(Spec, *Offset));
				}
			})
			.IsEnabled_Lambda([this, Target]()
			{
				return CanEditKnobRandomization(Context, Target);
			})
			.ToolTipText(LOCTEXT("KnobRandomOffsetTooltip", "How far each play can move the value either way. Alt+drag the knob sets it too."));
		Readout->SetTextColor(FSlateColor::UseForeground());
		Readout->SetTextFont(FCoreStyle::GetDefaultFontStyle("Mono", 7));
		Readout->SetBackgroundColor(FLinearColor::Transparent);
		Readout->SetPadding(FMargin(0.0f));

		// Under the value's readout while the value randomizes.
		Readout->SetVisibility(TAttribute<EVisibility>::CreateLambda([this, Target]()
		{
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			return Action && IsKnobRandomized(Action->Sounds, Target) ? EVisibility::Visible : EVisibility::Collapsed;
		}));
		return Readout;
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

			// The v1.9 mock's 58 px knob column, top-aligned, so a knob whose random offset shows under it grows its row without
			// stretching the row's other knobs.
			Grid->AddSlot(Cell.Column, Cell.Row)
			.Padding(2.0f)
			.VAlign(VAlign_Top)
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
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(6.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Text(FormatWaveInfo(Wave))
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					.Padding(6.0f, 0.0f, 0.0f, 0.0f)
					[
						// Sound mode's one wave is the first entry.
						MakeBoundToSuffix(Context, 0)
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

		// The rows that take a drag now, replacing their wave or refusing it while a binding supplies it, while the selector's
		// outline, which adds waves, gives way to them.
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
				.GetRefusal([this, Index](const FDragDropEvent& DragDropEvent)
				{
					return FindBoundDropRefusal(Context, DragDropEvent, Index);
				})
				.OnRefused([this]()
				{
					bIsAcceptingSoundDrag = false;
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

		// If a binding drives the whole container and its default holds no entry, then one empty lane names the parameter,
		// since there is no row to show it on.
		if (Entries.IsEmpty() && PlayActionCardModel::IsContainerBound(Action))
		{
			Rows->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 3.0f)
			[
				BuildBoundEmptyLane(INDEX_NONE)
			];
		}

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

		// A row whose wave a binding supplies opens even when no lane can draw the binding's default, empty or of another kind:
		// to a lane with the lane's buttons that names it.
		const bool bCanOpen = bHasLane || !FindWaveParameter(Context, Index).IsNone();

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
				.Visibility(bCanOpen ? EVisibility::Visible : EVisibility::Hidden)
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
					MakeLane(*Wave, SelectorRowLaneHeight, false, MakeLaneEnvelopeAttribute(Context, Index), FLaneHandleEditing(), MakeWaveBoundAttribute(Context, Index))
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
				Wave ? MakeHint(LOCTEXT("UnplayableWaveHint", "not a plain SoundWave, so never picked")) : MakeEmptyEntryLabel(Context, Index)
			];
		}

		Header->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(6.0f, 0.0f, 0.0f, 0.0f)
		[
			MakeBoundToSuffix(Context, Index)
		];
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
			.IsEnabled_Lambda([this]()
			{
				return !PlayActionCardPrivate::IsContainerBound(Context);
			})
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
				.Cursor(bCanOpen ? EMouseCursor::Hand : EMouseCursor::Default)
				.IsFocusable(false)
				.OnClicked_Lambda([this, Index, bCanOpen]()
				{
					if (bCanOpen)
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

		if (bCanOpen)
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
				// If a binding drives the whole container, then a row takes no removal, since the binding supplies the waves.
				if (Context.bIsReadOnly || PlayActionCardPrivate::IsContainerBound(Context) || !PressedRow.IsValid())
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
		if (!RowArea || !RowArea->Area.IsValid() || RowArea->bIsFilled)
		{
			return;
		}

		// A row whose wave a binding supplies opens to a lane without a waveform when no lane can draw the binding's default.
		const USoundWave* Wave = RowArea->Wave.Get();
		const bool bHasLane = Wave && PlayActionCardModel::ResolveSoundKind(Wave) == PlayActionCardModel::ESoundKind::Wave;
		if (!bHasLane && PlayActionCardPrivate::FindWaveParameter(Context, Index).IsNone())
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
				bHasLane ? MakeEditableLane(*Wave, PlayActionCardPrivate::SelectorRowOpenLaneHeight, Index) : MakeBoundEmptyLane(Index, PlayActionCardPrivate::SelectorRowOpenLaneHeight)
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
		HandleEditing.GetHandleBindBlockedReason = FGetWaveformLaneHandleLabel::CreateSPLambda(this, [this, EntryIndex](EWaveformLaneHandle Handle)
		{
			// If no parameter could drive the box's value, then its button says so, as the knob's does.
			const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
			if (!Action)
			{
				return FText::GetEmpty();
			}

			const FKnobTarget Target = GetLaneHandleTarget(*Action, Handle, EntryIndex);
			const FProperty* TargetProperty = PlayActionCardModel::GetKnobProperty(Target);
			return CanOpenBindingMenu(Context, GetKnobPropertyPath(Action->Consumer.ContainerPath, Target), TargetProperty)
				? FText::GetEmpty()
				: MakeNoBindableParameterText(TargetProperty);
		});
		HandleEditing.OnHandleBindRequested = FOnWaveformLaneHandleBindRequested::CreateSP(this, &SSubsonicPlayActionCard::OnLaneHandleBindRequested, EntryIndex);
		HandleEditing.OnHandleDragEnded = FSimpleDelegate::CreateSP(this, &SSubsonicPlayActionCard::OnLaneHandleDragEnded);
		HandleEditing.OnHandleDragged = FOnWaveformLaneHandleDragged::CreateSP(this, &SSubsonicPlayActionCard::OnLaneHandleDragged, EntryIndex);

		// If a binding of its own supplies the wave, then the lane draws no envelope, bars or boxes, since the entry's values
		// are held at their defaults while the wave can be any wave.
		const bool bShowEnvelope = !ActionAtBuild
			|| ActionAtBuild->Action.GetBoundParameterForProperty(SoundContainer::MakeWavePropertyPath(ActionAtBuild->Consumer.ContainerPath, EntryIndex)).IsNone();

		// The whole lane is its bind button's hover space, as a knob is its own button's.
		const TSharedRef<SOverlay> Lane = SNew(SOverlay)
			+ SOverlay::Slot()
			[
				MakeLane(Wave, Height, true, MakeLaneEnvelopeAttribute(Context, EntryIndex), HandleEditing, MakeWaveBoundAttribute(Context, EntryIndex), bShowEnvelope)
			];
		TFunction<bool()> IsLaneHovered = [WeakLane = Lane.ToWeakPtr()]()
		{
			return IsUnderCursor(WeakLane.Pin());
		};

		Lane->AddSlot()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Top)
			.Padding(0.0f, 2.0f, 4.0f, 0.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.0f, 0.0f, 2.0f, 0.0f)
				[
					MakeWaveBindButton(Context, EntryIndex, MoveTemp(IsLaneHovered))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.0f, 0.0f, 2.0f, 0.0f)
				[
					MakeBrowseToWaveButton(&Wave)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					MakeLoopToggle(Context, ELoopTogglePlace::Lane)
				]
			];
		return Lane;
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

	void SSubsonicPlayActionCard::ApplyOffsetDrag(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec, float ArcPosition)
	{
		using namespace PlayActionCardModel;

		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action || !PendingOffsetDrag.IsSet())
		{
			return;
		}

		// The top of the span follows the drag from where it stood as the drag began, so the band's end moves with the mouse.
		const float UpperArcPosition = FMath::Clamp(PendingOffsetDrag->UpperArcAtPress + (ArcPosition - PendingOffsetDrag->DragArcAtPress), 0.0f, 1.0f);
		const float Offset = ArcPositionToKnobRandomOffset(Spec, ReadKnobValue(Action->Sounds, Target), UpperArcPosition);
		if (!PendingDragEdit.IsValid())
		{
			// Opened by the first change, so a press that moves nothing leaves no undo entry.
			if (IsKnobRandomized(Action->Sounds, Target) && ReadKnobRandomOffset(Action->Sounds, Target) == Offset)
			{
				return;
			}

			PendingDragEdit = MakeUnique<FScopedActionEdit>(Context, FText::Format(LOCTEXT("SetKnobRandomOffsetTransaction", "Set {0} Random Offset"), Spec.Caption), EActionEventViewMutation::Value);
		}

		// An Alt drag of a value that does not randomize yet turns randomizing on in the same edit.
		if (const PlayActionCardPrivate::FMutableCardSounds MutableAction = PlayActionCardPrivate::FindMutableCardSounds(*PendingDragEdit, Context))
		{
			WriteKnobRandomized(*MutableAction.Sounds, Target, true);
			WriteKnobRandomOffset(*MutableAction.Sounds, Target, Offset);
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
		Context = InArgs._Context;
		BuildContent();
	}

	void SSubsonicPlayActionCardSummary::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
	{
		SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

		// If the entries name other waves, or the mode changed, since the summary was built over them, then it rebuilds
		// itself in place, as the card does (see SSubsonicPlayActionCard::Tick).
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action)
		{
			return;
		}

		// Built with no card, it builds once the action has one.
		if (!BuiltModeType)
		{
			if (PlayActionCardModel::HasCard(*Action))
			{
				BuildContent();
			}
			return;
		}

		const TArray<FSoundContainerEntry>& Entries = Action->Sounds.SoundData;
		bool bIsAsBuilt = Action->Sounds.Mode.GetScriptStruct() == BuiltModeType && Entries.Num() == BuiltWavePaths.Num();
		for (int32 Index = 0; bIsAsBuilt && Index < Entries.Num(); ++Index)
		{
			bIsAsBuilt = Entries[Index].SoundWave.ToSoftObjectPath() == BuiltWavePaths[Index];
		}
		if (!bIsAsBuilt)
		{
			BuildContent();
		}
	}

	void SSubsonicPlayActionCardSummary::BuildContent()
	{
		using namespace PlayActionCardModel;
		using namespace PlayActionCardPrivate;

		BuiltWavePaths.Reset();
		BuiltModeType = nullptr;

		// Any other Single Sound shows no sound on its card, so the summary has none to show either.
		const TOptional<PlayActionCardModel::FCardAction> Action = PlayActionCardModel::FindCardAction(Context);
		if (!Action || !HasCard(*Action))
		{
			ChildSlot
			[
				SNullWidget::NullWidget
			];
			return;
		}

		// What Tick compares the action against.
		BuiltModeType = Action->Sounds.Mode.GetScriptStruct();
		for (const FSoundContainerEntry& Entry : Action->Sounds.SoundData)
		{
			BuiltWavePaths.Add(Entry.SoundWave.ToSoftObjectPath());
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
					MakeLane(*FirstWave, SummaryLaneHeight, false, MakeLaneEnvelopeAttribute(Context, FirstEntryIndex), FLaneHandleEditing(), MakeWaveBoundAttribute(Context, FirstEntryIndex))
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
