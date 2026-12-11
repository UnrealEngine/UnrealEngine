// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/Widgets/SCharacterTattooBuilderLayerStack.h"

#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "TattooBuilder/CharacterTattooBuilderCommands.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "TattooBuilder/CharacterTattooBuilderViewModel.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SCharacterTattooBuilderLayerStack"

namespace UE::CharacterEditToolsEditor::Tattoo::Private
{
	/** Drag of a stack row onto another row. */
	class FLayerDragDropOp : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FLayerDragDropOp, FDecoratedDragDropOp)

		TWeakPtr<SCharacterTattooBuilderLayerStack> Stack;
		FGuid LayerId;

		static TSharedRef<FLayerDragDropOp> New(const TSharedRef<SCharacterTattooBuilderLayerStack>& InStack, const FGuid& InLayer, const FText& InName)
		{
			const TSharedRef<FLayerDragDropOp> Operation = MakeShared<FLayerDragDropOp>();
			Operation->Stack = InStack;
			Operation->LayerId = InLayer;
			Operation->DefaultHoverText = FText::Format(LOCTEXT("MoveLayerDrag", "Move '{0}'"), InName);
			Operation->CurrentHoverText = Operation->DefaultHoverText;
			Operation->Construct();
			return Operation;
		}
	};

	/** Opacity slider: live PreviewLayer while dragging, one Commit on release, Esc cancels. */
	class SOpacitySlider : public SSlider
	{
	public:
		SLATE_BEGIN_ARGS(SOpacitySlider) {}
			SLATE_ARGUMENT(TWeakPtr<SCharacterTattooBuilderLayerStack>, Stack)
			SLATE_ARGUMENT(FGuid, LayerId)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			Stack = InArgs._Stack;
			LayerId = InArgs._LayerId;
			CommandList = MakeShared<FUICommandList>();
			CommandList->MapAction(FCharacterTattooBuilderCommands::Get().CancelGesture,
				FExecuteAction::CreateLambda([this]()
					{
						bCancelled = true;
						Finish(false);
					}),
				FCanExecuteAction::CreateLambda([this]()
					{
						return bGesture;
					}));
			SSlider::Construct(SSlider::FArguments()
				.StepSize(0.01f)
				.RequiresControllerLock(false)
				.ToolTipText_Lambda([]()
					{
						const FText Chord = FCharacterTattooBuilderCommands::Get().CancelGesture->GetInputText();
						return Chord.IsEmpty() ? LOCTEXT("OpacitySliderTipNoKey", "Layer opacity. Release to commit.")
							: FText::Format(LOCTEXT("OpacitySliderTip", "Layer opacity. Release to commit; {0} cancels."), Chord);
					})
				.Value_Lambda([this]()
					{
						FCharacterTattooBuilderLayer Layer;
						const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin();
						UCharacterEditTattooBuilderTool* Tool = Pinned ? Pinned->GetModel() : nullptr;
						return Tool && Tool->GetLayer(LayerId, Layer) ? Layer.Opacity : 0.f;
					})
				.OnMouseCaptureBegin_Lambda([this]()
					{
						Begin();
					})
				.OnMouseCaptureEnd_Lambda([this]()
					{
						if (!bTouchEnding)
						{
							Finish(!bCancelled);
						}
					})
				.OnValueChanged_Lambda([this](float InValue)
					{
						Preview(InValue);
					}));
		}

		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			FReply Reply = SSlider::OnMouseButtonDown(MyGeometry, MouseEvent);
			if (Reply.IsEventHandled())
			{
				Reply.SetUserFocus(SharedThis(this));
			}
			return Reply;
		}

		virtual FReply OnTouchEnded(const FGeometry& MyGeometry, const FPointerEvent& InTouchEvent) override
		{
			bTouchEnding = true;
			const FReply Reply = SSlider::OnTouchEnded(MyGeometry, InTouchEvent);
			bTouchEnding = false;
			if (Reply.IsEventHandled())
			{
				Finish(!bCancelled);
			}
			return Reply;
		}

		virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
		{
			if (CommandList->ProcessCommandBindings(InKeyEvent))
			{
				// CancelGesture (only during a drag).
				return FReply::Handled().ReleaseMouseCapture();
			}
			return SSlider::OnKeyDown(MyGeometry, InKeyEvent);
		}

	private:
		void Begin()
		{
			bCancelled = false;
			if (const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin())
			{
				bGesture = true;
				Pinned->SelectLayer(LayerId);
				Pinned->GetViewModel()->SetDragging(true);
			}
		}

		void Preview(float InValue) const
		{
			const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin();
			UCharacterEditTattooBuilderTool* Tool = Pinned ? Pinned->GetModel() : nullptr;
			FCharacterTattooBuilderLayer Layer;
			if (!Tool || !Tool->GetLayer(LayerId, Layer))
			{
				return;
			}
			Layer.Opacity = FMath::Clamp(InValue, 0.f, 1.f);
			FText Error;
			if (!Tool->PreviewLayer(Layer, Error))
			{
				Pinned->GetViewModel()->ReportError(Error);
			}
			if (!bGesture)
			{
				// Keyboard step outside a mouse gesture: commit right away.
				Tool->Commit(LOCTEXT("ChangeOpacity", "Change Tattoo Opacity"));
			}
		}

		void Finish(bool bInCommit)
		{
			if (!bGesture)
			{
				return;
			}
			bGesture = false;
			if (const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin())
			{
				Pinned->GetViewModel()->SetDragging(false);
				if (UCharacterEditTattooBuilderTool* Tool = Pinned->GetModel())
				{
					if (bInCommit)
					{
						Tool->Commit(LOCTEXT("ChangeOpacity", "Change Tattoo Opacity"));
					}
					else
					{
						Tool->CancelPreview();
					}
				}
			}
		}

		TWeakPtr<SCharacterTattooBuilderLayerStack> Stack;
		FGuid LayerId;
		TSharedPtr<FUICommandList> CommandList;
		bool bGesture = false;
		bool bCancelled = false;
		bool bTouchEnding = false;
	};

	/** One stack row. */
	class SLayerRow : public STableRow<SCharacterTattooBuilderLayerStack::FItem>
	{
	public:
		SLATE_BEGIN_ARGS(SLayerRow) {}
			SLATE_ARGUMENT(TWeakPtr<SCharacterTattooBuilderLayerStack>, Stack)
			SLATE_ARGUMENT(FGuid, LayerId)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwner)
		{
			Stack = InArgs._Stack;
			LayerId = InArgs._LayerId;

			const FSlateFontInfo SmallFont = FAppStyle::GetFontStyle(TEXT("SmallFont"));
			auto IconButton = [this](TAttribute<const FSlateBrush*> InIcon, const FText& InTip, TFunction<void(SCharacterTattooBuilderLayerStack&)> InAction)
			{
				return SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), TEXT("SimpleButton"))
					.ContentPadding(3.f)
					.ToolTipText(InTip)
					.OnClicked_Lambda([this, InAction]()
						{
							if (const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin())
							{
								InAction(*Pinned);
							}
							return FReply::Handled();
						})
					[
						SNew(SImage).Image(InIcon).ColorAndOpacity(FSlateColor::UseForeground())
					];
			};

			// The default row style dims the selection once the list loses focus (a click in the viewport), which hides which layer is
			// selected; the selected layer is the one the viewport and details act on, so it keeps the focused highlight.
			static const FTableRowStyle RowStyle = []()
			{
				FTableRowStyle Style = FAppStyle::Get().GetWidgetStyle<FTableRowStyle>(TEXT("TableView.Row"));
				Style.SetInactiveBrush(Style.ActiveBrush);
				Style.SetInactiveHoveredBrush(Style.ActiveHoveredBrush);
				return Style;
			}();

			STableRow<SCharacterTattooBuilderLayerStack::FItem>::Construct(
				STableRow<SCharacterTattooBuilderLayerStack::FItem>::FArguments()
				.Style(&RowStyle)
				.Padding(FMargin(4.f, 3.f))
				.OnDragDetected(this, &SLayerRow::HandleDragDetected)
				.OnCanAcceptDrop(this, &SLayerRow::HandleCanAcceptDrop)
				.OnAcceptDrop(this, &SLayerRow::HandleAcceptDrop)
				.Content()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 3.f, 0.f)
					[
						SNew(SImage).Image(FAppStyle::GetBrush(TEXT("Icons.DragHandle"))).ColorAndOpacity(FSlateColor::UseSubduedForeground())
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SBox).WidthOverride(30.f).HeightOverride(30.f)
						[
							SNew(SBorder).Padding(1.f).BorderImage(FAppStyle::GetBrush(TEXT("Checkerboard")))
							[
								SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
								[
									// Resolved every paint: an artwork change with the same Id shows at once.
									SNew(SImage).Image_Lambda([this]()
										{
											const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin();
											return Pinned ? Pinned->GetThumbnail(LayerId) : nullptr;
										})
								]
							]
						]
					]
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(6.f, 0.f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							SAssignNew(NameBlock, SInlineEditableTextBlock)
							.Text_Lambda([this]()
								{
									return FText::FromString(GetLayer().Name);
								})
							.IsSelected_Lambda([this]()
								{
									const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin();
									const UCharacterEditTattooBuilderTool* Tool = Pinned ? Pinned->GetModel() : nullptr;
									return Tool && Tool->GetSelectedLayer() == LayerId;
								})
							.ToolTipText(LOCTEXT("RenameTip", "Double-click to rename"))
							.OnTextCommitted_Lambda([this](const FText& InText, ETextCommit::Type InCommit)
								{
									if (InCommit != ETextCommit::OnCleared)
									{
										if (const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin())
										{
											Pinned->RenameLayer(LayerId, InText.ToString());
										}
									}
								})
						]
						+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
						[
							// The kind: a drop-down that converts the layer to the other kind in place.
							SNew(SComboButton)
							.ComboButtonStyle(FAppStyle::Get(), TEXT("SimpleComboButton"))
							.ContentPadding(FMargin(0.f))
							.ToolTipText_Lambda([this]()
								{
									const FText Tip = GetKindTip();
									return Tip.IsEmpty() ? LOCTEXT("KindComboTip", "Change the layer kind") : Tip;
								})
							.OnGetMenuContent(this, &SLayerRow::MakeKindMenu)
							.ButtonContent()
							[
								SNew(STextBlock)
								.Font(SmallFont)
								.ColorAndOpacity(FSlateColor::UseSubduedForeground())
								.Text_Lambda([this]()
									{
										return GetKindText();
									})
							]
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 3.f, 0.f)
					[
						// Kept but not rendered on the current body (ambiguous overlap, stamp issues): the reason is the tooltip.
						SNew(SImage)
						.Image(FAppStyle::GetBrush(TEXT("Icons.Warning")))
						.ColorAndOpacity(FStyleColors::Warning)
						.Visibility_Lambda([this]()
							{
								return GetWarning().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
							})
						.ToolTipText_Lambda([this]()
							{
								return GetWarning();
							})
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						IconButton(TAttribute<const FSlateBrush*>::CreateLambda([this]()
							{
								return FAppStyle::GetBrush(GetLayer().bAspectLocked ? TEXT("Icons.Link") : TEXT("Icons.Unlink"));
							}),
							LOCTEXT("RatioTip", "Lock the width/height ratio when resizing"),
							[this](SCharacterTattooBuilderLayerStack& InStack)
								{
									InStack.ToggleAspectLock(LayerId);
								})
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3.f, 0.f)
					[
						SNew(SBox).WidthOverride(70.f)
						[
							SNew(SOpacitySlider).Stack(Stack).LayerId(LayerId)
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SBox).WidthOverride(44.f)
						[
							SNew(SNumericEntryBox<int32>)
							.AllowSpin(false)
							.MinValue(0)
							.MaxValue(100)
							.Font(SmallFont)
							.ToolTipText(LOCTEXT("OpacityBoxTip", "Opacity percentage (0-100)"))
							.Value_Lambda([this]() -> TOptional<int32>
								{
									return FMath::RoundToInt32(GetLayer().Opacity * 100.f);
								})
							.OnValueCommitted_Lambda([this](int32 InValue, ETextCommit::Type)
								{
									const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin();
									UCharacterEditTattooBuilderTool* Tool = Pinned ? Pinned->GetModel() : nullptr;
									if (Tool)
									{
										FText Error;
										Pinned->SelectLayer(LayerId);
										if (!Tool->SetLayerOpacity(LayerId, FMath::Clamp(InValue, 0, 100) / 100.f, Error))
										{
											Pinned->GetViewModel()->ReportError(Error);
										}
									}
								})
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3.f, 0.f)
					[
						IconButton(TAttribute<const FSlateBrush*>::CreateLambda([this]()
							{
								return FAppStyle::GetBrush(GetLayer().bVisible ? TEXT("Icons.Visible") : TEXT("Icons.Hidden"));
							}),
							LOCTEXT("VisibleTip", "Show or hide the layer"),
							[this](SCharacterTattooBuilderLayerStack& InStack)
								{
									InStack.ToggleVisibility(LayerId);
								})
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						IconButton(FAppStyle::GetBrush(TEXT("Icons.Delete")), LOCTEXT("DeleteTip", "Delete the layer"),
							[this](SCharacterTattooBuilderLayerStack& InStack)
								{
									InStack.RemoveLayer(LayerId);
								})
					]
				], InOwner);

			SetForegroundColor(TAttribute<FSlateColor>::CreateLambda([this]()
				{
					return GetLayer().bVisible ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground();
				}));
		}

		/** Enters rename mode (stack F2). */
		void BeginRename()
		{
			if (NameBlock.IsValid())
			{
				NameBlock->EnterEditingMode();
			}
		}

	private:
		UCharacterEditTattooBuilderTool* GetModel() const
		{
			const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin();
			return Pinned ? Pinned->GetModel() : nullptr;
		}

		FCharacterTattooBuilderLayer GetLayer() const
		{
			FCharacterTattooBuilderLayer Layer;
			if (const UCharacterEditTattooBuilderTool* Tool = GetModel())
			{
				Tool->GetLayer(LayerId, Layer);
			}
			return Layer;
		}

		FText GetWarning() const
		{
			const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin();
			return Pinned ? Pinned->GetRowWarning(LayerId) : FText::GetEmpty();
		}

		FText GetKindText() const
		{
			const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin();
			return Pinned ? Pinned->GetKindText(LayerId) : FText::GetEmpty();
		}

		FText GetKindTip() const
		{
			const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin();
			return Pinned ? Pinned->GetKindTip(LayerId) : FText::GetEmpty();
		}

		/** The kind drop-down: UV layer / surface stamp, the current one checked. */
		TSharedRef<SWidget> MakeKindMenu()
		{
			constexpr bool bCloseAfterSelection = true;
			FMenuBuilder MenuBuilder(bCloseAfterSelection, nullptr);
			const auto AddKind = [this, &MenuBuilder](ECharacterTattooBuilderLayerKind InKind, const FText& InLabel, const FText& InTip)
			{
				MenuBuilder.AddMenuEntry(InLabel, InTip, FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateLambda([this, InKind]()
							{
								if (const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin())
								{
									Pinned->ConvertLayer(LayerId, InKind);
								}
							}),
						FCanExecuteAction(),
						FIsActionChecked::CreateLambda([this, InKind]()
							{
								return GetLayer().Kind == InKind;
							})),
					NAME_None, EUserInterfaceActionType::RadioButton);
			};
			AddKind(ECharacterTattooBuilderLayerKind::UV, LOCTEXT("KindUV", "UV layer"),
				LOCTEXT("KindUVTip", "Placed on a surface's UV layout and edited in the UV canvas"));
			AddKind(ECharacterTattooBuilderLayerKind::Stamp, LOCTEXT("KindStamp", "Surface stamp"),
				LOCTEXT("KindStampTip", "Projected onto the skin from an anchor point and edited in the viewport"));
			return MenuBuilder.MakeWidget();
		}

		FReply HandleDragDetected(const FGeometry&, const FPointerEvent&) const
		{
			const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin();
			if (!Pinned || Pinned->GetViewModel()->IsDragging())
			{
				return FReply::Unhandled();
			}
			return FReply::Handled().BeginDragDrop(FLayerDragDropOp::New(Pinned.ToSharedRef(), LayerId, FText::FromString(GetLayer().Name)));
		}

		TOptional<EItemDropZone> HandleCanAcceptDrop(const FDragDropEvent& InEvent, EItemDropZone InZone, SCharacterTattooBuilderLayerStack::FItem InItem) const
		{
			const TSharedPtr<FLayerDragDropOp> Operation = InEvent.GetOperationAs<FLayerDragDropOp>();
			if (!Operation.IsValid() || Operation->Stack != Stack || Operation->LayerId == LayerId)
			{
				return TOptional<EItemDropZone>();
			}
			return InZone == EItemDropZone::BelowItem ? EItemDropZone::BelowItem : EItemDropZone::AboveItem;
		}

		FReply HandleAcceptDrop(const FDragDropEvent& InEvent, EItemDropZone InZone, SCharacterTattooBuilderLayerStack::FItem InItem) const
		{
			const TSharedPtr<FLayerDragDropOp> Operation = InEvent.GetOperationAs<FLayerDragDropOp>();
			const TSharedPtr<SCharacterTattooBuilderLayerStack> Pinned = Stack.Pin();
			if (!Operation.IsValid() || !Pinned || Operation->Stack != Stack)
			{
				return FReply::Unhandled();
			}
			Pinned->DropLayer(Operation->LayerId, LayerId, InZone);
			return FReply::Handled();
		}

		TWeakPtr<SCharacterTattooBuilderLayerStack> Stack;
		FGuid LayerId;
		TSharedPtr<SInlineEditableTextBlock> NameBlock;
	};
}

void SCharacterTattooBuilderLayerStack::Construct(const FArguments& InArgs)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Private;

	Model = InArgs._Model;
	ViewModel = InArgs._ViewModel;
	check(ViewModel.IsValid());

	if (UCharacterEditTattooBuilderTool* Tool = Model.Get())
	{
		ModelChangedHandle = Tool->OnChanged.AddSP(this, &SCharacterTattooBuilderLayerStack::HandleModelChanged);
	}
	SelectionChangedHandle = ViewModel->OnModelSelectionChanged().AddSP(this, &SCharacterTattooBuilderLayerStack::HandleModelSelectionChanged);
	CommandList = MakeShared<FUICommandList>();
	ViewModel->MapLayerCommands(CommandList.ToSharedRef());
	// W/S/A/D act on the selected row too (UV layers and stamps), and the view toggles keep their chords while the stack has focus.
	ViewModel->MapTransformCommands(CommandList.ToSharedRef());

	const FSlateFontInfo SmallFont = FAppStyle::GetFontStyle(TEXT("SmallFont"));
	auto FooterButton = [this](const FName InIcon, const TAttribute<FText>& InTip, TFunction<void()> InAction, bool bInNeedsSelection)
	{
		return SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), TEXT("SimpleButton"))
			.ContentPadding(3.f)
			.ToolTipText(InTip)
			.IsEnabled_Lambda([this, bInNeedsSelection]()
				{
					const UCharacterEditTattooBuilderTool* Tool = Model.Get();
					return Tool && !ViewModel->IsDragging() && (!bInNeedsSelection || Tool->GetSelectedLayer().IsValid());
				})
			.OnClicked_Lambda([InAction]()
				{
					InAction();
					return FReply::Handled();
				})
			[
				SNew(SImage).Image(FAppStyle::GetBrush(InIcon)).ColorAndOpacity(FSlateColor::UseForeground())
			];
	};
	auto Selected = [this]()
	{
		const UCharacterEditTattooBuilderTool* Tool = Model.Get();
		return Tool ? Tool->GetSelectedLayer() : FGuid();
	};

	ChildSlot
	[
		SAssignNew(ExpandableArea, SExpandableArea)
		.InitiallyCollapsed(false)
		.BorderImage(FAppStyle::GetBrush(TEXT("NoBorder")))
		.HeaderPadding(FMargin(4.f, 2.f))
		.Padding(0.f)
		.HeaderContent()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(FAppStyle::GetFontStyle(TEXT("NormalFontBold")))
				.Text_Lambda([this]()
					{
						return FText::Format(LOCTEXT("LayerCount", "Layers ({0})"), FText::AsNumber(Items.Num()));
					})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				FooterButton(TEXT("Icons.Visible"), LOCTEXT("ShowHideAllTip", "Show all layers when all are hidden, else hide all"), [this]()
					{
						ToggleAllVisibility();
					}, false)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				FooterButton(TEXT("Icons.Delete"), LOCTEXT("DeleteAllTip", "Delete all layers"), [this]()
					{
						RemoveAllLayers();
					}, false)
			]
		]
		.BodyContent()
		[
			SNew(SVerticalBox)
			// Layers kept but not rendered on the current body.
			+ SVerticalBox::Slot().AutoHeight().Padding(6.f, 0.f, 6.f, 2.f)
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([this]()
					{
						return ViewModel->GetLayerIssuesStatusText().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
					})
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(SImage).Image(FAppStyle::GetBrush(TEXT("Icons.Warning"))).ColorAndOpacity(FStyleColors::Warning)
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.Font(SmallFont)
					.ColorAndOpacity(FStyleColors::Warning)
					.Text_Lambda([this]()
						{
							return ViewModel->GetLayerIssuesStatusText();
						})
				]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBorder)
				.Padding(2.f)
				.BorderImage(FAppStyle::GetBrush(TEXT("WhiteBrush")))
				.BorderBackgroundColor(FStyleColors::Recessed)
				[
					SNew(SBox)
					.MinDesiredHeight(86.f)
					.MaxDesiredHeight(260.f)
					[
						SAssignNew(ListView, SListView<FItem>)
						.ListItemsSource(&Items)
						.SelectionMode(ESelectionMode::Single)
						.OnGenerateRow(this, &SCharacterTattooBuilderLayerStack::MakeRow)
						.OnSelectionChanged(this, &SCharacterTattooBuilderLayerStack::HandleListSelectionChanged)
					]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(6.f, 4.f)
			[
				SNew(STextBlock)
				.Visibility_Lambda([this]()
					{
						return Items.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed;
					})
				.AutoWrapText(true)
				.Font(SmallFont)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(LOCTEXT("EmptyStack", "No tattoo layers. Add a tattoo to begin."))
			]
			// Footer: up, down, duplicate, delete (selection).
			+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 2.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					FooterButton(TEXT("Icons.ChevronUp"), LOCTEXT("MoveUpTip", "Move the selected layer up"), [this, Selected]()
						{
							MoveLayerBy(Selected(), 1);
						}, true)
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					FooterButton(TEXT("Icons.ChevronDown"), LOCTEXT("MoveDownTip", "Move the selected layer down"), [this, Selected]()
						{
							MoveLayerBy(Selected(), -1);
						}, true)
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					FooterButton(TEXT("GenericCommands.Duplicate"), TAttribute<FText>::CreateLambda([]()
						{
							// The user's chord (Keyboard Shortcuts), never a spelled-out key.
							const FText Chord = FCharacterTattooBuilderCommands::Get().DuplicateLayer->GetInputText();
							return Chord.IsEmpty() ? LOCTEXT("DuplicateTipNoKey", "Duplicate the selected layer")
								: FText::Format(LOCTEXT("DuplicateTip", "Duplicate the selected layer ({0})"), Chord);
						}), [this, Selected]()
							{
								DuplicateLayer(Selected());
							}, true)
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					FooterButton(TEXT("Icons.Delete"), TAttribute<FText>::CreateLambda([]()
						{
							const FText Chord = FCharacterTattooBuilderCommands::Get().DeleteLayer->GetInputText();
							return Chord.IsEmpty() ? LOCTEXT("DeleteSelectedTipNoKey", "Delete the selected layer")
								: FText::Format(LOCTEXT("DeleteSelectedTip", "Delete the selected layer ({0})"), Chord);
						}), [this, Selected]()
							{
								RemoveLayer(Selected());
							}, true)
				]
			]
		]
	];

	Refresh();
}

SCharacterTattooBuilderLayerStack::~SCharacterTattooBuilderLayerStack()
{
	if (UCharacterEditTattooBuilderTool* Tool = Model.Get())
	{
		Tool->OnChanged.Remove(ModelChangedHandle);
	}
	if (ViewModel.IsValid())
	{
		ViewModel->OnModelSelectionChanged().Remove(SelectionChangedHandle);
	}
}

UCharacterEditTattooBuilderTool* SCharacterTattooBuilderLayerStack::GetModel() const
{
	return Model.Get();
}

const TSharedPtr<FCharacterTattooBuilderViewModel>& SCharacterTattooBuilderLayerStack::GetViewModel() const
{
	return ViewModel;
}

void SCharacterTattooBuilderLayerStack::Refresh()
{
	bDirty = false;
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	const TArray<FCharacterTattooBuilderLayer> Layers = Tool ? Tool->GetLayers() : TArray<FCharacterTattooBuilderLayer>();

	// Keep the item objects of surviving rows so the list keeps their widgets; rebuild only when the order changed.
	bool bSame = Layers.Num() == Items.Num();
	for (int32 Index = 0; bSame && Index < Layers.Num(); ++Index)
	{
		bSame = *Items[Index] == Layers[Layers.Num() - 1 - Index].Id;
	}
	for (auto It = Thumbnails.CreateIterator(); It; ++It)
	{
		if (!Layers.ContainsByPredicate([&It](const FCharacterTattooBuilderLayer& InLayer)
			{
				return InLayer.Id == It.Key();
			}))
		{
			It.RemoveCurrent();
		}
	}
	if (!bSame)
	{
		Items.Reset(Layers.Num());
		for (int32 Index = Layers.Num() - 1; Index >= 0; --Index)
		{
			Items.Add(MakeShared<FGuid>(Layers[Index].Id));
		}
		if (ListView.IsValid())
		{
			ListView->RebuildList();
		}
	}
	SyncListSelection();
}

TArray<FGuid> SCharacterTattooBuilderLayerStack::GetRowIds() const
{
	TArray<FGuid> Result;
	Result.Reserve(Items.Num());
	for (const FItem& Item : Items)
	{
		Result.Add(*Item);
	}
	return Result;
}

TArray<FGuid> SCharacterTattooBuilderLayerStack::GetListSelection() const
{
	TArray<FGuid> Result;
	if (ListView.IsValid())
	{
		for (const FItem& Item : ListView->GetSelectedItems())
		{
			Result.Add(*Item);
		}
	}
	return Result;
}

TSharedPtr<SExpandableArea> SCharacterTattooBuilderLayerStack::GetExpandableArea() const
{
	return ExpandableArea;
}

TSharedPtr<SListView<SCharacterTattooBuilderLayerStack::FItem>> SCharacterTattooBuilderLayerStack::GetListView() const
{
	return ListView;
}

FText SCharacterTattooBuilderLayerStack::GetKindText(const FGuid& InLayer) const
{
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	FCharacterTattooBuilderLayer Layer;
	if (!Tool || !Tool->GetLayer(InLayer, Layer))
	{
		return FText::GetEmpty();
	}
	if (Layer.Kind == ECharacterTattooBuilderLayerKind::Stamp)
	{
		return LOCTEXT("StampKind", "Surface stamp");
	}
	const UCharacterTattooBuilderConfig* Config = Tool->GetConfig();
	const FCharacterTattooBuilderSurfaceConfig* Surface = Config ? Config->FindSurface(Layer.UV.Surface) : nullptr;
	const FText Name = Surface && !Surface->DisplayName.IsEmpty() ? Surface->DisplayName : FText::FromName(Layer.UV.Surface);
	return FText::Format(LOCTEXT("UVKind", "{0} UV"), Name);
}

FText SCharacterTattooBuilderLayerStack::GetKindTip(const FGuid& InLayer) const
{
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	FCharacterTattooBuilderLayer Layer;
	if (!Tool || !Tool->GetLayer(InLayer, Layer) || Layer.Kind != ECharacterTattooBuilderLayerKind::Stamp)
	{
		return FText::GetEmpty();
	}
	const UCharacterTattooBuilderConfig* Config = Tool->GetConfig();
	const FCharacterTattooBuilderSurfaceConfig* Surface = Config ? Config->FindSurface(Layer.Stamp.Anchor.Surface) : nullptr;
	const FText Name = Surface && !Surface->DisplayName.IsEmpty() ? Surface->DisplayName : FText::FromName(Layer.Stamp.Anchor.Surface);
	// The transform keys as the user bound them (remappable, never spelled in code); commands without a chord are left out.
	const FCharacterTattooBuilderCommands& Commands = FCharacterTattooBuilderCommands::Get();
	TArray<FString> Chords;
	for (const TSharedPtr<FUICommandInfo>& Command : { Commands.GrowLayer, Commands.ShrinkLayer, Commands.RotateLayerLeft, Commands.RotateLayerRight, Commands.MoveLayerUp,
		Commands.MoveLayerDown, Commands.MoveLayerLeft, Commands.MoveLayerRight })
	{
		const FText Chord = Command.IsValid() ? Command->GetInputText() : FText::GetEmpty();
		if (!Chord.IsEmpty())
		{
			Chords.Add(Chord.ToString());
		}
	}
	return Chords.IsEmpty()
		? FText::Format(LOCTEXT("StampKindTipNoKeys", "Projected onto the skin, anchored on {0}. Move it in the viewport."), Name)
		: FText::Format(LOCTEXT("StampKindTip", "Projected onto the skin, anchored on {0}. Move it in the viewport; {1} resize, rotate and nudge it."), Name,
			FText::FromString(FString::Join(Chords, TEXT("/"))));
}

FText SCharacterTattooBuilderLayerStack::GetRowWarning(const FGuid& InLayer) const
{
	return ViewModel.IsValid() ? ViewModel->GetLayerIssueText(InLayer) : FText::GetEmpty();
}

const FSlateBrush* SCharacterTattooBuilderLayerStack::GetThumbnail(const FGuid& InLayer) const
{
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	FCharacterTattooBuilderLayer Layer;
	if (!Tool || !Tool->GetLayer(InLayer, Layer))
	{
		return nullptr;
	}
	TSharedRef<FSlateBrush>* Found = Thumbnails.Find(InLayer);
	FSlateBrush& Brush = Found ? Found->Get() : Thumbnails.Add(InLayer, MakeShared<FSlateBrush>()).Get();
	UTexture2D* Artwork = Layer.Artwork;
	if (Brush.GetResourceObject() != Artwork)
	{
		// The layer's artwork changed (same Id): the brush follows; the model's state keeps the texture referenced.
		Brush.SetResourceObject(Artwork);
		Brush.DrawAs = Artwork ? ESlateBrushDrawType::Image : ESlateBrushDrawType::NoDrawType;
		Brush.ImageSize = Artwork ? FVector2f(FMath::Max(1, Artwork->GetSizeX()), FMath::Max(1, Artwork->GetSizeY())) : FVector2f(1.f);
	}
	return &Brush;
}

bool SCharacterTattooBuilderLayerStack::Report(bool bInSucceeded, const FText& InError) const
{
	if (!bInSucceeded && ViewModel.IsValid())
	{
		ViewModel->ReportError(InError);
	}
	return bInSucceeded;
}

bool SCharacterTattooBuilderLayerStack::DropLayer(const FGuid& InDragged, const FGuid& InTarget, EItemDropZone InZone)
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool || InDragged == InTarget)
	{
		return false;
	}
	const int32 From = Tool->GetLayerIndex(InDragged);
	const int32 Target = Tool->GetLayerIndex(InTarget);
	if (From == INDEX_NONE || Target == INDEX_NONE)
	{
		return false;
	}

	// The list shows the stack reversed: above a row = on top of that layer in the stack. Indices are after removal.
	const bool bAbove = InZone != EItemDropZone::BelowItem;
	int32 To = bAbove ? Target + 1 : Target;
	if (From < Target)
	{
		--To;
	}
	FText Error;
	const bool bMoved = Report(Tool->MoveLayer(InDragged, To, Error), Error);
	Refresh();
	return bMoved;
}

bool SCharacterTattooBuilderLayerStack::MoveLayerBy(const FGuid& InLayer, int32 InSteps)
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	const int32 From = Tool ? Tool->GetLayerIndex(InLayer) : INDEX_NONE;
	if (From == INDEX_NONE)
	{
		return false;
	}
	const int32 To = FMath::Clamp(From + InSteps, 0, Tool->GetLayers().Num() - 1);
	if (To == From)
	{
		return false;
	}
	FText Error;
	const bool bMoved = Report(Tool->MoveLayer(InLayer, To, Error), Error);
	Refresh();
	return bMoved;
}

bool SCharacterTattooBuilderLayerStack::RenameLayer(const FGuid& InLayer, const FString& InName)
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	FCharacterTattooBuilderLayer Layer;
	if (!Tool || !Tool->GetLayer(InLayer, Layer) || Layer.Name == InName)
	{
		return false;
	}
	FText Error;
	return Report(Tool->RenameLayer(InLayer, InName, Error), Error);
}

bool SCharacterTattooBuilderLayerStack::ToggleVisibility(const FGuid& InLayer)
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	FCharacterTattooBuilderLayer Layer;
	if (!Tool || !Tool->GetLayer(InLayer, Layer))
	{
		return false;
	}
	FText Error;
	return Report(Tool->SetLayerVisible(InLayer, !Layer.bVisible, Error), Error);
}

bool SCharacterTattooBuilderLayerStack::ToggleAspectLock(const FGuid& InLayer)
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	FCharacterTattooBuilderLayer Layer;
	if (!Tool || !Tool->GetLayer(InLayer, Layer))
	{
		return false;
	}
	FText Error;
	return Report(Tool->SetAspectLocked(InLayer, !Layer.bAspectLocked, Error), Error);
}

bool SCharacterTattooBuilderLayerStack::ConvertLayer(const FGuid& InLayer, ECharacterTattooBuilderLayerKind InKind)
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool)
	{
		return false;
	}
	FText Error;
	return Report(Tool->ConvertLayer(InLayer, InKind, Error), Error);
}

bool SCharacterTattooBuilderLayerStack::RemoveLayer(const FGuid& InLayer)
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool || !InLayer.IsValid())
	{
		return false;
	}
	FText Error;
	const bool bRemoved = Report(Tool->RemoveLayer(InLayer, Error), Error);
	Refresh();
	return bRemoved;
}

bool SCharacterTattooBuilderLayerStack::DuplicateLayer(const FGuid& InLayer)
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool || !InLayer.IsValid())
	{
		return false;
	}
	FText Error;
	const FGuid Copy = Tool->DuplicateLayer(InLayer, Error);
	if (Copy.IsValid() && Tool->GetSelectedLayer() != Copy)
	{
		Tool->SetSelectedLayer(Copy, Error);
	}
	Refresh();
	return Report(Copy.IsValid(), Error);
}

bool SCharacterTattooBuilderLayerStack::SelectLayer(const FGuid& InLayer)
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool)
	{
		return false;
	}
	if (Tool->GetSelectedLayer() == InLayer)
	{
		return true;
	}
	FText Error;
	const bool bSelected = Report(Tool->SetSelectedLayer(InLayer, Error), Error);
	ViewModel->SyncFromModel();
	SyncListSelection();
	return bSelected;
}

void SCharacterTattooBuilderLayerStack::ToggleAllVisibility()
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool)
	{
		return;
	}
	const TArray<FCharacterTattooBuilderLayer> Layers = Tool->GetLayers();
	if (Layers.IsEmpty())
	{
		return;
	}
	const bool bAllHidden = !Layers.ContainsByPredicate([](const FCharacterTattooBuilderLayer& InLayer)
		{
			return InLayer.bVisible;
		});

	Tool->BeginEdit(bAllHidden ? LOCTEXT("ShowAll", "Show All Tattoos") : LOCTEXT("HideAll", "Hide All Tattoos"));
	for (const FCharacterTattooBuilderLayer& Layer : Layers)
	{
		if (Layer.bVisible != bAllHidden)
		{
			FText Error;
			Report(Tool->SetLayerVisible(Layer.Id, bAllHidden, Error), Error);
		}
	}
	Tool->EndEdit();
}

void SCharacterTattooBuilderLayerStack::RemoveAllLayers()
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool)
	{
		return;
	}
	const TArray<FCharacterTattooBuilderLayer> Layers = Tool->GetLayers();
	if (Layers.IsEmpty())
	{
		return;
	}
	Tool->BeginEdit(LOCTEXT("DeleteAll", "Delete All Tattoos"));
	for (const FCharacterTattooBuilderLayer& Layer : Layers)
	{
		FText Error;
		Report(Tool->RemoveLayer(Layer.Id, Error), Error);
	}
	Tool->EndEdit();
	Refresh();
}

TSharedRef<ITableRow> SCharacterTattooBuilderLayerStack::MakeRow(FItem InItem, const TSharedRef<STableViewBase>& InOwner)
{
	return SNew(UE::CharacterEditToolsEditor::Tattoo::Private::SLayerRow, InOwner)
		.Stack(SharedThis(this))
		.LayerId(InItem.IsValid() ? *InItem : FGuid());
}

void SCharacterTattooBuilderLayerStack::HandleListSelectionChanged(FItem InItem, ESelectInfo::Type InSelectInfo)
{
	if (bSyncingSelection || InSelectInfo == ESelectInfo::Direct)
	{
		return;
	}
	if (InItem.IsValid())
	{
		SelectLayer(*InItem);
	}
	else if (InSelectInfo == ESelectInfo::OnMouseClick)
	{
		// Clicking empty list space deselects, like the canvas and the viewport do: the model, its manipulators and the details follow.
		SelectLayer(FGuid());
	}
}

void SCharacterTattooBuilderLayerStack::HandleModelChanged(FConstStructView Payload)
{
	bDirty = true;
}

void SCharacterTattooBuilderLayerStack::HandleModelSelectionChanged(const FGuid& InLayer, FName InSurface)
{
	SyncListSelection();
}

void SCharacterTattooBuilderLayerStack::SyncListSelection()
{
	if (!ListView.IsValid())
	{
		return;
	}
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	const FGuid Selected = Tool ? Tool->GetSelectedLayer() : FGuid();
	const FItem* Item = Items.FindByPredicate([&Selected](const FItem& InItem)
		{
			return *InItem == Selected;
		});

	TGuardValue<bool> Guard(bSyncingSelection, true);
	if (Item)
	{
		if (!ListView->IsItemSelected(*Item) || ListView->GetNumItemsSelected() != 1)
		{
			ListView->SetSelection(*Item, ESelectInfo::Direct);
			ListView->RequestScrollIntoView(*Item);
		}
	}
	else if (ListView->GetNumItemsSelected() > 0)
	{
		ListView->ClearSelection();
	}
}

void SCharacterTattooBuilderLayerStack::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	if (bDirty)
	{
		Refresh();
	}
}

FReply SCharacterTattooBuilderLayerStack::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (CommandList.IsValid() && CommandList->ProcessCommandBindings(InKeyEvent))
	{
		Refresh();
		return FReply::Handled();
	}
	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

#undef LOCTEXT_NAMESPACE
