// Copyright Epic Games, Inc. All Rights Reserved.

#include "SCONodeSkeletalMeshModify.h"

#include "CONodeSkeletalMeshModify.h"
#include "SCustomizableObjectNode.h"
#include "GraphEditorSettings.h"
#include "SGraphPin.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


void SCONodeSkeletalMeshModify::Construct(const FArguments& InArgs, UEdGraphNode* InGraphNode)
{
	GraphNode = InGraphNode;

	// Transparent rounded panel with an outline that highlights on hover.
	constexpr float PairCornerRadius = 4.0f;
	const FLinearColor PairFillColor = FLinearColor::Transparent;
	PairBackgroundBrush = MakeUnique<FSlateRoundedBoxBrush>(PairFillColor, PairCornerRadius, FLinearColor(1.0f, 1.0f, 1.0f, 0.06f), 1.0f);
	PairBackgroundHoveredBrush = MakeUnique<FSlateRoundedBoxBrush>(PairFillColor, PairCornerRadius, FLinearColor(1.0f, 1.0f, 1.0f, 0.18f), 1.0f);

	// Header row background. Same color used for category headers in the Details panel and Niagara's System Overview node.
	// Only the top corners are rounded so it blends with the pair box corners (minus the 1px outline it sits inside of).
	constexpr float HeaderCornerRadius = PairCornerRadius - 1.0f;
	PairHeaderBrush = MakeUnique<FSlateRoundedBoxBrush>(FStyleColors::Header, FVector4(HeaderCornerRadius, HeaderCornerRadius, 0.0f, 0.0f));

	UpdateGraphNode();
}


void SCONodeSkeletalMeshModify::CreatePinWidgets()
{
	const UCONodeSkeletalMeshModify* CastedNode = CastChecked<UCONodeSkeletalMeshModify>(GraphNode);

	TSet<const UEdGraphPin*> GroupedPins;
	for (const FCONodeSkeletalMeshModifySlotPinPair& PinPair : CastedNode->MaterialSlotPinPairs)
	{
		GroupedPins.Add(PinPair.SlotMaterialPin.Get());
		GroupedPins.Add(PinPair.SlotIdentifierPin.Get());
	}

	// Pins not part of a Material Slot pair are laid out as usual.
	for (UEdGraphPin* Pin : GraphNode->Pins)
	{
		if (!GroupedPins.Contains(Pin))
		{
			CreateStandardPinWidget(Pin);
		}
	}

	// Each Material Slot pair gets its own framed box in the input side of the node.
	for (const FCONodeSkeletalMeshModifySlotPinPair& PinPair : CastedNode->MaterialSlotPinPairs)
	{
		TSharedRef<SVerticalBox> PairBox = SNew(SVerticalBox);

		bool bAnyPinVisible = false;

		for (UEdGraphPin* Pin : { PinPair.SlotMaterialPin.Get(), PinPair.SlotIdentifierPin.Get() })
		{
			if (!Pin || !ShouldPinBeHidden(Pin)) // Returns true if the pin should be shown
			{
				continue;
			}

			TSharedPtr<SGraphPin> PinWidget = CreatePinWidget(Pin);
			check(PinWidget.IsValid());
			check(PinWidget->GetDirection() == EGPD_Input);

			PinWidget->SetOwner(SharedThis(this));

			PairBox->AddSlot()
			.AutoHeight()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			.Padding(Settings->GetInputPinPadding())
			[
				PinWidget.ToSharedRef()
			];

			InputPins.Add(PinWidget.ToSharedRef());
			bAnyPinVisible = true;
		}

		if (bAnyPinVisible)
		{
			TSharedRef<SBorder> PairBorder = SNew(SBorder)
				.Padding(FMargin(1.0f)) // Keep the header inside the box outline
				[
					SNew(SVerticalBox)

					// Header
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SBorder)
						.BorderImage(PairHeaderBrush.Get())
						.Padding(FMargin(6.0f, 3.0f, 6.0f, 3.0f))
						[
							// Same as the pin labels but in bold, following other group headers in graph nodes (e.g. Optimus "Node.GroupLabel")
							SNew(STextBlock)
							.Text(LOCTEXT("SCONodeSkeletalMeshModify_MaterialSlotPairTitle", "Material Slot"))
							.TextStyle(FAppStyle::Get(), NAME_DefaultPinLabelStyle)
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
						]
					]

					// Pins
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Left)
					.Padding(FMargin(0.0f, 2.0f, 6.0f, 2.0f))
					[
						PairBox
					]
				];

			TWeakPtr<SBorder> WeakPairBorder = PairBorder;
			PairBorder->SetBorderImage(TAttribute<const FSlateBrush*>::CreateLambda([this, WeakPairBorder]()
			{
				const TSharedPtr<SBorder> Border = WeakPairBorder.Pin();
				return Border && Border->IsHovered() ? PairBackgroundHoveredBrush.Get() : PairBackgroundBrush.Get();
			}));

			LeftNodeBox->AddSlot()
			.AutoHeight()
			.HAlign(HAlign_Fill)
			.Padding(FMargin(4.0f, 3.0f, 0.0f, 3.0f))
			[
				PairBorder
			];
		}
	}
}

#undef LOCTEXT_NAMESPACE
