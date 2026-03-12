// Copyright Epic Games, Inc. All Rights Reserved.

#include "Views/SSignalFlowGraph.h"

#include "AudioInsightsStyle.h"
#include "AudioInsightsUtils.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Internationalization/Text.h"
#include "Messages/SignalFlowTraceMessages.h"
#include "Settings/SignalFlowSettings.h"
#include "Styling/StyleColors.h"
#include "Views/SignalFlowNodes.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#if WITH_EDITOR
#include "Framework/Application/IMenu.h"
#include "Framework/Application/MenuStack.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#endif // WITH_EDITOR

#if MUTE_SOLO_ENABLED
#include "Audio/AudioDebug.h"
#endif // MUTE_SOLO_ENABLED

#define LOCTEXT_NAMESPACE "AudioInsights"

namespace UE::Audio::Insights
{
	namespace SSignalFlowGraphStyle
	{
		constexpr float NodeMaxWidth = 256.0f;

		constexpr float NodeRoundedBrushRadius = 12.0f;

		constexpr float SplineRadiusFlowingForwards = 80.0f;
		constexpr float SplineRadiusFlowingBackwards = 600.0f;
		constexpr float SplineThicknessScalarMin = 1.0f;
		constexpr float SplineThicknessDefault = 1.5f;
		constexpr float SplineAnimatedWireThickness = 3.0f;
		constexpr float SplineThicknessMin = 1.0f;
		constexpr float SplineAnimPointsPerUnit = 0.2f;

		constexpr float SelectedNodeBorderThickness = 3.0f;
		constexpr float NodeBorderThickness = 2.0f;

		constexpr float NodeBorderPadding = 12.0f;
		constexpr float NodeDetailVerticalPadding = 8.0f;
		constexpr float NodeDetailIndentationPadding = 20.0f;
		constexpr float LargeBetweenNodesPadding = 48.0f;
		constexpr float SmallBetweenNodePadding = 8.0f;

		constexpr float SendLabelVerticalWidth = 20.0f;
		constexpr float SendLabelPadding = 8.0f;

		constexpr float AnimationSpeed = 15.0f;
		constexpr float DefaultZoomScale = 1.0f;
		constexpr float ZoomStepFactor = 0.1f;
		constexpr float MinZoomScale = 0.5f;
		constexpr float MaxZoomScale = 2.0f;
		constexpr float ScrollAnimInRangeThreshold = (1.e-2f);

		const FSlateRoundedBoxBrush& GetNodeRoundedBoxBrush()
		{
			static const FSlateRoundedBoxBrush RoundedBoxBrush(FLinearColor::White, NodeRoundedBrushRadius);
			return RoundedBoxBrush;
		}

		float GetNodeMaxHeight(const int32 NumParamsVisible, const bool bShowNodeDetails)
		{
			constexpr float NodeMaxHeight = 50.0f;
			constexpr float NodeDetailsRowHeight = 24.0f;

			return bShowNodeDetails ? NodeMaxHeight + (NodeDetailsRowHeight * NumParamsVisible) : NodeMaxHeight;
		}

		FSlateColor GetNodeAccentColor(const ESignalFlowEntryType NodeType)
		{
			switch (NodeType)
			{
				case ESignalFlowEntryType::SoundSource:
					return FStyleColors::AccentBlue;
				case ESignalFlowEntryType::AudioBus:
					return FStyleColors::AccentYellow;
				case ESignalFlowEntryType::Submix:
					return FStyleColors::AccentGreen;
				case ESignalFlowEntryType::OwnerObject:
				case ESignalFlowEntryType::AudioDevice:
				default:
					return FStyleColors::Foreground;
			}
		}

		FLinearColor GetConnectionColor(const float AmplitudeValue, const float WireSplineAmplitudePowerFactor, const bool bIsSourceBusConnection)
		{
			if (bIsSourceBusConnection)
			{
				constexpr float MaxAlpha = 0.5f;
				return FLinearColor::LerpUsingHSV(FStyleColors::White25.GetSpecifiedColor(), GetNodeAccentColor(ESignalFlowEntryType::SoundSource).GetSpecifiedColor().CopyWithNewOpacity(MaxAlpha), FMath::Pow(AmplitudeValue, WireSplineAmplitudePowerFactor));
			}

			return FLinearColor::LerpUsingHSV(FStyleColors::Hover.GetSpecifiedColor(), FStyleColors::AccentWhite.GetSpecifiedColor(), FMath::Pow(AmplitudeValue, WireSplineAmplitudePowerFactor));
		}

		FVector2d GetSplineStartDirection(const EOrientation Orientation, const bool bIsSourceBusConnection)
		{
			const float SplineRadius = bIsSourceBusConnection ? SplineRadiusFlowingBackwards : SplineRadiusFlowingForwards;
			return Orientation == EOrientation::Orient_Horizontal ? FVector2d{ SplineRadius, 0.0f } : FVector2d{ 0.0f, SplineRadius };
		}

		FVector2d GetSplineEndDirection(const EOrientation Orientation, const bool bIsSourceBusConnection)
		{
			const float SplineRadius = bIsSourceBusConnection ?  SplineRadiusFlowingBackwards : SplineRadiusFlowingForwards;
			return Orientation == EOrientation::Orient_Horizontal ? FVector2d{ SplineRadius, 0.0f } : FVector2d{ 0.0f, SplineRadius };
		}

		TOptional<float> GetNodeDetailParamValue(const TSharedPtr<FSignalFlowDashboardEntry>& Entry, const ESignalFlowNodeDetailParam ParamType)
		{
			if (!Entry.IsValid())
			{
				return NullOpt;
			}

			switch (ParamType)
			{
				case ESignalFlowNodeDetailParam::Amplitude:
					return Entry->Amplitude;

				case ESignalFlowNodeDetailParam::Volume:
					return Entry->Volume;

				case ESignalFlowNodeDetailParam::Pitch:
					return Entry->Pitch;

				case ESignalFlowNodeDetailParam::LPFFreq:
					return Entry->LPFFreq;

				case ESignalFlowNodeDetailParam::HPFFreq:
					return Entry->HPFFreq;

				case ESignalFlowNodeDetailParam::Priority:
					return Entry->Priority;

				case ESignalFlowNodeDetailParam::Distance:
					return Entry->Distance;

				case ESignalFlowNodeDetailParam::Attenuation:
					return Entry->Attenuation;

				case ESignalFlowNodeDetailParam::RelativeRenderCost:
					return Entry->RelativeRenderCost;

				default:
					ensureMsgf(false, TEXT("Unrecognized ESignalFlowNodeDetailParam value"));
					break;
			}

			return NullOpt;
		}

		FSlateColor GetNodeDetailParamColor(const ESignalFlowNodeDetailParam ParamType)
		{
			switch (ParamType)
			{
				case ESignalFlowNodeDetailParam::Amplitude:
					return FStyleColors::AccentGreen;

				case ESignalFlowNodeDetailParam::Volume:
					return FStyleColors::AccentYellow;

				case ESignalFlowNodeDetailParam::Pitch:
					return FStyleColors::AccentOrange;

				case ESignalFlowNodeDetailParam::LPFFreq:
					return FStyleColors::AccentBrown;

				case ESignalFlowNodeDetailParam::HPFFreq:
					return FStyleColors::AccentRed;

				case ESignalFlowNodeDetailParam::Priority:
					return FStyleColors::AccentPink;

				case ESignalFlowNodeDetailParam::Distance:
					return FStyleColors::AccentPurple;

				case ESignalFlowNodeDetailParam::Attenuation:
					return FStyleColors::AccentBlue;

				case ESignalFlowNodeDetailParam::RelativeRenderCost:
					return FStyleColors::AccentGray;

				default:
					ensureMsgf(false, TEXT("Unrecognized ESignalFlowNodeDetailParam value"));
					break;
			}

			return FStyleColors::White;
		}

		FText GetNodeDetailDisplayName(const ESignalFlowNodeDetailParam ParamType)
		{
			switch (ParamType)
			{
				case ESignalFlowNodeDetailParam::Amplitude:
					return LOCTEXT("SignalFlowGraph_NodeDetails_Amplitude", "Amp (peak): {0}");

				case ESignalFlowNodeDetailParam::Volume:
					return LOCTEXT("SignalFlowGraph_NodeDetails_Volume", "Volume: {0}");

				case ESignalFlowNodeDetailParam::Pitch:
					return LOCTEXT("SignalFlowGraph_NodeDetails_Pitch", "Pitch: {0}");

				case ESignalFlowNodeDetailParam::LPFFreq:
					return LOCTEXT("SignalFlowGraph_NodeDetails_LPFFreq", "LPF Freq (Hz): {0}");

				case ESignalFlowNodeDetailParam::HPFFreq:
					return LOCTEXT("SignalFlowGraph_NodeDetails_HPFFreq", "HPF Freq (Hz): {0}");

				case ESignalFlowNodeDetailParam::Priority:
					return LOCTEXT("SignalFlowGraph_NodeDetails_Priority", "Priority: {0}");

				case ESignalFlowNodeDetailParam::Distance:
					return LOCTEXT("SignalFlowGraph_NodeDetails_Distance", "Distance: {0}");

				case ESignalFlowNodeDetailParam::Attenuation:
					return LOCTEXT("SignalFlowGraph_NodeDetails_Attenuation", "Distance/Occlusion: {0}");

				case ESignalFlowNodeDetailParam::RelativeRenderCost:
					return LOCTEXT("SignalFlowGraph_NodeDetails_RekativeRenderCost", "Rel. Render Cost: {0}");

				default:
					ensureMsgf(false, TEXT("Unrecognized ESignalFlowNodeDetailParam value"));
					break;
			}

			return FText::GetEmpty();
		}

		const FNumberFormattingOptions* GetNodeDetailNumberFormat(const ESignalFlowNodeDetailParam ParamType)
		{
			switch (ParamType)
			{
				case ESignalFlowNodeDetailParam::Amplitude:
					return FSlateStyle::Get().GetLinearAmplitudeFloatFormat();

				case ESignalFlowNodeDetailParam::Volume:
					return FSlateStyle::Get().GetLinearVolumeFloatFormat();

				case ESignalFlowNodeDetailParam::Pitch:
					return FSlateStyle::Get().GetPitchFloatFormat();

				case ESignalFlowNodeDetailParam::LPFFreq:
					return FSlateStyle::Get().GetFreqFloatFormat();

				case ESignalFlowNodeDetailParam::HPFFreq:
					return FSlateStyle::Get().GetFreqFloatFormat();

				case ESignalFlowNodeDetailParam::Priority:
					return FSlateStyle::Get().GetLinearVolumeFloatFormat();

				case ESignalFlowNodeDetailParam::Distance:
					return FSlateStyle::Get().GetDefaultFloatFormat();

				case ESignalFlowNodeDetailParam::Attenuation:
					return FSlateStyle::Get().GetLinearVolumeFloatFormat();

				case ESignalFlowNodeDetailParam::RelativeRenderCost:
					return FSlateStyle::Get().GetRelativeRenderCostFormat();

				default:
					ensureMsgf(false, TEXT("Unrecognized ESignalFlowNodeDetailParam value"));
					break;
			}

			return FSlateStyle::Get().GetDefaultFloatFormat();
		}
	}

	void SSignalFlowGraphNode::Construct(const SSignalFlowGraphNode::FArguments& InArgs)
	{
		using namespace SSignalFlowGraphStyle;

		Entry = InArgs._Entry;
		NodeDetailFilterSettings = InArgs._NodeDetailFilterSettings;
		PositionInGraph = InArgs._PositionInGraph;
		XPos = InArgs._XPos;
		YPos = InArgs._YPos;
		ZoomScaleFactor = InArgs._ZoomScaleFactor;
		IsSelected = InArgs._IsSelected;
		ShowNodeDetails = InArgs._ShowNodeDetails;
		DisplayAmpPeakInDb = InArgs._DisplayAmpPeakInDb;
		GraphOrientation = InArgs._GraphOrientation;
		OnNodeSelected = InArgs._OnNodeSelected;

#if WITH_EDITOR
		OnOpenContextMenu = InArgs._OnOpenContextMenu;
		GraphIsDraggingToMove = InArgs._GraphIsDraggingToMove;
#endif // WITH_EDITOR

		if (!Entry.IsValid())
		{
			return;
		}

		NodeEntryKey = Entry->GetSignalFlowEntryKey();

#if MUTE_SOLO_ENABLED
		const FSoftObjectPath AssetPath(Entry->Name);
		if (AssetPath.IsValid())
		{
			AssetString = AssetPath.GetAssetName();
			AssetFName = AssetPath.GetAssetFName();
		}
		else
		{
			AssetString = Entry->Name;
			AssetFName = FName(Entry->Name);
		}
#endif // MUTE_SOLO_ENABLED

		ChildSlot
		[
			SAssignNew(SelectedNodeBorder, SBorder)
			.BorderImage(&GetNodeRoundedBoxBrush())
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.BorderBackgroundColor_Lambda([this]()
			{
				return IsSelected.IsBound() && IsSelected.Get() ? FStyleColors::AccentOrange.GetSpecifiedColor() : FLinearColor::Transparent;
			})
			.Padding(SelectedNodeBorderThickness)
			[
				SAssignNew(NodeBorder, SBorder)
				.BorderImage(&GetNodeRoundedBoxBrush())
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				.BorderBackgroundColor(GetNodeAccentColor(NodeEntryKey.EntryType))
				.Padding(NodeBorderThickness)
				.Content()
				[
					SNew(SBorder)
					.BorderImage(&GetNodeRoundedBoxBrush())
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Fill)
					.BorderBackgroundColor_Lambda([this]()
					{
						return (IsSelected.IsBound() && IsSelected.Get()) ? FStyleColors::Header : FStyleColors::Panel;
					})
					.Padding(0.0f, NodeBorderPadding, 0.0f, NodeBorderPadding)
					.Content()
					[
						SNew(SVerticalBox)

						+ SVerticalBox::Slot()
						.Padding(NodeBorderPadding, 0.0f, NodeBorderPadding, 0.0f)
						.AutoHeight()
						[
							CreateNodeName(InArgs)
						]

						+ SVerticalBox::Slot()
						.Padding(NodeBorderPadding + NodeDetailIndentationPadding, 0.0f, 0.0f, 0.0f)
						.AutoHeight()
						[
							SNew(SHorizontalBox)

							+ SHorizontalBox::Slot()
							.FillWidth(1.0f)
							[
								CreateNodeDetails()
							]

							+ SHorizontalBox::Slot()
							.HAlign(HAlign_Right)
							.VAlign(VAlign_Top)
							.AutoWidth()
							[
								// In vertical mode, we want to ensure that we maintain padding on the RHS of the node when node details is on
								// We do this by drawing a box with no content inside.
								// In horizontal mode, this is replaced by SendLevelsVerticalBox, which is flush to the RHS
								SNew(SVerticalBox)
								.Visibility_Lambda([this]()
								{
									return GraphOrientation.Get() == EOrientation::Orient_Vertical && ShowNodeDetails.Get()
																									? EVisibility::Visible
																									: EVisibility::Collapsed;
								})

								+ SVerticalBox::Slot()
								[
									SNew(SBox)
									.WidthOverride(NodeBorderPadding)
								]
							]

							+ SHorizontalBox::Slot()
							.HAlign(HAlign_Right)
							.VAlign(VAlign_Top)
							.AutoWidth()
							[
								CreateSendOutputsVerticalContainer()
							]
						]

						+ SVerticalBox::Slot()
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Bottom)
						.AutoHeight()
						[
							CreateSendOutputsHorizontalContainer()
						]
					]
				]
			]
		];
	}

	FReply SSignalFlowGraphNode::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			if (Entry.IsValid())
			{
				OnNodeSelected.ExecuteIfBound(IsSelected.IsBound() && IsSelected.Get() ? nullptr : Entry);
			}

			return FReply::Handled();
		}
		else
		{
			return SCompoundWidget::OnMouseButtonDown(MyGeometry, MouseEvent);
		}
	}

#if WITH_EDITOR
	FReply SSignalFlowGraphNode::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
		{
			if (Entry.IsValid() && !GraphIsDraggingToMove.Get())
			{
				const TObjectPtr<UObject> ObjectPtr = Entry->GetObject();
				if (ObjectPtr && ObjectPtr->IsAsset())
				{
					OnOpenContextMenu.ExecuteIfBound(MouseEvent, Entry);
					return FReply::Handled();
				}
			}
		}

		return SCompoundWidget::OnMouseButtonUp(MyGeometry, MouseEvent);
	}
#endif // WITH_EDITOR

	FVector2D SSignalFlowGraphNode::ComputeDesiredSize(float InLayoutScaleMultiplier) const
	{
		using namespace SSignalFlowGraphStyle;

		int32 NumParamsVisible = 0;
		if (NodeDetailFilterSettings)
		{
			if (bNodeDetailsAreExpanded)
			{
				const TSet<ESignalFlowNodeDetailParam> IgnoredParams { ESignalFlowNodeDetailParam::SendOutputVolume };
				NumParamsVisible = NodeDetailFilterSettings->GetNumVisibleParams(IgnoredParams);
			}
			// We always show amplitude if the node is collapsed
			else if (Entry.IsValid() && Entry->Amplitude.IsSet())
			{
				NumParamsVisible = 1;
			}
		}

		const int32 NumOutputPinsShowing = SendLabels.Num();
		const FVector2D Size = SCompoundWidget::ComputeDesiredSize(InLayoutScaleMultiplier);

		if (GraphOrientation.Get() == EOrientation::Orient_Horizontal)
		{
			const int32 MaxNumParamRows = FMath::Max(NumParamsVisible, NumOutputPinsShowing);

			const FVector2D ClampedSize = { FMath::Min(Size.X, NodeMaxWidth), FMath::Min(Size.Y, GetNodeMaxHeight(MaxNumParamRows, ShowNodeDetails.Get())) };
			return ClampedSize;
		}
		else
		{
			const float PinSectionWidth = SendLevelsHorizontalBox.IsValid() ? SendLevelsHorizontalBox->GetDesiredSize().X : 0.0f;
			const float OutputPinSectionHeight = SendLevelsHorizontalBox.IsValid() ? SendLevelsHorizontalBox->GetDesiredSize().Y : 0.0f;

			// Make sure Max width/height calculations account for the bottom output pin row
			const float ScaledMaxWidth = FMath::Max(NodeMaxWidth, PinSectionWidth);
			const float TotalMaxHeight = GetNodeMaxHeight(NumParamsVisible, ShowNodeDetails.Get()) + OutputPinSectionHeight;

			const FVector2D ClampedSize = { FMath::Min(Size.X, ScaledMaxWidth), FMath::Min(Size.Y, TotalMaxHeight) };
			return ClampedSize;
		}
	}

	FVector2D SSignalFlowGraphNode::GetLocalInputPos() const
	{
		using namespace SSignalFlowGraphStyle;

		const FVector2D Size = GetDesiredSize();

		if (GraphOrientation.IsBound() && GraphOrientation.Get() == EOrientation::Orient_Horizontal)
		{
			// Input pos = left center of node
			return FVector2D{ CachedPositionInGraph.X + SelectedNodeBorderThickness, CachedPositionInGraph.Y + (Size.Y * 0.5f) } * ZoomScaleFactor.Get();
		}
		else
		{
			// Input pos = top center of node
			return FVector2D{ CachedPositionInGraph.X + (Size.X * 0.5f), CachedPositionInGraph.Y + SelectedNodeBorderThickness } * ZoomScaleFactor.Get();
		}
	}
	
	FVector2D SSignalFlowGraphNode::GetLocalCenteredOutputPos() const
	{
		using namespace SSignalFlowGraphStyle;

		const FVector2D Size = GetDesiredSize();

		if (GraphOrientation.IsBound() && GraphOrientation.Get() == EOrientation::Orient_Horizontal)
		{
			// Out pos = right center of node
			return FVector2D{ CachedPositionInGraph.X + Size.X - SelectedNodeBorderThickness, CachedPositionInGraph.Y + (Size.Y / 2.0f) } * ZoomScaleFactor.Get();
		}
		else
		{
			// Output pos = bottom center of node
			return FVector2D{ CachedPositionInGraph.X + (Size.X / 2.0f), CachedPositionInGraph.Y + Size.Y - SelectedNodeBorderThickness } * ZoomScaleFactor.Get();
		}
	}

	FVector2D SSignalFlowGraphNode::GetLocalSendLabelPos(const FSignalFlowEntryKey& ReceiverEntryKey, const int32 LabelIndex) const
	{
		using namespace SSignalFlowGraphStyle;

		const FVector2D OutputPos = GetLocalCenteredOutputPos();
		if (!NodeLabelHorizontalBox.IsValid() || !SendLabelsAreVisible())
		{
			return OutputPos;
		}

		const TSharedRef<SSignalFlowGraphSendLabel>* SendLabelWidget = SendLabels.Find(ReceiverEntryKey);
		if (SendLabelWidget == nullptr)
		{
			return OutputPos;
		}

		constexpr float BorderThicknessYOffset = (SelectedNodeBorderThickness * 0.5f) + (NodeBorderThickness * 0.5f);

		const FVector2D SendLabelWidgetSize = (*SendLabelWidget)->GetDesiredSize();

		float XPosInGraph;
		float YPosInGraph;

		if (GraphOrientation.Get() == EOrientation::Orient_Horizontal)
		{
			XPosInGraph = OutputPos.X;

			const float NodeLabelHeight = NodeLabelHorizontalBox->GetDesiredSize().Y + NodeBorderPadding;
			const float YOffsetToLabelArea = CachedPositionInGraph.Y + BorderThicknessYOffset + NodeLabelHeight;
			const float YOffsetInLabelList = ((SendLabelWidgetSize.Y + NodeDetailVerticalPadding) * LabelIndex) + NodeDetailVerticalPadding;
			const float HalfLabelHeight = (SendLabelWidgetSize.Y * 0.5f);

			YPosInGraph = (YOffsetToLabelArea + YOffsetInLabelList + HalfLabelHeight) * ZoomScaleFactor.Get();
		}
		else
		{
			YPosInGraph = OutputPos.Y;

			const float SendLabelWidth = SendLabelWidgetSize.X + SendLabelPadding;
			const float XOffset = (SendLabelWidth * (LabelIndex + 1)) - ((SendLabelWidth * SendLabels.Num()) * 0.5f) - (SendLabelWidth * 0.5f);
			XPosInGraph = OutputPos.X + (XOffset * ZoomScaleFactor.Get());
		}

		const FVector2D SendLabelPosition(XPosInGraph, YPosInGraph);
		return SendLabelPosition;
	}

	int32 SSignalFlowGraphNode::GetNumSendLabels() const
	{
		return SendLabels.Num();
	}

	void SSignalFlowGraphNode::UpdateNodeLayout()
	{
		using namespace SSignalFlowGraphStyle;

		// Ensure border thickness does not get scaled to avoid rendering artifacts
		if (SelectedNodeBorder.IsValid())
		{
			SelectedNodeBorder->SetPadding(SelectedNodeBorderThickness / ZoomScaleFactor.Get());
		}

		if (NodeBorder.IsValid())
		{
			NodeBorder->SetPadding(NodeBorderThickness / ZoomScaleFactor.Get());
		}

		// Update the node's position in the graph
		CachedPositionInGraph = PositionInGraph.Get();
	}

	FVector2D SSignalFlowGraphNode::GetCachedPositionInGraph() const
	{
		return CachedPositionInGraph;
	}

	void SSignalFlowGraphNode::SetSendLabelWidgets(const TArray<FSignalFlowEntryKey>& ReceiverEntryKeys)
	{
		for (const FSignalFlowEntryKey& ReceiverKey : ReceiverEntryKeys)
		{
			AddSendLabelWidget(ReceiverKey);
		}

		for (auto Itr = SendLabels.CreateIterator(); Itr; ++Itr)
		{
			if (!ReceiverEntryKeys.Contains(Itr->Key))
			{
				if (SendLevelsVerticalBox.IsValid())
				{
					SendLevelsVerticalBox->RemoveSlot(Itr->Value);
				}

				if (SendLevelsHorizontalBox.IsValid())
				{
					SendLevelsHorizontalBox->RemoveSlot(Itr->Value);
				}

				Itr.RemoveCurrent();
			}
		}
	}

	void SSignalFlowGraphNode::AddSendLabelWidget(const FSignalFlowEntryKey& ReceiverEntryKey)
	{
		using namespace SSignalFlowGraphStyle;

		if (!SendLevelsVerticalBox.IsValid() || !SendLevelsHorizontalBox.IsValid() || SendLabels.Contains(ReceiverEntryKey))
		{
			return;
		}

		TSharedPtr<SSignalFlowGraphSendLabel> SendLabelWidget = SNew(SSignalFlowGraphSendLabel)
			.PixelSnappingMethod(EWidgetPixelSnapping::SnapToPixel)
			.ToolTipText(LOCTEXT("SignalFlowGraph_NodeDetails_SendLabelTooltip", "Send Output Volume"))
			.ReceiverEntryType(ReceiverEntryKey.EntryType)
			.SendLevel_Lambda([this, ReceiverEntryKey]() -> TOptional<float>
			{
				if (Entry.IsValid())
				{
					const FSignalFlowOutputData* SendInfo = Entry->Outputs.Find(ReceiverEntryKey);
					if (SendInfo && SendInfo->SendLevel.IsSet())
					{
						return SendInfo->SendLevel;
					}
					else if (Entry->LinkedSoundSources.Contains(ReceiverEntryKey))
					{
						// Source buses always have a send value of 1.0
						return 1.0f;
					}
				}

				return NullOpt;
			})
			.GraphOrientation(GraphOrientation)
			.ZoomScaleFactor(ZoomScaleFactor);

		SendLabels.Add(ReceiverEntryKey, SendLabelWidget.ToSharedRef());

		SendLevelsVerticalBox->AddSlot()
		.Padding(SendLabelPadding, NodeDetailVerticalPadding, 0.0f, 0.0f)
		.VAlign(VAlign_Top)
		.HAlign(HAlign_Right)
		[
			SendLabelWidget.ToSharedRef()
		];

		SendLevelsHorizontalBox->AddSlot()
		.Padding(SendLabelPadding * 0.5f, NodeDetailVerticalPadding, SendLabelPadding * 0.5f, 0.0f)
		.VAlign(VAlign_Center)
		.HAlign(HAlign_Center)
		[
			SendLabelWidget.ToSharedRef()
		];
	}

	void SSignalFlowGraphNode::RemoveSendLabelWidget(const FSignalFlowEntryKey& ReceiverEntryKey)
	{
		TSharedRef<SSignalFlowGraphSendLabel>* SendLabelWidget = SendLabels.Find(ReceiverEntryKey);
		if (SendLabelWidget == nullptr)
		{
			return;
		}

		if (SendLevelsVerticalBox.IsValid())
		{
			SendLevelsVerticalBox->RemoveSlot(*SendLabelWidget);
		}

		if (SendLevelsHorizontalBox.IsValid())
		{
			SendLevelsHorizontalBox->RemoveSlot(*SendLabelWidget);
		}

		SendLabels.Remove(ReceiverEntryKey);
	}

	bool SSignalFlowGraphNode::ContainsSendLabel(const FSignalFlowEntryKey& ReceiverEntryKey) const
	{
		return SendLabels.Contains(ReceiverEntryKey);
	}

	TSharedRef<SHorizontalBox> SSignalFlowGraphNode::CreateNodeName(const SSignalFlowGraphNode::FArguments& InArgs)
	{
		using namespace SSignalFlowGraphStyle;

		return SAssignNew(NodeLabelHorizontalBox, SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SImage)
				.Image(FSlateStyle::Get().CreateIcon(InArgs._Entry->IconName).GetIcon())
				.ToolTipText(InArgs._DisplayName)
				.ColorAndOpacity(GetNodeAccentColor(NodeEntryKey.EntryType))
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNew(STextBlock)
				.Text(InArgs._DisplayName)
				.ToolTipText(InArgs._DisplayName)
				.Justification(ETextJustify::Left)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Clipping(EWidgetClipping::ClipToBounds)
			]

#if MUTE_SOLO_ENABLED
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SCheckBox)
				.Style(&FSlateStyle::Get().GetWidgetStyle<FCheckBoxStyle>("SoundDashboard.MuteSoloButton"))
				.Visibility_Lambda([this]()
				{
					return IsMuteSoloAvailableForNode() ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.IsChecked(ECheckBoxState::Unchecked)
				.OnCheckStateChanged_Lambda([this](ECheckBoxState)
				{
					ToggleMute();
				})
				[
					SNew(SImage)
					.Image(FSlateStyle::Get().CreateIcon("AudioInsights.Icon.SoundDashboard.Mute").GetIcon())
					.ToolTipText(LOCTEXT("SignalFlowGraph_MuteNode", "Mute this node.\nMute will apply to all instances of an asset."))
					.ColorAndOpacity_Lambda([this]()
					{
						return GetMuteSoloState().bIsMuted ? FStyleColors::Foreground : FStyleColors::White25;
					})
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SCheckBox)
				.Style(&FSlateStyle::Get().GetWidgetStyle<FCheckBoxStyle>("SoundDashboard.MuteSoloButton"))
				.Visibility_Lambda([this]()
				{
					return IsMuteSoloAvailableForNode() ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.IsChecked(ECheckBoxState::Unchecked)
				.OnCheckStateChanged_Lambda([this](ECheckBoxState)
				{
					ToggleSolo();
				})
				[
					SNew(SImage)
					.Image(FSlateStyle::Get().CreateIcon("AudioInsights.Icon.SoundDashboard.Solo").GetIcon())
					.ToolTipText(LOCTEXT("SignalFlowGraph_SoloNode", "Solo this node.\nSolo will apply to all instances of an asset."))
					.ColorAndOpacity_Lambda([this]()
					{
						return GetMuteSoloState().bIsSoloed ? FStyleColors::Foreground : FStyleColors::White25;
					})
				]
			]
#endif // MUTE_SOLO_ENABLED
		
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.MinSize(12.0f)
			.MaxSize(12.0f)
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SCheckBox)
				.Style(&FSlateStyle::Get().GetWidgetStyle<FCheckBoxStyle>("AudioInsights.LeftExpandArrowToggle"))
				.Visibility_Lambda([this]()
				{ 
					return NodeDetailsExpanderArrowIsEnabled() ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.IsChecked_Lambda([this]()
				{
					return bNodeDetailsAreExpanded ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](const ECheckBoxState CheckboxState)
				{
					bNodeDetailsAreExpanded = CheckboxState == ECheckBoxState::Checked;
				})
			];
	}

	TSharedRef<SVerticalBox> SSignalFlowGraphNode::CreateNodeDetails() const
	{
		using namespace SSignalFlowGraphStyle;

		return SNew(SVerticalBox)
				.Visibility_Lambda([this]() { return ShowNodeDetails.Get() ? EVisibility::Visible : EVisibility::Collapsed; })

				+ SVerticalBox::Slot()
				.Padding(0.0f, NodeDetailVerticalPadding, 0.0f, 0.0f)
				.AutoHeight()
				[
					CreateNodeDetailsRow(ESignalFlowNodeDetailParam::Amplitude)
				]
			
				+ SVerticalBox::Slot()
				.Padding(0.0f, NodeDetailVerticalPadding, 0.0f, 0.0f)
				.AutoHeight()
				[
					CreateNodeDetailsRow(ESignalFlowNodeDetailParam::Volume)
				]

				+ SVerticalBox::Slot()
				.Padding(0.0f, NodeDetailVerticalPadding, 0.0f, 0.0f)
				.AutoHeight()
				[
					CreateNodeDetailsRow(ESignalFlowNodeDetailParam::Pitch)
				]

				+ SVerticalBox::Slot()
				.Padding(0.0f, NodeDetailVerticalPadding, 0.0f, 0.0f)
				.AutoHeight()
				[
					CreateNodeDetailsRow(ESignalFlowNodeDetailParam::LPFFreq)
				]
			
				+ SVerticalBox::Slot()
				.Padding(0.0f, NodeDetailVerticalPadding, 0.0f, 0.0f)
				.AutoHeight()
				[
					CreateNodeDetailsRow(ESignalFlowNodeDetailParam::HPFFreq)
				]

				+ SVerticalBox::Slot()
				.Padding(0.0f, NodeDetailVerticalPadding, 0.0f, 0.0f)
				.AutoHeight()
				[
					CreateNodeDetailsRow(ESignalFlowNodeDetailParam::Priority)
				]

				+ SVerticalBox::Slot()
				.Padding(0.0f, NodeDetailVerticalPadding, 0.0f, 0.0f)
				.AutoHeight()
				[
					CreateNodeDetailsRow(ESignalFlowNodeDetailParam::Distance)
				]

				+ SVerticalBox::Slot()
				.Padding(0.0f, NodeDetailVerticalPadding, 0.0f, 0.0f)
				.AutoHeight()
				[
					CreateNodeDetailsRow(ESignalFlowNodeDetailParam::Attenuation)
				]

				+ SVerticalBox::Slot()
				.Padding(0.0f, NodeDetailVerticalPadding, 0.0f, 0.0f)
				.AutoHeight()
				[
					CreateNodeDetailsRow(ESignalFlowNodeDetailParam::RelativeRenderCost)
				];
	}

	TSharedRef<SHorizontalBox> SSignalFlowGraphNode::CreateNodeDetailsRow(const ESignalFlowNodeDetailParam ParamType) const
	{
		using namespace SSignalFlowGraphStyle;

		return SNew(SHorizontalBox)
				.Visibility_Lambda([this, ParamType]()
				{
					const bool bParamIsFiltered = NodeDetailFilterSettings && NodeDetailFilterSettings->GetParameterIsVisible(ParamType);
					const bool bParamIsHiddenByExpander = !bNodeDetailsAreExpanded && ParamType != ESignalFlowNodeDetailParam::Amplitude;

					return bParamIsFiltered && !bParamIsHiddenByExpander && Entry.IsValid() && GetNodeDetailParamValue(Entry, ParamType).IsSet() ? EVisibility::Visible : EVisibility::Collapsed;
				})

				+ SHorizontalBox::Slot()
				.Padding(0.0f, 0.0f, 4.0f, 0.0f)
				.AutoWidth()
				[
					SNew(SImage)
					.Image(FSlateStyle::Get().CreateIcon("AudioInsights.Icon.SignalFlow.Pill").GetIcon())
					.ColorAndOpacity(GetNodeDetailParamColor(ParamType))
				]

				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(STextBlock)
					.Text_Lambda([this, ParamType]()
					{
						const TOptional<float> ParamValueOpt = GetNodeDetailParamValue(Entry, ParamType);
						if (!ParamValueOpt.IsSet())
						{
							return FText::GetEmpty();
						}

						if (ParamType == ESignalFlowNodeDetailParam::Amplitude && DisplayAmpPeakInDb.Get() == true)
						{
							return FText::Format(GetNodeDetailDisplayName(ParamType), AudioInsightsUtils::ConvertToDecibelsText(ParamValueOpt.GetValue()));
						}

						if (ParamType == ESignalFlowNodeDetailParam::Priority && SoundMessageUtils::IsPriorityValueSetToMax(ParamValueOpt.GetValue()))
						{
							return FText::Format(GetNodeDetailDisplayName(ParamType), LOCTEXT("SignalFlowGraph_NodeDetails_Max", "MAX"));
						}

						return FText::Format(GetNodeDetailDisplayName(ParamType), FText::AsNumber(ParamValueOpt.GetValue(), GetNodeDetailNumberFormat(ParamType)));
					})
					.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
					.Justification(ETextJustify::Left)
				];
	}

	TSharedRef<SVerticalBox> SSignalFlowGraphNode::CreateSendOutputsVerticalContainer()
	{
		SendLevelsVerticalBox = SNew(SVerticalBox)
								.Visibility_Lambda([this]()
								{
									return GraphOrientation.Get() == EOrientation::Orient_Horizontal && SendLabelsAreVisible() 
																	? EVisibility::Visible 
																	: EVisibility::Collapsed;
								});

		return SendLevelsVerticalBox.ToSharedRef();
	}

	TSharedRef<SHorizontalBox> SSignalFlowGraphNode::CreateSendOutputsHorizontalContainer()
	{
		SendLevelsHorizontalBox = SNew(SHorizontalBox)
									.Visibility_Lambda([this]()
									{
										return GraphOrientation.Get() == EOrientation::Orient_Vertical && SendLabelsAreVisible()
																	? EVisibility::Visible
																	: EVisibility::Collapsed;
									});

		return SendLevelsHorizontalBox.ToSharedRef();
	}

	bool SSignalFlowGraphNode::NodeDetailsExpanderArrowIsEnabled() const
	{
		using namespace SSignalFlowGraphStyle;

		// The expander arrow should only be visible if a parameter other than amplitude is visible on the node
		// This requires show node details to be switched on, the parameter filter to be enabled, and data to be available for that parameter
		if (!ShowNodeDetails.Get() || !Entry.IsValid() || NodeDetailFilterSettings == nullptr)
		{
			return false;
		}

		const int32 NumVisibleParams = NodeDetailFilterSettings->GetNumVisibleParams();
		if (NumVisibleParams <= 0)
		{
			return false;
		}

		if (NodeDetailFilterSettings->GetNumVisibleParams() == 1 && NodeDetailFilterSettings->GetParameterIsVisible(ESignalFlowNodeDetailParam::Amplitude))
		{
			return false;
		}
		
		const int32 NumFilters = static_cast<uint8>(ESignalFlowNodeDetailParam::MAX);
		for (uint8 FilterID = 0u; FilterID < NumFilters; ++FilterID)
		{
			const ESignalFlowNodeDetailParam Param = static_cast<ESignalFlowNodeDetailParam>(FilterID);
			if (Param == ESignalFlowNodeDetailParam::Amplitude)
			{
				continue;
			}

			if (Param == ESignalFlowNodeDetailParam::SendOutputVolume)
			{
				if (NodeDetailFilterSettings->GetParameterIsVisible(Param))
				{
					for (const auto& [OutputKey, SendInfo] : Entry->Outputs)
					{
						if (SendInfo.SendLevel.IsSet())
						{
							return true;
						}
					}
				}
			}
			else if (NodeDetailFilterSettings->GetParameterIsVisible(Param) && GetNodeDetailParamValue(Entry, Param).IsSet())
			{
				return true;
			}
		}

		return false;
	}

	bool SSignalFlowGraphNode::SendLabelsAreVisible() const
	{
		if (!ShowNodeDetails.Get() || SendLabels.IsEmpty())
		{
			return false;
		}

		const bool bParamIsFiltered = NodeDetailFilterSettings && NodeDetailFilterSettings->GetParameterIsVisible(ESignalFlowNodeDetailParam::SendOutputVolume);
		if (!bNodeDetailsAreExpanded || !bParamIsFiltered)
		{
			return false;
		}

		for (const auto& [ReceiverKey, Label] : SendLabels)
		{
			if (Label->ValueIsSet())
			{
				return true;
			}
		}

		return false;
	}

#if MUTE_SOLO_ENABLED
	void SSignalFlowGraphNode::ToggleMute()
	{
		if (FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
		{
			AudioDeviceManager->GetDebugger().ToggleMuteSoundWave(AssetFName);
		}
	}

	void SSignalFlowGraphNode::ToggleSolo()
	{
		if (FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
		{
			AudioDeviceManager->GetDebugger().ToggleSoloSoundWave(AssetFName);
		}
	}

	SSignalFlowGraphNode::FMuteSoloStates SSignalFlowGraphNode::GetMuteSoloState() const
	{
		FMuteSoloStates MuteSoloStates;
		if (Entry.IsValid())
		{
			if (FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
			{
				FString Reason;
				AudioDeviceManager->GetDebugger().QuerySoloMuteSoundWave(AssetString, MuteSoloStates.bIsSoloed, MuteSoloStates.bIsMuted, Reason);
			}
		}

		return MuteSoloStates;
	}

	bool SSignalFlowGraphNode::IsMuteSoloAvailableForNode() const
	{
		return NodeEntryKey.EntryType == ESignalFlowEntryType::SoundSource;
	}
#endif // MUTE_SOLO_ENABLED

	void SSignalFlowGraphSendLabel::Construct(const SSignalFlowGraphSendLabel::FArguments& InArgs)
	{
		using namespace SSignalFlowGraphStyle;

		SendLevel = InArgs._SendLevel;
		GraphOrientation = InArgs._GraphOrientation;
		ZoomScaleFactor = InArgs._ZoomScaleFactor;

		ChildSlot
		[
			SNew(SOverlay)

			// Horizontal flow label (text then icon)
			+ SOverlay::Slot()
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([this]()
				{
					return GraphOrientation.Get() == EOrientation::Orient_Horizontal && SendLevel.IsBound() && SendLevel.Get().IsSet() 
																												? EVisibility::Visible 
																												: EVisibility::Collapsed;
				})

				+ SHorizontalBox::Slot()
				.FillContentWidth(1.0f)
				.HAlign(HAlign_Right)
				.VAlign(VAlign_Center)
				[
					CreateOutputLabelText(InArgs._ToolTipText.Get())
				]

				+ SHorizontalBox::Slot()
				.FillContentWidth(1.0f)
				.HAlign(HAlign_Right)
				.VAlign(VAlign_Center)
				[
					CreatePinIconWidget(InArgs._ToolTipText.Get(), InArgs._ReceiverEntryType)
				]
			]

			// Vertical flow label (text above icon)
			+ SOverlay::Slot()
			[
				SNew(SVerticalBox)
				.Visibility_Lambda([this]()
				{
					return GraphOrientation.Get() == EOrientation::Orient_Vertical && SendLevel.IsBound() && SendLevel.Get().IsSet() 
																												? EVisibility::Visible 
																												: EVisibility::Collapsed;
				})

				+ SVerticalBox::Slot()
				.FillContentHeight(1.0f)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Bottom)
				[
					CreateOutputLabelText(InArgs._ToolTipText.Get())
				]

				+ SVerticalBox::Slot()
				.FillContentHeight(1.0f)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Bottom)
				[
					CreatePinIconWidget(InArgs._ToolTipText.Get(), InArgs._ReceiverEntryType)
				]
			]
		];
	}

	FVector2D SSignalFlowGraphSendLabel::ComputeDesiredSize(float InLayoutScaleMultiplier) const
	{
		using namespace SSignalFlowGraphStyle;

		const FVector2D Size = SCompoundWidget::ComputeDesiredSize(InLayoutScaleMultiplier);
		if (GraphOrientation.Get() == EOrientation::Orient_Horizontal)
		{
			return Size;
		}
		else
		{
			return FVector2D(SendLabelVerticalWidth, Size.Y);
		}
	}

	bool SSignalFlowGraphSendLabel::ValueIsSet() const
	{
		return SendLevel.IsBound() && SendLevel.Get().IsSet();
	}

	TSharedRef<STextBlock> SSignalFlowGraphSendLabel::CreateOutputLabelText(const FText& ToolTipText) const
	{
		return SNew(STextBlock)
				.Text_Lambda([this]()
				{
					if (!SendLevel.IsBound())
					{
						return FText::GetEmpty();
					}

					const TOptional<float> SendLevelOpt = SendLevel.Get();
					if (!SendLevelOpt.IsSet())
					{
						return FText::GetEmpty();
					}

					return FText::AsNumber(SendLevelOpt.GetValue(), FSlateStyle::Get().GetSendLevelFormat());
				})
				.ToolTipText(ToolTipText)
				.Justification(ETextJustify::Center)
				.Font(FCoreStyle::Get().GetFontStyle("SmallFont"));
	}

	TSharedRef<SOverlay> SSignalFlowGraphSendLabel::CreatePinIconWidget(const FText& ToolTipText, const ESignalFlowEntryType ReceiverEntryType)
	{
		using namespace SSignalFlowGraphStyle;

		return SNew(SOverlay)

			+ SOverlay::Slot()
			[
				SAssignNew(OutputPinImage, SImage)
				.Image(FSlateStyle::Get().CreateIcon("AudioInsights.Icon.SignalFlow.Disconnected").GetIcon())
				.ColorAndOpacity(GetNodeAccentColor(ReceiverEntryType))
			]

			+ SOverlay::Slot()
			[
				SNew(SImage)
				.Image(FSlateStyle::Get().CreateIcon("AudioInsights.Icon.SignalFlow.Connected").GetIcon())
				.ToolTipText(ToolTipText)
				.ColorAndOpacity_Lambda([this, ReceiverEntryType]()
				{
					const FSlateColor BaseColor = GetNodeAccentColor(ReceiverEntryType);

					if (!SendLevel.IsBound())
					{
						return BaseColor;
					}

					const TOptional<float> SendLevelOpt = SendLevel.Get();
					if (!SendLevelOpt.IsSet())
					{
						return BaseColor;
					}

					return FSlateColor(BaseColor.GetSpecifiedColor().CopyWithNewOpacity(SendLevelOpt.GetValue()));
				})
			];
	}

	void SSignalFlowGraph::Construct(const SSignalFlowGraph::FArguments& InArgs)
	{
		ListSource = InArgs._ListSource;
		NodeDetailFilterSettings = InArgs._NodeDetailFilterSettings;
		SelectedItem = InArgs._SelectedItem;
		ActiveAudioDeviceEntry = InArgs._ActiveAudioDeviceEntry;
		HorizontalScrollBox = InArgs._HorizontalScrollBox;
		VerticalScrollBox = InArgs._VerticalScrollBox;
		GraphJustification = InArgs._GraphJustification;
		ShowNodeDetails = InArgs._ShowNodeDetails;
		DisplayAmpPeakInDb = InArgs._DisplayAmpPeakInDb;
		AnimateWires = InArgs._AnimateWires;
		OnNodeSelected = InArgs._OnNodeSelected;

		Clipping = EWidgetClipping::ClipToBounds;

		Canvas = SNew(SCanvas);

		RefreshGraph();

		ChildSlot
		[
			SNew(SScaleBox)
			.Stretch(EStretch::UserSpecified)
			.StretchDirection(EStretchDirection::Both)
			.UserSpecifiedScale_Lambda([this]()
			{
				return ZoomScaleFactor;
			})
			.PixelSnappingMethod(EWidgetPixelSnapping::Disabled)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.Content()
			[
				SNew(SBox)
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				[
					Canvas.ToSharedRef()
				]
			]
		];
	}

	void SSignalFlowGraph::RefreshGraph()
	{
		using namespace SSignalFlowGraphStyle;

		if (ListSource == nullptr)
		{
			return;
		}

		// Keep track of any node widgets that were not detected in the new graph
		// We will clean these up at the end
		TArray<FSignalFlowEntryKey> RemainingNodeKeys;
		NodeWidgets.GenerateKeyArray(RemainingNodeKeys);

		DummyToRealConnectionKeys.Reset();

		const FVector2D OriginalSize = GetDesiredSize();
		const FGraphLimits NewGraphWidthLimits = GetGraphWidthLimits();
		TArray<TreeDepthPair> NewTreeDepthOrder;

		CreateGraphNodes(RemainingNodeKeys, NewGraphWidthLimits, NewTreeDepthOrder);
		CreateSendLabels();
		CleanUpOldWidgets(RemainingNodeKeys);

		if (GraphJustification.Get() == ESignalFlowJustification::Center)
		{
			MaintainOldViewportPosition(OriginalSize, NewGraphWidthLimits, NewTreeDepthOrder);
		}

		CachedGraphWidthLimits = NewGraphWidthLimits;
	}

	void SSignalFlowGraph::ResetGraph()
	{
		if (Canvas.IsValid())
		{
			Canvas->ClearChildren();
		}

		NodeWidgets.Reset();
		DummyToRealConnectionKeys.Reset();
	}

	void SSignalFlowGraph::ToggleOrientation()
	{
		Orientation = (Orientation == EOrientation::Orient_Vertical) ? EOrientation::Orient_Horizontal : EOrientation::Orient_Vertical;

		RefreshGraph();
	}

	void SSignalFlowGraph::SetWireAnimationSettings(const float AmpPowerFactor, const float WireThicknessScalarMax)
	{
		WireSplineAmplitudePowerFactor = AmpPowerFactor;
		WireSplineThicknessScalarMax = WireThicknessScalarMax;
	}

	void SSignalFlowGraph::ResetZoom()
	{
		bAnimateZoom = true;
	}

	TSharedPtr<SSignalFlowGraphNode> SSignalFlowGraph::FindNodeWidget(const FSignalFlowEntryKey& NodeEntryKey) const
	{
		const TSharedPtr<SSignalFlowGraphNode>* NodeWidget = NodeWidgets.Find(NodeEntryKey);
		if (NodeWidget && NodeWidget->IsValid())
		{
			return *NodeWidget;
		}

		return nullptr;
	}

	void SSignalFlowGraph::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
	{
		using namespace SSignalFlowGraphStyle;

		if (!bAnimateZoom)
		{
			return;
		}

		ZoomScaleFactor = FMath::FInterpTo(ZoomScaleFactor, DefaultZoomScale, InDeltaTime, AnimationSpeed);

		TSharedPtr<SSignalFlowGraphNode>* FocusedNodeWidget = nullptr;
		if (SelectedItem.Get().IsValid())
		{
			FocusedNodeWidget = NodeWidgets.Find(SelectedItem.Get()->GetSignalFlowEntryKey());
		}
		else if (ActiveAudioDeviceEntry.Get().IsValid())
		{
			FocusedNodeWidget = NodeWidgets.Find(ActiveAudioDeviceEntry.Get()->GetSignalFlowEntryKey());
		}

		if (FocusedNodeWidget == nullptr || !FocusedNodeWidget->IsValid())
		{
			bAnimateZoom = false;
			return;
		}

		const FVector2D SelectedNodeCenterPos = (*FocusedNodeWidget)->GetCachedPositionInGraph() + ((*FocusedNodeWidget)->GetDesiredSize() * 0.5f);

		EAnimationResult XScrollAnimProgress = EAnimationResult::InProgress;
		EAnimationResult YScrollAnimProgress = EAnimationResult::InProgress;

		const TSharedPtr<SScrollBox> HorizontalScrollBoxPinned = HorizontalScrollBox.Get().Pin();
		if (HorizontalScrollBoxPinned.IsValid())
		{
			XScrollAnimProgress = AnimateScrollTo(HorizontalScrollBoxPinned.ToSharedRef(), SelectedNodeCenterPos, InDeltaTime);
		}

		const TSharedPtr<SScrollBox> VerticalScrollBoxPinned = VerticalScrollBox.Get().Pin();
		if (VerticalScrollBoxPinned.IsValid())
		{
			YScrollAnimProgress = AnimateScrollTo(VerticalScrollBoxPinned.ToSharedRef(), SelectedNodeCenterPos, InDeltaTime);
		}

		if (XScrollAnimProgress == EAnimationResult::Complete 
			&& YScrollAnimProgress == EAnimationResult::Complete 
			&& FMath::IsNearlyEqual(ZoomScaleFactor, DefaultZoomScale))
		{
			bAnimateZoom = false;
		}
	}

	int32 SSignalFlowGraph::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
	{
		LayerId = OnPaintConnections(AllottedGeometry, OutDrawElements, LayerId);

		return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, ShouldBeEnabled(bParentEnabled));
	}

	FReply SSignalFlowGraph::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		using namespace SSignalFlowGraphStyle;

		if (MouseEvent.IsControlDown())
		{
			bAnimateZoom = false;

			const float OldZoomScaleFactor = ZoomScaleFactor;
			ZoomScaleFactor = FMath::Clamp(ZoomScaleFactor + (MouseEvent.GetWheelDelta() * ZoomStepFactor), MinZoomScale, MaxZoomScale);

			const TSharedPtr<SScrollBox> HorizontalScrollBoxPinned = HorizontalScrollBox.Get().Pin();
			const TSharedPtr<SScrollBox> VerticalScrollBoxPinned = VerticalScrollBox.Get().Pin();

			if (HorizontalScrollBoxPinned.IsValid() && VerticalScrollBoxPinned.IsValid())
			{
				const FVector2D MousePosInGraph = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());

				const FVector2D ViewportOffsetFraction(HorizontalScrollBoxPinned->GetViewOffsetFraction(), VerticalScrollBoxPinned->GetViewOffsetFraction());
				const FVector2D ViewportPosInGraph = MyGeometry.GetLocalSize() * ViewportOffsetFraction;
				const FVector2D MousePosInViewport = MousePosInGraph - ViewportPosInGraph;

				const float ZoomScaleRatio = ZoomScaleFactor / OldZoomScaleFactor;
				const FVector2D CurrentScrollOffset(HorizontalScrollBoxPinned->GetScrollOffset(), VerticalScrollBoxPinned->GetScrollOffset());
				const FVector2D NewScrollOffset = ((MousePosInViewport + CurrentScrollOffset) * ZoomScaleRatio) - MousePosInViewport;

				HorizontalScrollBoxPinned->SetScrollOffset(FMath::Clamp(NewScrollOffset.X, 0.0f, HorizontalScrollBoxPinned->GetScrollOffsetOfEnd() * ZoomScaleRatio));
				VerticalScrollBoxPinned->SetScrollOffset(FMath::Clamp(NewScrollOffset.Y, 0.0f, VerticalScrollBoxPinned->GetScrollOffsetOfEnd() * ZoomScaleRatio));
			}

			return FReply::Handled();
		}

		return FReply::Unhandled();
	}

	FReply SSignalFlowGraph::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
		{
			return FReply::Handled().DetectDrag(SharedThis(this), EKeys::RightMouseButton);
		}
		else if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && SelectedItem.Get().IsValid())
		{
			OnNodeSelected.ExecuteIfBound(nullptr);

			return FReply::Handled();
		}

		return FReply::Unhandled();
	}

	FReply SSignalFlowGraph::OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		if (MouseEvent.IsMouseButtonDown(EKeys::RightMouseButton))
		{
			bIsDraggingToMove = true;

			return FReply::Handled().CaptureMouse(SharedThis(this));
		}

		return FReply::Unhandled();
	}

	FReply SSignalFlowGraph::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		if (bIsDraggingToMove)
		{
			if (!MouseEvent.IsMouseButtonDown(EKeys::RightMouseButton))
			{
				bIsDraggingToMove = false;

				return FReply::Handled().ReleaseMouseCapture();
			}

			const FVector2D MoveDelta = MouseEvent.GetCursorDelta();

			const TSharedPtr<SScrollBox> HorizontalScrollBoxPinned = HorizontalScrollBox.Get().Pin();
			if (HorizontalScrollBoxPinned.IsValid())
			{
				const float NewOffsetX = HorizontalScrollBoxPinned->GetScrollOffset() - MoveDelta.X;
				HorizontalScrollBoxPinned->SetScrollOffset(FMath::Clamp(NewOffsetX, 0.0f, HorizontalScrollBoxPinned->GetScrollOffsetOfEnd()));
			}

			const TSharedPtr<SScrollBox> VerticalScrollBoxPinned = VerticalScrollBox.Get().Pin();
			if (VerticalScrollBoxPinned.IsValid())
			{
				const float NewOffsetY = VerticalScrollBoxPinned->GetScrollOffset() - MoveDelta.Y;
				VerticalScrollBoxPinned->SetScrollOffset(FMath::Clamp(NewOffsetY, 0.0f, VerticalScrollBoxPinned->GetScrollOffsetOfEnd()));
			}

			return FReply::Handled();
		}

		return FReply::Unhandled();
	}

	FReply SSignalFlowGraph::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		if (bIsDraggingToMove && MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
		{
			bIsDraggingToMove = false;

			return FReply::Handled().ReleaseMouseCapture();
		}

		return FReply::Unhandled();
	}

	FCursorReply SSignalFlowGraph::OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const
	{
		return bIsDraggingToMove ? FCursorReply::Cursor(EMouseCursor::GrabHandClosed) : FCursorReply::Unhandled();
	}

	int32 SSignalFlowGraph::OnPaintConnections(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId) const
	{
		using namespace SSignalFlowGraphStyle;

		if (!ListSource || !HorizontalScrollBox.IsSet() || !VerticalScrollBox.IsSet())
		{
			return LayerId;
		}

		TSharedPtr<SScrollBox> HorizontalScrollBoxPinned = HorizontalScrollBox.Get().Pin();
		TSharedPtr<SScrollBox> VerticalScrollBoxPinned = VerticalScrollBox.Get().Pin();
		if (!HorizontalScrollBoxPinned.IsValid() || !VerticalScrollBoxPinned.IsValid())
		{
			return LayerId;
		}

		const FGeometry& ViewportGeometry = VerticalScrollBoxPinned->GetPaintSpaceGeometry();

		const FVector2D ViewportOffsetFraction(HorizontalScrollBoxPinned->GetViewOffsetFraction(), VerticalScrollBoxPinned->GetViewOffsetFraction());
		const FVector2D ViewportPosInGraph = AllottedGeometry.GetLocalSize() * ViewportOffsetFraction;

		FBox2D LocalBoundsBox(ForceInit);
		LocalBoundsBox += FVector2D::Zero();
		LocalBoundsBox += ViewportGeometry.GetLocalSize();

		for (const TSharedPtr<ISignalFlowNode>& Node : *ListSource)
		{
			if (!Node->IsRealNode())
			{
				continue;
			}

			const TSharedPtr<SSignalFlowGraphNode>* InputNode = NodeWidgets.Find(Node->GetEntryKey());

			if (InputNode == nullptr || !InputNode->IsValid())
			{
				continue;
			}

			const TSharedPtr<FSignalFlowDashboardEntry> Entry = (*InputNode)->GetEntry();

			// Draw any source bus connections first (flowing backwards through the graph)
			for (int32 SourceBusIndex = 0; SourceBusIndex < Node->FilteredLinkedSoundSources.Num(); ++SourceBusIndex)
			{
				const FSignalFlowEntryKey& LinkedSourceKey = Node->FilteredLinkedSoundSources[SourceBusIndex];
				const TSharedPtr<SSignalFlowGraphNode>* LinkedSourceNode = NodeWidgets.Find(LinkedSourceKey);

				if (LinkedSourceNode && LinkedSourceNode->IsValid())
				{
					constexpr float SendLevel = 1.0f;
					const int32 SendLabelIndex = SourceBusIndex + Node->FilteredOutputs.Num();
					constexpr bool bIsSourceBusConnection = true;

					LayerId = PaintConnectionToNode(AllottedGeometry,
													OutDrawElements,
													LayerId,
													Entry,
													**InputNode,
													**LinkedSourceNode,
													LocalBoundsBox,
													ViewportPosInGraph,
													SendLevel,
													SendLabelIndex,
													bIsSourceBusConnection);
				}
			}

			// Now draw any output connections (flowing forwards through the graph)
			for (int32 OutputIndex = 0; OutputIndex < Node->FilteredOutputs.Num(); ++OutputIndex)
			{
				const FSignalFlowEntryKey& NodeOutputKey = Node->FilteredOutputs[OutputIndex];
				const TSharedPtr<SSignalFlowGraphNode> OutputNode = FindRealNode(NodeOutputKey, ENodeConnectionType::Output);

				if (OutputNode.IsValid())
				{
					FSignalFlowOutputData* OutputData = Entry.IsValid() ? Entry->Outputs.Find(OutputNode->GetNodeEntryKey()) : nullptr;
					const float SendLevel = OutputData && OutputData->SendLevel.IsSet() ? OutputData->SendLevel.GetValue() : 1.0f;

					constexpr bool bIsSourceBusConnection = false;

					LayerId = PaintConnectionToNode(AllottedGeometry,
													OutDrawElements,
													LayerId,
													Entry,
													**InputNode,
													*OutputNode,
													LocalBoundsBox,
													ViewportPosInGraph,
													SendLevel,
													OutputIndex,
													bIsSourceBusConnection);
				}
			}
		}

		return LayerId;
	}

	int32 SSignalFlowGraph::PaintConnectionToNode(const FGeometry& AllottedGeometry,
												  FSlateWindowElementList& OutDrawElements,
												  int32 LayerId,
												  const TSharedPtr<FSignalFlowDashboardEntry>& SenderEntry,
												  const SSignalFlowGraphNode& SenderNode,
												  const SSignalFlowGraphNode& ReceiverNode,
												  const FBox2D& LocalBoundsBox,
												  const FVector2D& ViewportPosInGraph,
												  const float SendLevel,
												  const int32 SendLabelIndex,
												  const bool bIsSourceBusConnection) const
	{
		using namespace SSignalFlowGraphStyle;

		const FVector2D SendPos = SenderNode.GetLocalSendLabelPos(ReceiverNode.GetNodeEntryKey(), SendLabelIndex);
		const FVector2D SendPosInView = SendPos - ViewportPosInGraph;

		// Check if the node connection wire is inside the viewport
		const FVector2D ReceiverPos = ReceiverNode.GetLocalInputPos();
		const FVector2D ReceiverPosInView = ReceiverPos - ViewportPosInGraph;
		if (!FMath::LineBoxIntersection2D(LocalBoundsBox, SendPosInView, ReceiverPosInView))
		{
			return LayerId;
		}

		if (AnimateWires.Get() && SenderEntry.IsValid() && SenderEntry->Amplitude.IsSet())
		{
			LayerId = AnimateWire(AllottedGeometry, OutDrawElements, LayerId, SenderEntry, SendPos, ReceiverPos, SendLevel, bIsSourceBusConnection);
		}
		else
		{
			const float ScaledSplineThickness = FMath::Max(SplineThicknessDefault * ZoomScaleFactor, SplineThicknessMin);

			FSlateDrawElement::MakeSpline(
				OutDrawElements,
				++LayerId,
				AllottedGeometry.ToPaintGeometry(),
				SendPos,
				GetSplineStartDirection(Orientation, bIsSourceBusConnection),
				ReceiverPos,
				GetSplineEndDirection(Orientation, bIsSourceBusConnection),
				ScaledSplineThickness,
				ESlateDrawEffect::NoPixelSnapping,
				GetConnectionColor(0.0f, WireSplineAmplitudePowerFactor, bIsSourceBusConnection)
			);
		}

		return LayerId;
	}

	int32 SSignalFlowGraph::AnimateWire(const FGeometry& AllottedGeometry,
										FSlateWindowElementList& OutDrawElements,
										int32 LayerId,
										const TSharedPtr<FSignalFlowDashboardEntry>& Entry,
										const FVector2D& ConnectionStartPos,
										const FVector2D& ConnectionEndPos,
										const float SendLevel,
										const bool bIsSourceBusConnection) const
	{
		using namespace SSignalFlowGraphStyle;

		if (!Entry.IsValid())
		{
			return LayerId;
		}

		// Use the straight line distance between the two points as an approximation of how long the spline length will be
		const float DistanceBetweenConnections = FVector2D::Distance(ConnectionStartPos, ConnectionEndPos);
		const int32 NumPoints = DistanceBetweenConnections * SplineAnimPointsPerUnit;
		if (NumPoints <= 0)
		{
			return LayerId;
		}

		const uint32 NumAmpReadings = Entry->AmplitudeDataRange.Capacity();
		const float AmpIndexDelta = static_cast<float>(NumAmpReadings) / static_cast<float>(NumPoints);

		TArray<FVector2D> TopPoints;
		TopPoints.Reserve(NumPoints * 2);

		TArray<FVector2D> BottomPoints;
		BottomPoints.Reserve(NumPoints * 2);

		const int32 AmpWriteIndex = Entry->AmplitudeWriteIndex;

		int32 ReadIndex = Entry->AmplitudeDataRange.GetPreviousIndex(AmpWriteIndex);
		uint32 AmpReadingCount = 0u;

		const FVector2D StartDirection = GetSplineStartDirection(Orientation, bIsSourceBusConnection);
		const FVector2D EndDirection = GetSplineEndDirection(Orientation, bIsSourceBusConnection);
		FVector2D LastPointPos = ConnectionStartPos;

		float InterpolationAmount = 0.0f;
		for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
		{
			if (AmpReadingCount >= NumAmpReadings)
			{
				break;
			}

			const float CurrentAmp = Entry->AmplitudeDataRange[ReadIndex] * SendLevel;
			const float Prop = static_cast<float>(PointIndex) / static_cast<float>(NumPoints);

			CollectAmplitudeConnectionPoints(CurrentAmp,
											 ConnectionStartPos,
											 StartDirection,
											 ConnectionEndPos,
											 EndDirection,
											 Prop,
											 TopPoints,
											 BottomPoints,
											 LastPointPos);

			InterpolationAmount += AmpIndexDelta;
			while (InterpolationAmount >= 1.0f)
			{
				InterpolationAmount -= 1.0f;
				ReadIndex = Entry->AmplitudeDataRange.GetPreviousIndex(ReadIndex);
				++AmpReadingCount;
			}
		}

		const FLinearColor ConnectionColor(GetConnectionColor(Entry->Amplitude.GetValue(), WireSplineAmplitudePowerFactor, bIsSourceBusConnection));
		FSlateDrawElement::MakeLines(OutDrawElements,
									 ++LayerId,
									 AllottedGeometry.ToPaintGeometry(),
									 TopPoints,
									 ESlateDrawEffect::None,
									 ConnectionColor,
									 true, /* bAntialias */
									 SplineAnimatedWireThickness);

		FSlateDrawElement::MakeLines(OutDrawElements,
									 ++LayerId,
									 AllottedGeometry.ToPaintGeometry(),
									 BottomPoints,
									 ESlateDrawEffect::None,
									 ConnectionColor,
									 true, /* bAntialias */
									 SplineAnimatedWireThickness);

		return LayerId;
	}

	void SSignalFlowGraph::CollectAmplitudeConnectionPoints(const float Amplitude,
															const FVector2D& ConnectionStartPos,
															const FVector2D& StartDirection,
															const FVector2D& ConnectionEndPos,
															const FVector2D& EndDirection,
															const float Prop,
															TArray<FVector2D>& OutTopPoints,
															TArray<FVector2D>& OutBottomPoints,
															FVector2D& OutLastPoint) const
	{
		using namespace SSignalFlowGraphStyle;

		const FVector2D SplinePoint = FMath::CubicInterp(ConnectionStartPos,
														 StartDirection,
														 ConnectionEndPos,
														 EndDirection,
														 Prop);

		const float SplineThickness = FMath::Lerp(SplineThicknessDefault * SplineThicknessScalarMin, SplineThicknessDefault * WireSplineThicknessScalarMax, FMath::Pow(Amplitude, WireSplineAmplitudePowerFactor));
		const float PointHeight = SplineThickness * 0.5f;

		const FVector2D LastTangent(SplinePoint.X - OutLastPoint.X, SplinePoint.Y - OutLastPoint.Y);
		const FVector2D Normal = FVector2D(LastTangent.Y, -1.0f * LastTangent.X).GetSafeNormal();

		const FVector2D Top = { SplinePoint.X - (Normal.X * PointHeight), SplinePoint.Y - (Normal.Y * PointHeight) };
		const FVector2D Bottom = { SplinePoint.X + (Normal.X * PointHeight), SplinePoint.Y + (Normal.Y * PointHeight) };

		if (Top.Equals(Bottom))
		{
			OutTopPoints.Add(Top);
			OutBottomPoints.Add(Bottom);
		}
		else
		{
			OutTopPoints.Add(Top);
			OutTopPoints.Add(Bottom);
			OutBottomPoints.Add(Bottom);
			OutBottomPoints.Add(Top);
		}

		OutLastPoint = SplinePoint;
	}

	FVector2D SSignalFlowGraph::ComputeDesiredSize(float InLayoutScaleMultiplier) const
	{
		using namespace SSignalFlowGraphStyle;

		float GraphWidth = 0.0f;
		float GraphHeight = 0.0f;

		const float NodeGraphSlotWidth = GetNodeGraphSlotWidth();
		const float NodeGraphSlotHeight = GetNodeGraphSlotHeight();

		for (const auto& [Key, NodeWidget] : NodeWidgets)
		{
			if (!NodeWidget.IsValid())
			{
				continue;
			}

			if (Orientation == Orient_Vertical)
			{
				GraphWidth = FMath::Max(GraphWidth, (NodeWidget->GetXPos() + 1) * NodeGraphSlotWidth);
				GraphHeight = FMath::Max(GraphHeight, (NodeWidget->GetYPos() + 1) * NodeGraphSlotHeight);
			}
			else
			{
				GraphWidth = FMath::Max(GraphWidth, (NodeWidget->GetYPos() + 1) * NodeGraphSlotWidth);
				GraphHeight = FMath::Max(GraphHeight, (NodeWidget->GetXPos() + 1) * NodeGraphSlotHeight);
			}
		}

		return FVector2D{ GraphWidth, GraphHeight } * InLayoutScaleMultiplier * ZoomScaleFactor;
	}

	SSignalFlowGraph::FGraphLimits SSignalFlowGraph::GetGraphWidthLimits() const
	{
		FGraphLimits GraphWidthLimits;

		if (ListSource)
		{
			// Gather stats on the width of the graph
			for (const TSharedPtr<ISignalFlowNode>& Node : *ListSource)
			{
				if (!Node.IsValid())
				{
					continue;
				}

				const float XPos = Node->XPos;

				GraphWidthLimits.MinPos = FMath::Min(GraphWidthLimits.MinPos, XPos);
				GraphWidthLimits.MaxPos = FMath::Max(GraphWidthLimits.MaxPos, XPos);
			}
		}

		return GraphWidthLimits;
	}

	float SSignalFlowGraph::GetNodeGraphSlotWidth() const
	{
		using namespace SSignalFlowGraphStyle;

		const float XPaddingBetweenNodes = Orientation == EOrientation::Orient_Horizontal ? LargeBetweenNodesPadding : SmallBetweenNodePadding;
		return NodeMaxWidth + XPaddingBetweenNodes;
	}

	float SSignalFlowGraph::GetNodeGraphSlotHeight() const
	{
		using namespace SSignalFlowGraphStyle;

		// The max height of a node in the graph is driven by either the number of visible node details, or the number of send label outputs
		const TSet<ESignalFlowNodeDetailParam> IgnoredParams{ ESignalFlowNodeDetailParam::SendOutputVolume };
		const int32 NumParamsVisible = NodeDetailFilterSettings ? NodeDetailFilterSettings->GetNumVisibleParams(IgnoredParams) : 0;

		const bool bSendLabelsAreVisible = ShowNodeDetails.Get() && NodeDetailFilterSettings && NodeDetailFilterSettings->GetParameterIsVisible(ESignalFlowNodeDetailParam::SendOutputVolume);
		const int32 MaxNumVisibleSendLabels = bSendLabelsAreVisible ? MaxNumNodeOutputsInGraph : 0;

		const int32 MaxNumParamRows = FMath::Max(NumParamsVisible, MaxNumVisibleSendLabels);

		const float YPaddingBetweenNodes = Orientation == EOrientation::Orient_Horizontal ? SmallBetweenNodePadding : LargeBetweenNodesPadding;
		return GetNodeMaxHeight(MaxNumParamRows, ShowNodeDetails.Get()) + YPaddingBetweenNodes;
	}

	void SSignalFlowGraph::CreateGraphNodes(TArray<FSignalFlowEntryKey>& OutRemainingNodeKeys, const FGraphLimits& GraphWidthLimits, TArray<TreeDepthPair>& OutTreeDepthStructure)
	{
		TreeDepthPair CurrentTreeDepth{ ESignalFlowEntryType::InvalidLow, TNumericLimits<int32>::Lowest() };
		OutTreeDepthStructure.Reset();

		// Create the nodes first
		for (const TSharedPtr<ISignalFlowNode>& Node : *ListSource)
		{
			if (!Node.IsValid())
			{
				continue;
			}

			if (CurrentTreeDepth != Node->GetTreeDepth())
			{
				CurrentTreeDepth = Node->GetTreeDepth();

				// Each tree depth layer is used to assign a YPosition to each node
				// Each time we cross a layer, add one to the depth tracker
				// OutTreeDepthStructure tracks the unique tree depth layers inside the graph
				OutTreeDepthStructure.Add(CurrentTreeDepth);
			}

			CreateGraphNode(Node, GraphWidthLimits.MinPos, GraphWidthLimits.MaxPos, OutTreeDepthStructure.Num(), OutRemainingNodeKeys);
		}
	}

	void SSignalFlowGraph::CreateSendLabels()
	{
		MaxNumNodeOutputsInGraph = 0;

		// Run through the list source again to create send label widgets between nodes
		for (const TSharedPtr<ISignalFlowNode>& Node : *ListSource)
		{
			if (!Node.IsValid() || !Node->IsRealNode())
			{
				continue;
			}

			const TSharedPtr<SSignalFlowGraphNode> NodeWidget = FindNodeWidget(Node->GetEntryKey());
			if (!NodeWidget.IsValid())
			{
				continue;
			}

			for (const FSignalFlowEntryKey& OutputKey : Node->FilteredOutputs)
			{
				const TOptional<FSignalFlowEntryKey> RealNodeOutputKey = FindRealNodeKey(OutputKey, ENodeConnectionType::Output);
				if (RealNodeOutputKey.IsSet())
				{
					NodeWidget->AddSendLabelWidget(RealNodeOutputKey.GetValue());
				}
			}

			for (const FSignalFlowEntryKey& LinkedSoundSourceKey : Node->FilteredLinkedSoundSources)
			{
				NodeWidget->AddSendLabelWidget(LinkedSoundSourceKey);
			}

			MaxNumNodeOutputsInGraph = FMath::Max(MaxNumNodeOutputsInGraph, Node->FilteredOutputs.Num());
		}
	}

	void SSignalFlowGraph::CleanUpOldWidgets(const TArray<FSignalFlowEntryKey>& NodeKeysToRemove)
	{
		// Clean up and remove any old nodes that we did not detect in the new graph
		for (const FSignalFlowEntryKey& Key : NodeKeysToRemove)
		{
			TSharedPtr<SSignalFlowGraphNode>* RemovedNode = NodeWidgets.Find(Key);
			if (!RemovedNode || !RemovedNode->IsValid())
			{
				NodeWidgets.Remove(Key);
				continue;
			}

			Canvas->RemoveSlot(RemovedNode->ToSharedRef());

			const TSharedPtr<FSignalFlowDashboardEntry> RemovedEntry = (*RemovedNode)->GetEntry();
			if (RemovedEntry.IsValid())
			{
				for (const FSignalFlowEntryKey& InputKey : RemovedEntry->Inputs)
				{
					const TOptional<FSignalFlowEntryKey> RealInputKey = FindRealNodeKey(InputKey, ENodeConnectionType::Input);
					if (!RealInputKey.IsSet())
					{
						continue;
					}

					TSharedPtr<SSignalFlowGraphNode>* InputNode = NodeWidgets.Find(RealInputKey.GetValue());
					if (InputNode == nullptr || !InputNode->IsValid())
					{
						continue;
					}

					(*InputNode)->RemoveSendLabelWidget(Key);
				}

				if (RemovedEntry->LinkedSourceBus.IsSet())
				{
					TSharedPtr<SSignalFlowGraphNode>* SourceBusNode = NodeWidgets.Find(RemovedEntry->LinkedSourceBus.GetValue());

					if (SourceBusNode && SourceBusNode->IsValid())
					{
						(*SourceBusNode)->RemoveSendLabelWidget(Key);
					}
				}
			}

			NodeWidgets.Remove(Key);
		}
	}

	void SSignalFlowGraph::MaintainOldViewportPosition(const FVector2D& OriginalSize, const SSignalFlowGraph::FGraphLimits& NewGraphWidthLimits, const TArray<TreeDepthPair>& NewTreeDepthOrder)
	{
		using namespace SSignalFlowGraphStyle;

		// When the graph changes, we want to try and maintain the current viewport position as much as possible.
		// XPos is assigned when generating the order of nodes, and can be positive or negative
		// YPos is assigned via treedepth, and can only be positive

		// We maintain the position with the following:
		// New Position = Old Postion + Total Size Increase - Size Increase Beyond Old Postion
		// (i.e. Old Postion + Size Increase Before Old Postion)

		const TSharedPtr<SSignalFlowScrollBox> HorizontalScrollBoxPinned = HorizontalScrollBox.Get().Pin();
		const TSharedPtr<SSignalFlowScrollBox> VerticalScrollBoxPinned = VerticalScrollBox.Get().Pin();

		if (HorizontalScrollBoxPinned.IsValid() && VerticalScrollBoxPinned.IsValid() && CachedGraphWidthLimits.IsValid())
		{
			constexpr float LayoutScaleMultiplier = 1.0f;

			// Get the total increase/decrease in size of the graph
			const FVector2D NewDesiredSize = ComputeDesiredSize(LayoutScaleMultiplier);
			const FVector2D TotalSizeDiff = NewDesiredSize - OriginalSize;
			
			// Get the old position (top left corner) of the viewport
			const FVector2D OldViewportPosInGraph(HorizontalScrollBoxPinned->GetScrollOffset(), VerticalScrollBoxPinned->GetScrollOffset());
			
			const float IncreaseAtLeft = CalculateGraphSizeIncreaseAtLeft(NewGraphWidthLimits);

			const float IncreaseAtBottom = CalculateGraphSizeIncreaseAtBottom
			(
				NewTreeDepthOrder, 
				Orientation == EOrientation::Orient_Vertical ? OriginalSize.Y : OriginalSize.X,
				Orientation == EOrientation::Orient_Vertical ? OldViewportPosInGraph.Y : OldViewportPosInGraph.X
			);

			const float XOffset = Orientation == EOrientation::Orient_Vertical ? IncreaseAtLeft : TotalSizeDiff.X - IncreaseAtBottom;
			const float YOffset = Orientation == EOrientation::Orient_Vertical ? TotalSizeDiff.Y - IncreaseAtBottom : IncreaseAtLeft;

			const FVector2D NewDesiredPos(OldViewportPosInGraph.X + XOffset, OldViewportPosInGraph.Y + YOffset);

			const FVector2D CurrentScrollOffsetOfEnd(HorizontalScrollBoxPinned->GetScrollOffsetOfEnd(), VerticalScrollBoxPinned->GetScrollOffsetOfEnd());
			const FVector2D MaxScrollOffset = NewDesiredSize - (OriginalSize - CurrentScrollOffsetOfEnd);

			HorizontalScrollBoxPinned->ResetAnimatingScroll();
			VerticalScrollBoxPinned->ResetAnimatingScroll();

			HorizontalScrollBoxPinned->SetScrollOffset(FMath::Clamp(NewDesiredPos.X, 0.0f, FMath::Max(MaxScrollOffset.X, 0.0f)));
			VerticalScrollBoxPinned->SetScrollOffset(FMath::Clamp(NewDesiredPos.Y, 0.0f, FMath::Max(MaxScrollOffset.Y, 0.0f)));
		}

		CachedTreeDepthPairs = NewTreeDepthOrder;
	}

	float SSignalFlowGraph::CalculateGraphSizeIncreaseAtLeft(const FGraphLimits& NewGraphWidthLimits) const
	{
		using namespace SSignalFlowGraphStyle;

		if (!CachedGraphWidthLimits.IsValid() || !NewGraphWidthLimits.IsValid())
		{
			return 0.0f;
		}

		const float MinXPosDiff = NewGraphWidthLimits.MinPos - CachedGraphWidthLimits.MinPos;
		const float TotalXShift = MinXPosDiff * -1.0f;

		if (GetGraphOrientation() == EOrientation::Orient_Horizontal)
		{
			const float NodeGraphSlotHeight = GetNodeGraphSlotHeight();
			return TotalXShift * NodeGraphSlotHeight * ZoomScaleFactor;
		}
		else
		{
			const float NodeGraphSlotWidth = GetNodeGraphSlotWidth();
			return TotalXShift * NodeGraphSlotWidth * ZoomScaleFactor;
		}
	}

	float SSignalFlowGraph::CalculateGraphSizeIncreaseAtBottom(const TArray<TreeDepthPair>& NewTreeDepthOrder, const float OriginalGraphHeight, const float OriginalViewportPosY) const
	{
		using namespace SSignalFlowGraphStyle;
		if (CachedTreeDepthPairs.IsEmpty())
		{
			return 0.0f;
		}

		// The original YPos of the viewport = viewport pos in original as percentage X the original number of tree depths
		int32 OriginalYPos = FMath::IsNearlyZero(OriginalGraphHeight) ? 0 : static_cast<int32>(FMath::Floor((OriginalViewportPosY / OriginalGraphHeight) * CachedTreeDepthPairs.Num()));
		OriginalYPos = FMath::Clamp(OriginalYPos, 0, CachedTreeDepthPairs.Num() - 1);

		const TreeDepthPair OldViewportCenterTreeDepth = CachedTreeDepthPairs[OriginalYPos];

		// Locate where the original tree depth is in the new structure.
		int32 NewYPos = 0;
		for (const TreeDepthPair& NewTreeDepth : NewTreeDepthOrder)
		{
			if (OldViewportCenterTreeDepth >= NewTreeDepth)
			{
				break;
			}

			NewYPos++;
		}

		// Calculate how much the graph has increased below the original viewport (positive increase)
		const int32 YPosDiffAtBottom = FMath::Max(NewYPos - OriginalYPos, 0);

		if (GetGraphOrientation() == EOrientation::Orient_Horizontal)
		{
			const float NodeGraphSlotWidth = GetNodeGraphSlotWidth();
			return YPosDiffAtBottom * NodeGraphSlotWidth * ZoomScaleFactor;
		}
		else
		{
			const float NodeGraphSlotHeight = GetNodeGraphSlotHeight();
			return YPosDiffAtBottom * NodeGraphSlotHeight * ZoomScaleFactor;
		}
	}

	void SSignalFlowGraph::CreateGraphNode(const TSharedPtr<ISignalFlowNode>& Node, const float MinXPos, const float MaxXPos, const int32 DepthTracker, TArray<FSignalFlowEntryKey>& OutRemainingNodeKeys)
	{
		using namespace SSignalFlowGraphStyle;

		if (!Node.IsValid())
		{
			return;
		}

		if (!Node->IsRealNode())
		{
			// If this is a fake node, keep a note of it's key and connection end point for fast lookup later
			const TSharedPtr<FDummyConnectionNode> FoundDummyCast = StaticCastSharedPtr<FDummyConnectionNode>(Node);
			if (FoundDummyCast.IsValid())
			{
				DummyToRealConnectionKeys.Add(FoundDummyCast->GetEntryKey(), { FoundDummyCast->ConnectionInputKey, FoundDummyCast->ConnectionOutputKey });
				return;
			}
		}
		
		const FSignalFlowEntryKey EntryKey = Node->GetEntryKey();

		// Avoid creating this node again if it already exists
		if (TSharedPtr<SSignalFlowGraphNode>* NodeWidget = NodeWidgets.Find(EntryKey))
		{
			if (ensure(NodeWidget->IsValid()))
			{
				// Update the X and Y positions of the node
				(*NodeWidget)->SetXPos(Node->XPos - MinXPos);
				(*NodeWidget)->SetYPos(static_cast<float>(DepthTracker));

				OutRemainingNodeKeys.RemoveSwap(EntryKey);

				TArray<FSignalFlowEntryKey> ActiveOutputKeys;
				for (const FSignalFlowEntryKey& NodeOutputKey : Node->FilteredOutputs)
				{
					const TOptional<FSignalFlowEntryKey> RealNodeOutputKeyOpt = FindRealNodeKey(NodeOutputKey, ENodeConnectionType::Output);
					if (RealNodeOutputKeyOpt.IsSet())
					{
						const FSignalFlowEntryKey RealNodeOutputKey = RealNodeOutputKeyOpt.GetValue();
						ActiveOutputKeys.AddUnique(RealNodeOutputKey);
					}
				}

				for (const FSignalFlowEntryKey& LinkedSoundSourceKey : Node->FilteredLinkedSoundSources)
				{
					ActiveOutputKeys.AddUnique(LinkedSoundSourceKey);
				}

				(*NodeWidget)->SetSendLabelWidgets(ActiveOutputKeys);

				return;
			}
			else
			{
				NodeWidgets.Remove(EntryKey);
			}
		}

		const TSharedPtr<FSignalFlowEntryNode> EntryNode = StaticCastSharedPtr<FSignalFlowEntryNode>(Node);

		TSharedPtr<SSignalFlowGraphNode> NodeWidget = SNew(SSignalFlowGraphNode)
			.Entry(EntryNode->Entry)
			.NodeDetailFilterSettings(NodeDetailFilterSettings)
			.DisplayName(EntryNode->Entry.IsValid() ? EntryNode->Entry->GetDisplayName() : FText::GetEmpty())
			.PixelSnappingMethod(EWidgetPixelSnapping::SnapToPixel)
			.PositionInGraph_Lambda([this, EntryKey]() -> FVector2D
			{
				const TSharedPtr<SSignalFlowGraphNode>* Node = NodeWidgets.Find(EntryKey);
				if (Node && Node->IsValid())
				{
					const FVector2D NodeSize = (*Node)->GetDesiredSize();
					const float NodeGraphSlotWidth = GetNodeGraphSlotWidth();
					const float NodeGraphSlotHeight = GetNodeGraphSlotHeight();

					const float XOffset = (NodeGraphSlotWidth - NodeSize.X) / 2.0f;
					const float YOffset = (NodeGraphSlotHeight - NodeSize.Y) / 2.0f;

					if (Orientation == EOrientation::Orient_Vertical)
					{
						const float XPos = ((*Node)->GetXPos() * NodeGraphSlotWidth) + XOffset;
						const float YPos = (*Node)->GetYPos() * NodeGraphSlotHeight + YOffset;

						const FVector2D NodePosition = { XPos, YPos };
						return NodePosition;
					}
					else
					{
						const float XPos = ((*Node)->GetYPos() * NodeGraphSlotWidth) + XOffset;
						const float YPos = (*Node)->GetXPos() * NodeGraphSlotHeight + YOffset;

						const FVector2D NodePosition = { XPos, YPos };
						return NodePosition;
					}
				}

				return FVector2D::ZeroVector;
			})
			.XPos(Node->XPos - MinXPos)
			.YPos(static_cast<float>(DepthTracker))
			.IsSelected_Lambda([this, EntryKey]()
			{
				return (SelectedItem.IsBound() && SelectedItem.Get().IsValid() && SelectedItem.Get()->GetSignalFlowEntryKey() == EntryKey);
			})
			.ShowNodeDetails_Lambda([this]()
			{
				return ShowNodeDetails.Get();
			})
			.DisplayAmpPeakInDb_Lambda([this]()
			{
				return DisplayAmpPeakInDb.Get();
			})
			.GraphOrientation_Lambda([this]()
			{
				return Orientation;
			})
			.OnNodeSelected_Lambda([this](TSharedPtr<FSignalFlowDashboardEntry> SelectedEntry)
			{
				OnNodeSelected.ExecuteIfBound(SelectedEntry);
			})
#if WITH_EDITOR
			.OnOpenContextMenu(this, &SSignalFlowGraph::OnRequestedContextMenu)
			.GraphIsDraggingToMove_Lambda([this]()
			{
				return bIsDraggingToMove;
			})
#endif // WITH_EDITOR
			.ZoomScaleFactor_Lambda([this]()
			{
				return ZoomScaleFactor;
			});

		NodeWidgets.Add(Node->GetEntryKey(), NodeWidget);

		Canvas->AddSlot()
			.Position_Lambda([this, EntryKey]() -> FVector2D
			{
				const TSharedPtr<SSignalFlowGraphNode>* Node = NodeWidgets.Find(EntryKey);
				if (Node && Node->IsValid())
				{
					(*Node)->UpdateNodeLayout();
					return (*Node)->GetCachedPositionInGraph();
				}

				return FVector2D::ZeroVector;
			})
			.Size_Lambda([this, EntryKey]() -> FVector2D
			{
				const TSharedPtr<SSignalFlowGraphNode>* Node = NodeWidgets.Find(EntryKey);
				if (Node && Node->IsValid())
				{
					return (*Node)->GetDesiredSize();
				}

				return FVector2D::ZeroVector;
			})
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Top)
			[
				NodeWidget.ToSharedRef()
			];
	}

	TSharedPtr<SSignalFlowGraphNode> SSignalFlowGraph::FindRealNode(const FSignalFlowEntryKey& EntryKey, const ENodeConnectionType ConnectionType) const
	{
		const TSharedPtr<SSignalFlowGraphNode>* FoundNode = NodeWidgets.Find(EntryKey);
		if (FoundNode && FoundNode->IsValid())
		{
			return *FoundNode;
		}
		else
		{
			// If this is a dummy node, try and find the real input/output node we are connected to instead
			const FConnectedNodeKeys* FoundRealConnectionKeys = DummyToRealConnectionKeys.Find(EntryKey);
			if (FoundRealConnectionKeys)
			{
				const FSignalFlowEntryKey& LookupKey = ConnectionType == ENodeConnectionType::Input ? FoundRealConnectionKeys->RealInputKey 
																										: FoundRealConnectionKeys->RealOutputKey;

				const TSharedPtr<SSignalFlowGraphNode>* FoundConnectedNode = NodeWidgets.Find(LookupKey);

				if (FoundConnectedNode && FoundConnectedNode->IsValid())
				{
					return *FoundConnectedNode;
				}
			}
		}

		return nullptr;
	}

	TOptional<FSignalFlowEntryKey> SSignalFlowGraph::FindRealNodeKey(const FSignalFlowEntryKey& EntryKey, const ENodeConnectionType ConnectionType) const
	{
		const TSharedPtr<SSignalFlowGraphNode> RealNode = FindRealNode(EntryKey, ConnectionType);
		if (RealNode.IsValid() && RealNode->GetEntry().IsValid())
		{
			return RealNode->GetNodeEntryKey();
		}

		return NullOpt;
	}

	SSignalFlowGraph::EAnimationResult SSignalFlowGraph::AnimateScrollTo(const TSharedRef<SScrollBox>& ScrollBox, const FVector2D& ScrollToPos, const float DeltaTime)
	{
		using namespace SSignalFlowGraphStyle;

		const FGeometry& ScrollBoxGeometry = ScrollBox->GetTickSpaceGeometry();
		const FVector2D CenterPos = ScrollBoxGeometry.GetLocalSize() * 0.5f;
		const FVector2D ScrollOffsetTarget = ScrollToPos - CenterPos;

		const EOrientation ScrollOrientation = ScrollBox->GetOrientation();
		const float TargetAlongOrientation = ScrollOrientation == EOrientation::Orient_Horizontal ? ScrollOffsetTarget.X : ScrollOffsetTarget.Y;

		const float ScrollOffset = FMath::FInterpTo(ScrollBox->GetScrollOffset(), TargetAlongOrientation, DeltaTime, AnimationSpeed);
		ScrollBox->SetScrollOffset(ScrollOffset);

		return FMath::IsNearlyEqual(TargetAlongOrientation, ScrollOffset, ScrollAnimInRangeThreshold) ? EAnimationResult::Complete : EAnimationResult::InProgress;
	}

#if WITH_EDITOR
	void SSignalFlowGraph::OnRequestedContextMenu(const FPointerEvent& MouseEvent, const TSharedPtr<FSignalFlowDashboardEntry> Entry)
	{
		if (!Entry.IsValid())
		{
			return;
		}

		AssetContextMenuHelper.SetAssetEntry(Entry);

		const TSharedPtr<SWidget> MenuContent = AssetContextMenuHelper.ContructContextMenuOptions();
		if (MenuContent.IsValid())
		{
			const FVector2D SummonLocation = MouseEvent.GetScreenSpacePosition();
			const FWidgetPath WidgetPath = MouseEvent.GetEventPath() != nullptr ? *MouseEvent.GetEventPath() : FWidgetPath();
			GraphContextMenu = FSlateApplication::Get().PushMenu(AsShared(), WidgetPath, MenuContent.ToSharedRef(), SummonLocation, FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));

			if (GraphContextMenu.IsValid())
			{
				GraphContextMenu->GetOnMenuDismissed().AddSPLambda(this, [this](TSharedRef<IMenu> InMenu)
				{
					GraphContextMenu.Reset();
				});
			}
			else
			{
				AssetContextMenuHelper.ResetAssetEntry();
			}
		}
		else
		{
			AssetContextMenuHelper.ResetAssetEntry();
		}
	}
#endif // WITH_EDITOR
} // namespace UE::Audio::Insights

#undef LOCTEXT_NAMESPACE
