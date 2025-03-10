// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowSNode.h"

#include "Dataflow/DataflowEdNode.h"
#include "Dataflow/DataflowEditorStyle.h"
#include "Dataflow/DataflowEngineUtil.h"
#include "Dataflow/DataflowGraphEditor.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "Dataflow/DataflowObject.h"
#include "Framework/Application/SlateApplication.h"
#include "Logging/LogMacros.h"
#include "SourceCodeNavigation.h"
#include "Styling/SlateTypes.h"
#include "Styling/CoreStyle.h"
#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Editor/Transactor.h"
#include "GraphEditorSettings.h"
#include "Dataflow/DataflowSchema.h"
#include "Dataflow/DataflowSPin.h"

#define LOCTEXT_NAMESPACE "SDataflowEdNode"

namespace UE::Dataflow::Private
{
	static bool bShowPerfData = true;
	static FAutoConsoleVariableRef CVarChaosBoxCalcBoundsISPCEnabled(TEXT("p.Dataflow.ShowPerfData"), bShowPerfData, TEXT("Whether to display perf data on top of dataflow nodes"));
}

const FSlateBrush* SDataflowEdNode::GetPinButtonImage() const
{
	if (DataflowGraphNode && DataflowGraphNode->ShouldWireframeRenderNode())
	{
		return FAppStyle::Get().GetBrush("Icons.Pinned");
	}
	else
	{
		return FAppStyle::Get().GetBrush("Icons.Unpinned");
	}
}

void SDataflowEdNode::Construct(const FArguments& InArgs, UDataflowEdNode* InNode)
{
	GraphNode = InNode;
	DataflowGraphNode = Cast<UDataflowEdNode>(InNode);
	DataflowInterface = InArgs._DataflowInterface;

	UpdateGraphNode();

	//
	// Freeze
	//
	FreezeImageWidget = SNew(SImage)
		.Image(FDataflowEditorStyle::Get().GetBrush("Dataflow.FreezeNode"))
		.DesiredSizeOverride(FVector2D(24.f, 24.f))
		.Visibility_Lambda([this]()->EVisibility
			{
				if (DataflowGraphNode && DataflowGraphNode->GetDataflowNode())
				{
					if (DataflowGraphNode->GetDataflowNode()->IsFrozen())
					{
						return EVisibility::Visible;
					}
				}
				return EVisibility::Collapsed;
			});

	PerfWidget = SNew(STextBlock);


	//
	//  Cached
	//
	/*
	const FSlateBrush* CachedFalseBrush = FDataflowEditorStyle::Get().GetBrush(TEXT("Dataflow.Cached.False"));
	const FSlateBrush* CachedTrueBrush = FDataflowEditorStyle::Get().GetBrush(TEXT("Dataflow.Cached.True"));

	CacheStatusStyle = FCheckBoxStyle()
		.SetCheckBoxType(ESlateCheckBoxType::CheckBox)
		.SetUncheckedImage(*CachedFalseBrush)
		.SetUncheckedHoveredImage(*CachedFalseBrush)
		.SetUncheckedPressedImage(*CachedFalseBrush)
		.SetCheckedImage(*CachedTrueBrush)
		.SetCheckedHoveredImage(*CachedTrueBrush)
		.SetCheckedPressedImage(*CachedTrueBrush)
		.SetPadding(FMargin(0, 0, 0, 1));

		CacheStatus = SNew(SCheckBox)
		.Style(&CacheStatusStyle)
		.IsChecked_Lambda([this]()-> ECheckBoxState
		{
			if (DataflowGraphNode)
			{
				return ECheckBoxState::Checked;
				// @todo(dataflow) : Missing connection to FToolkit
			}
			return ECheckBoxState::Unchecked;
		});
	*/
}

TSharedPtr<SGraphPin> SDataflowEdNode::CreatePinWidget(UEdGraphPin* Pin) const
{
	if (DataflowGraphNode)
	{
		if (TSharedPtr<FDataflowNode> DataflowNode = DataflowGraphNode->GetDataflowNode())
		{
			bool bIsOutputInvalid = false;

			if (Pin->Direction == EEdGraphPinDirection::EGPD_Output)
			{


				if (FDataflowOutput* Output = DataflowNode->FindOutput(Pin->GetFName()))
				{
					if (const TSharedPtr<UE::Dataflow::FContext> DataflowContext = DataflowInterface->GetDataflowContext())
					{
						TSet<UE::Dataflow::FContextCacheKey> CacheKeys;
						const int32 NumKeys = DataflowContext->GetKeys(CacheKeys);

						//
						// DataStore is empty or 
						// CacheKey is not in DataStore or
						// Node's Timestamp is invalid or
						// Node's Timestamp is greater than CacheKey's Timestamp -> Pin is invalid
						//
						bIsOutputInvalid = !NumKeys ||
							!CacheKeys.Contains(Output->CacheKey()) ||
						PRAGMA_DISABLE_DEPRECATION_WARNINGS  // Until LastModifiedTimestamp becomes private
							DataflowNode->LastModifiedTimestamp.IsInvalid() ||
							!DataflowContext->IsCacheEntryAfterTimestamp(Output->CacheKey(), DataflowNode->LastModifiedTimestamp);
						PRAGMA_ENABLE_DEPRECATION_WARNINGS

					}
				}
			}
				
			bool bColorOverriden = false;
			FLinearColor OverrideColor = FLinearColor::Black;

			if (const UDataflowSchema* DataflowSchema = Cast<UDataflowSchema>(Pin->GetSchema()))
			{
				TOptional<FLinearColor> OverrideColorOpt = DataflowSchema->GetPinColorOverride(DataflowNode, Pin);
				if (OverrideColorOpt.IsSet())
				{
					OverrideColor = OverrideColorOpt.GetValue();
					bColorOverriden = true;
				}
			}

			return SNew(SDataflowPin, Pin)
				.IsPinInvalid(bIsOutputInvalid)
				.bIsPinColorOverriden(bColorOverriden)
				.PinColorOverride(OverrideColor);
		}
	}

	return SGraphNode::CreatePinWidget(Pin);
}

TSharedRef<SWidget> SDataflowEdNode::CreateTitleRightWidget()
{
	RenderCheckBoxWidget = SNew(SCheckBox)
		.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
		.IsChecked_Lambda([this]()-> ECheckBoxState
			{
				if (DataflowGraphNode && DataflowGraphNode->ShouldWireframeRenderNode())
				{
					return ECheckBoxState::Checked;
				}
				return ECheckBoxState::Unchecked;
			})
		.OnCheckStateChanged_Lambda([this](const ECheckBoxState NewState)
			{
				if (DataflowGraphNode)
				{
					const bool bShouldWireframeRenderNode = (NewState == ECheckBoxState::Checked);
					DataflowGraphNode->SetShouldWireframeRenderNode(bShouldWireframeRenderNode);
					DataflowInterface->OnRenderToggleChanged();
				}
			})
				.IsEnabled_Lambda([this]()->bool
					{
						if (DataflowGraphNode)
						{
							return DataflowGraphNode->CanEnableWireframeRenderNode();
						}
						return false;
					})
				.Padding(2.0f)
				.HAlign(HAlign_Center)
				[
					SNew(SImage)
						.ColorAndOpacity(FSlateColor::UseForeground())
						.Image(this, &SDataflowEdNode::GetPinButtonImage)
				];

	const bool bHasRenderingCheckBox = (
		DataflowInterface->NodesHaveToggleWidget() && 
		DataflowGraphNode->GetDataflowNode() &&
		DataflowGraphNode->GetDataflowNode()->GetRenderParameters().Num()
		);

	if (bHasRenderingCheckBox)
	{
		return SNew(SBox)
			.HAlign(HAlign_Fill)
			.Padding(0.0f, 2.0f, 0.0f, 2.0f)
			[
				RenderCheckBoxWidget.ToSharedRef()
			];
	}
	return SNullWidget::NullWidget;
}

TArray<FOverlayWidgetInfo> SDataflowEdNode::GetOverlayWidgets(bool bSelected, const FVector2D& WidgetSize) const
{
	TArray<FOverlayWidgetInfo> Widgets = SGraphNode::GetOverlayWidgets(bSelected, WidgetSize);

	if (DataflowGraphNode && DataflowGraphNode->GetDataflowNode())
	{
		if (DataflowInterface->NodesHaveFreezeWidget())
		{
			static const FVector2D FreezeImageOverhang(10.f);  // The icon must slightly overhang to make space for the lower output pins
			const FVector2D FreezeImageSize = FreezeImageWidget->GetDesiredSize();
			FOverlayWidgetInfo FreezeImageInfo;
			FreezeImageInfo.OverlayOffset = WidgetSize - FreezeImageSize + FreezeImageOverhang;
			FreezeImageInfo.Widget = FreezeImageWidget;
			Widgets.Add(FreezeImageInfo);
		}

		if (UE::Dataflow::Private::bShowPerfData)
		{
			if (TSharedPtr<UE::Dataflow::FContext> Context = DataflowInterface->GetDataflowContext())
			{
				if (TSharedPtr<const FDataflowNode> DataflowNode = DataflowGraphNode->GetDataflowNode())
				{
					UE::Dataflow::FContextPerfData::FData PerfData = Context->GetPerfDataForNode(*DataflowNode);
					if (PerfData.ExclusiveTimeMs > 0 && PerfData.InclusiveTimeMs > 0)
					{
						constexpr double FadeTimeMs = 5000;
						const double MsSinceUpdate = FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - PerfData.LastTimestamp.Value);
						const double LerpFactor = FMath::Clamp(MsSinceUpdate / FadeTimeMs, 0.0, 1.0);
						const FLinearColor Color = FMath::Lerp(FLinearColor::Red, FLinearColor::White, LerpFactor);
						PerfWidget->SetColorAndOpacity(Color);
						PerfWidget->SetVisibility(EVisibility::Visible);
						FNumberFormattingOptions FmtOptions;
						FmtOptions.MaximumFractionalDigits = 2;
						FmtOptions.MinimumFractionalDigits = 2;

						PerfWidget->SetText(FText::Format(LOCTEXT("DataflowNodePerfDataFormat", "Time: {0} ms"), FText::AsNumber(PerfData.ExclusiveTimeMs, &FmtOptions)));
					}
					else
					{
						PerfWidget->SetVisibility(EVisibility::Collapsed);
						PerfWidget->SetText(FText());
					}

					static const FVector2D FreezeImageOverhang(10.f);  // The icon must slightly overhang to make space for the lower output pins
					FOverlayWidgetInfo PerfWidgetInfo;
					PerfWidgetInfo.OverlayOffset = FVector2D{ 0, -20 };
					PerfWidgetInfo.Widget = PerfWidget;
					Widgets.Add(PerfWidgetInfo);
				}
			}
		}
	}

	/*
	if (DataflowGraphNode )
	{
		// @todo(dataflow) : Need to bump the title box over 6px
		const FVector2D ImageSize = CacheStatus->GetDesiredSize();

		FOverlayWidgetInfo Info;
		Info.OverlayOffset = FVector2D(6.f, 6.f);
		Info.Widget = CacheStatus;

		Widgets.Add(Info);
	}
	*/
	return Widgets;
}

const FSlateColor CExperimentalColor(FColor(26, 188, 156, 255)); // Turquoise
const FSlateColor CDeprecatedColor(FColor(46, 204, 113, 255)); // Emerald
const FSlateColor CFailedColor(FColor(243, 156, 18, 255)); // Orange

void SDataflowEdNode::UpdateErrorInfo()
{
	// Priority should be:
	// 1. Error
	// 2. Warning
	// 3. Failed
	// 4. Deprecated
	// 5. Experimental

	if (DataflowGraphNode)
	{
		if (const TSharedPtr<FDataflowNode> DataflowNode = DataflowGraphNode->GetDataflowNode())
		{
			if (DataflowInterface)
			{
				if (const TSharedPtr<UE::Dataflow::FContext> Context = DataflowInterface->GetDataflowContext())
				{
					if (Context->NodeHasError(DataflowNode.Get()))
					{
						ErrorMsg = FString(TEXT("ERROR"));
						const FLinearColor ErrorBackgroundColor = FLinearColor(1.f, 0.02f, 0.003f);
						ErrorColor = ErrorBackgroundColor;
						return;
					}
					else if (Context->NodeHasWarning(DataflowNode.Get()))
					{
						ErrorMsg = FString(TEXT("WARNING"));
						ErrorColor = FAppStyle::GetColor("ErrorReporting.WarningBackgroundColor");
						return;
					}
					else if (Context->NodeFailed(DataflowNode.Get()))
					{
						ErrorMsg = FString(TEXT("FAILED"));
						ErrorColor = CFailedColor;
						return;
					}
				}
			}

			if (UE::Dataflow::FNodeFactory::IsNodeDeprecated(DataflowNode->GetType()))
			{
				ErrorMsg = FString(TEXT("Deprecated"));
				ErrorColor = CDeprecatedColor;
				return;
			}
			else if (UE::Dataflow::FNodeFactory::IsNodeExperimental(DataflowNode->GetType()))
			{
				ErrorMsg = FString(TEXT("Experimental"));
				ErrorColor = CExperimentalColor;
				return;
			}
		}
	}
}

FReply SDataflowEdNode::OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetModifierKeys().IsControlDown())
	{
		if (GraphNode)
		{
			if (UDataflowEdNode* DataflowNode = Cast<UDataflowEdNode>(GraphNode))
			{
				if (TSharedPtr<UE::Dataflow::FGraph> Graph = DataflowNode->GetDataflowGraph())
				{
					if (TSharedPtr<FDataflowNode> Node = Graph->FindBaseNode(DataflowNode->GetDataflowNodeGuid()))
					{
						if (FSourceCodeNavigation::CanNavigateToStruct(Node->TypedScriptStruct()))
						{
							FSourceCodeNavigation::NavigateToStruct(Node->TypedScriptStruct());
						}
					}
				}
			}
		}
	}
	return Super::OnMouseButtonDoubleClick(InMyGeometry, InMouseEvent);
}

void SDataflowEdNode::AddReferencedObjects(FReferenceCollector& Collector)
{
	if (DataflowGraphNode)
	{
		Collector.AddReferencedObject(DataflowGraphNode);
		if (TSharedPtr<FDataflowNode> DataflowNode = DataflowGraphNode->GetDataflowNode())
		{
			Collector.AddPropertyReferences(DataflowNode->TypedScriptStruct(), DataflowNode.Get());
		}
	}
}

void SDataflowEdNode::CreateOutputSideAddButton(TSharedPtr<SVerticalBox> OutputBox)
{
	if (DataflowGraphNode)
	{
		if (TSharedPtr<FDataflowNode> DataflowNode = DataflowGraphNode->GetDataflowNode())
		{
			if (DataflowNode->CanAddPin())
			{
				TSharedRef<SWidget> AddPinButton = AddPinButtonContent(
					LOCTEXT("AddPinButton_Text", "Add Pin"),
					LOCTEXT("AddPinButton_Tooltip", "Add an optional input pin"),
					true
				);

				const FMargin AddPinPadding = Settings->GetOutputPinPadding();

				OutputBox->AddSlot()
					.AutoHeight()
					.VAlign(VAlign_Center)
					.Padding(AddPinPadding)
					[
						AddPinButton
					];
			}
		}
	}
}

void SDataflowEdNode::CreateInputSideAddButton(TSharedPtr<SVerticalBox> InputBox)
{
	if (DataflowGraphNode)
	{
		if (TSharedPtr<FDataflowNode> DataflowNode = DataflowGraphNode->GetDataflowNode())
		{
			if (DataflowNode->HasHideableInputs())
			{
				TSharedRef<SWidget> ShowHideInputsButton = AddPinButtonContent(
					LOCTEXT("ShowHideInputsButton_Text", "Show/Hide Inputs"),
					LOCTEXT("ShowHideInputsButton_Tooltip", "Show/Hide input pins."),
					false
				);

				// override the on clicked function
				if (ShowHideInputsButton->GetWidgetClass().GetWidgetType() == SButton::StaticWidgetClass().GetWidgetType())
				{
					TSharedRef<SButton> TypedButtonWidget = StaticCastSharedRef<SButton>(ShowHideInputsButton);
					TypedButtonWidget->SetOnClicked(FOnClicked::CreateSP(this, &SDataflowEdNode::OnShowHideInputs));
				}

				const FMargin AddPinPadding = Settings->GetInputPinPadding();

				InputBox->AddSlot()
					.AutoHeight()
					.VAlign(VAlign_Center)
					.Padding(AddPinPadding)
					[
						ShowHideInputsButton
					];
			}
		}
	}
}

FReply SDataflowEdNode::OnAddPin()
{
	if (DataflowGraphNode)
	{
		if (TSharedPtr<FDataflowNode> DataflowNode = DataflowGraphNode->GetDataflowNode())
		{
			if (DataflowNode->CanAddPin())
			{
				DataflowGraphNode->AddOptionPin();
			}
		}
	}
	return FReply::Handled();
}

FReply SDataflowEdNode::OnShowHideInputs()
{
	if (DataflowGraphNode)
	{
		FMenuBuilder MenuBuilder(false, nullptr);
		if (TSharedPtr<FDataflowNode> DataflowNode = DataflowGraphNode->GetDataflowNode())
		{
			if (DataflowNode->HasHideableInputs())
			{
				MenuBuilder.AddMenuEntry(LOCTEXT("HideAllInputs", "Hide all"), LOCTEXT("HideAllInputsTooltip", "Hide all hideable input pins"), FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateUObject(DataflowGraphNode, &UDataflowEdNode::HideAllInputPins)));
				MenuBuilder.AddMenuEntry(LOCTEXT("UnhideAllInputs", "Show all"), LOCTEXT("UnhideAllInputsTooltip", "Show all hideable input pins"), FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateUObject(DataflowGraphNode, &UDataflowEdNode::ShowAllInputPins)));


				TArray<FDataflowInput*> Inputs = DataflowNode->GetInputs();
				for (FDataflowInput* Input : Inputs)
				{
					if (Input->GetCanHidePin())
					{
						MenuBuilder.AddMenuEntry(FText::FromName(Input->GetName()), LOCTEXT("UnhidePinTooltip", "Show/Hide pin"), FSlateIcon(),
							FUIAction(
								FExecuteAction::CreateUObject(DataflowGraphNode, &UDataflowEdNode::ToggleHideInputPin, Input->GetName()),
								FCanExecuteAction::CreateUObject(DataflowGraphNode, &UDataflowEdNode::CanToggleHideInputPin, Input->GetName()),
								FIsActionChecked::CreateUObject(DataflowGraphNode, &UDataflowEdNode::IsInputPinShown, Input->GetName())),
							NAME_None, EUserInterfaceActionType::ToggleButton);
					}
				}
			}
		}
		FSlateApplication::Get().PushMenu(AsShared(),
			FWidgetPath(),
			MenuBuilder.MakeWidget(),
			FSlateApplication::Get().GetCursorPos(),
			FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu)
		);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

EVisibility SDataflowEdNode::IsAddPinButtonVisible() const
{
	EVisibility Visibility = Super::IsAddPinButtonVisible();
	if (Visibility == EVisibility::Collapsed)
	{
		return Visibility;
	}

	if (DataflowGraphNode)
	{
		if (const TSharedPtr<FDataflowNode> DataflowNode = DataflowGraphNode->GetDataflowNode())
		{
			if (DataflowNode->HasHideableInputs() || DataflowNode->CanAddPin())
			{
				return Visibility;
			}
		}
	}

	return EVisibility::Collapsed;
}

void SDataflowEdNode::CopyDataflowNodeSettings(TSharedPtr<FDataflowNode> SourceDataflowNode, TSharedPtr<FDataflowNode> TargetDataflowNode)
{
	using namespace UE::Transaction;
	FSerializedObject SerializationObject;

	FSerializedObjectDataWriter ArWriter(SerializationObject);
	SourceDataflowNode->SerializeInternal(ArWriter);

	FSerializedObjectDataReader ArReader(SerializationObject);
	TargetDataflowNode->SerializeInternal(ArReader);
}

#undef LOCTEXT_NAMESPACE

