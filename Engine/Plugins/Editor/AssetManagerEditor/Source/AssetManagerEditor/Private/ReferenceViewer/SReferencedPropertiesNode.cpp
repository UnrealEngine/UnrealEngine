// Copyright Epic Games, Inc. All Rights Reserved.

#include "SReferencedPropertiesNode.h"
#include "ReferenceViewer/EdGraphNode_ReferencedProperties.h"
#include "ReferenceViewerStyle.h"
#include "SlateOptMacros.h"
#include "Styling/SlateIconFinder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"

#define LOCTEXT_NAMESPACE "ReferencedPropertyNode"

namespace UE::ReferenceViewer::Private
{
FText GetInvalidReferenceDescription()
{
	return LOCTEXT("ReferenceNameInvalidTooltip", "Invalid reference description");
}
}

/**
 * Widget representing a referencing property
 */
class SReferencedPropertyNode : public STableRow<FReferencingPropertyDescriptionPtr>
{
public:
	SLATE_BEGIN_ARGS(SReferencedPropertiesNode)
		{
		}

	SLATE_END_ARGS()
	void Construct(const FArguments& InArgs, const FReferencingPropertyDescriptionPtr& InReferencingPropertyDescription, const TSharedRef<STableViewBase>& InOwnerTableView);

private:
	FText GetPropertyDisplayName() const;
	FText GetTooltipText() const;
	FText GetIndirectReferenceTooltipText() const;
	const FSlateBrush* GetIconBrush() const;
	const FSlateBrush* GetIndirectReferenceIconBrush() const;
	EVisibility GetIndirectReferenceVisibility() const;

	TWeakPtr<FReferencingPropertyDescription> PropertyDescription;
};

void SReferencedPropertiesNode::Construct(const FArguments& InArgs, UEdGraphNode_ReferencedProperties* InReferencedPropertiesNode)
{
	GraphNode = InReferencedPropertiesNode;

	if (InReferencedPropertiesNode)
	{
		InReferencedPropertiesNode->OnPropertiesDescriptionUpdated().AddRaw(this, &SReferencedPropertiesNode::UpdateGraphNode);
	}

	UpdateGraphNode();
}

SReferencedPropertiesNode::~SReferencedPropertiesNode()
{
	if (UEdGraphNode_ReferencedProperties* ReferencedProperties = Cast<UEdGraphNode_ReferencedProperties>(GraphNode))
	{
		ReferencedProperties->OnPropertiesDescriptionUpdated().RemoveAll(this);
	}
}

void SReferencedPropertiesNode::UpdateGraphNode()
{
	// No pins
	InputPins.Empty();
	OutputPins.Empty();

	// No side Boxes
	RightNodeBox.Reset();
	LeftNodeBox.Reset();

	ContentScale.Bind(this, &SReferencedPropertiesNode::GetContentScale);

	TSharedPtr<SWidget> MainWidget;

	if (const UEdGraphNode_ReferencedProperties* ReferencedProperties = Cast<UEdGraphNode_ReferencedProperties>(GraphNode))
	{
		ReferencingPropertiesSource = ReferencedProperties->GetReferencedPropertiesDescription();

		PropertiesTreeView = SNew(SListView<FReferencingPropertyDescriptionPtr>)
				.ConsumeMouseWheel(EConsumeMouseWheel::Always)
				.OnGenerateRow(this, &SReferencedPropertiesNode::OnGenerateRow)
				.SelectionMode(ESelectionMode::None)
				.ListViewStyle(&FAppStyle::Get().GetWidgetStyle<FTableViewStyle>("SimpleListView"))
				.Orientation(Orient_Vertical)
				.ListItemsSource(&ReferencingPropertiesSource);

		if (!ReferencingPropertiesSource.IsEmpty())
		{
			MainWidget = PropertiesTreeView;
			PropertiesTreeView->RequestListRefresh();
		}
		else
		{
			MainWidget = 
            	SNew(STextBlock)
            	.TextStyle(FReferenceViewerStyle::Get(), "Graph.ReferencedPropertiesText")
	            .Text(LOCTEXT("ReferencingPropertyDataUnavailable", "Impossible to retrieve at this time."));
		}
	}
	else
	{
		MainWidget = SNullWidget::NullWidget;
	}

	// clang-format off
	GetOrAddSlot(ENodeZone::Center)
	.HAlign(HAlign_Center)
	.VAlign(VAlign_Center)
	[
		SNew(SBox)
		.MaxDesiredHeight(200.0f)
		.MinDesiredWidth(200.0f)
		[
			SNew(SBorder)
			.Padding(FMargin(6.0f, 4.0f, 6.0f, 4.0f))
			.BorderImage(FReferenceViewerStyle::Get().GetBrush(TEXT("Graph.ReferencedPropertiesBrush")))
			[
				MainWidget.ToSharedRef()
			]
		]
	];
	// clang-format on
}

void SReferencedPropertiesNode::Tick(const FGeometry& InAllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SGraphNode::Tick(InAllottedGeometry, InCurrentTime, InDeltaTime);

	if (UEdGraphNode_ReferencedProperties* ReferencedProperties = Cast<UEdGraphNode_ReferencedProperties>(GraphNode))
	{
		const FVector2f& Size = InAllottedGeometry.GetLocalSize();
		ReferencedProperties->RefreshLocation(Size);
	}
}

TSharedRef<ITableRow> SReferencedPropertiesNode::OnGenerateRow(
	FReferencingPropertyDescriptionPtr ReferencingPropertyDescription, const TSharedRef<STableViewBase>& TableViewBase
) const
{
	return SNew(SReferencedPropertyNode, ReferencingPropertyDescription, TableViewBase);
}

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void SReferencedPropertyNode::Construct(const FArguments& InArgs, const FReferencingPropertyDescriptionPtr& InReferencingPropertyDescription, const TSharedRef<STableViewBase>& InOwnerTableView)
{
	STableRow::FArguments Args = STableRow::FArguments();
	Args.Style(&FReferenceViewerStyle::Get().GetWidgetStyle<FTableRowStyle>(TEXT("Graph.ReferencedPropertiesTableRow")));

	STableRow<FReferencingPropertyDescriptionPtr>::Construct(Args, InOwnerTableView);
	PropertyDescription = InReferencingPropertyDescription;

	// clang-format off
	ChildSlot
	.Padding(FMargin(6.0f, 4.0f, 6.0f, 4.0f))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.Padding(FMargin(0.f, 0.f, 8.f, 0.f))
		.AutoWidth()
		[
			SNew(SImage)
			.Image(GetIconBrush())
			.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.0)
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.ToolTipText_Raw(this, &SReferencedPropertyNode::GetTooltipText)
			[
				SNew(STextBlock)
				.TextStyle(FReferenceViewerStyle::Get(), "Graph.ReferencedPropertiesText")
				.Text(this, &SReferencedPropertyNode::GetPropertyDisplayName)
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(6.f, 0.f, 0.f, 0.f))
		[
			SNew(SBox)
			.ToolTipText(this, &SReferencedPropertyNode::GetIndirectReferenceTooltipText)
			.Visibility(this, &SReferencedPropertyNode::GetIndirectReferenceVisibility)
			[
				SNew(SImage)
				.Image(GetIndirectReferenceIconBrush())
				.DesiredSizeOverride(FVector2D(10.0f, 10.0f))
			]
		]
	];
	// clang-format on
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

FText SReferencedPropertyNode::GetPropertyDisplayName() const
{
	if (TSharedPtr<FReferencingPropertyDescription> PropertyDescriptionPinned = PropertyDescription.Pin())
	{
		return FText::FromString(PropertyDescriptionPinned->GetName());
	}

	return FText();
}

FText SReferencedPropertyNode::GetTooltipText() const
{
	if (TSharedPtr<FReferencingPropertyDescription> PropertyDescriptionPinned = PropertyDescription.Pin())
	{
		FFormatNamedArguments Arguments;
		Arguments.Add(TEXT("0"), FText::FromString(PropertyDescriptionPinned->GetReferencedNodeName()));
		Arguments.Add(TEXT("1"), FText::FromString(PropertyDescriptionPinned->GetTypeAsString()));

		return FText::Format(LOCTEXT("ReferenceNameTooltip", "Reference to {0} used as {1}"), Arguments);
	}

	return UE::ReferenceViewer::Private::GetInvalidReferenceDescription();
}

FText SReferencedPropertyNode::GetIndirectReferenceTooltipText() const
{
	if (TSharedPtr<FReferencingPropertyDescription> PropertyDescriptionPinned = PropertyDescription.Pin())
	{
		FFormatNamedArguments Arguments;
		Arguments.Add(TEXT("0"), FText::FromString(PropertyDescriptionPinned->GetName()));
		Arguments.Add(TEXT("1"), FText::FromString(PropertyDescriptionPinned->GetReferencedNodeName()));

		return FText::Format(LOCTEXT("IndirectReferenceTooltip", "Indirect reference: {0} is referencing {1}"), Arguments);
	}

	return UE::ReferenceViewer::Private::GetInvalidReferenceDescription();
}

const FSlateBrush* SReferencedPropertyNode::GetIconBrush() const
{
	const FSlateBrush* ComponentIcon = nullptr;

	if (TSharedPtr<FReferencingPropertyDescription> PropertyDescriptionPinned = PropertyDescription.Pin())
	{
		const UClass* Class = PropertyDescriptionPinned->GetPropertyClass();

		if (Class)
		{
			ComponentIcon = FSlateIconFinder::FindIconBrushForClass(Class);
		}
		else
		{
			if (PropertyDescriptionPinned->GetType() == FReferencingPropertyDescription::EAssetReferenceType::Component)
			{
				ComponentIcon = FSlateIconFinder::FindIconBrushForClass(UActorComponent::StaticClass(), TEXT("SCS.Component"));
			}
		}
	}
	else
	{
		ComponentIcon = FSlateIconFinder::FindIconBrushForClass(UObject::StaticClass());
	}

	return ComponentIcon;
}

const FSlateBrush* SReferencedPropertyNode::GetIndirectReferenceIconBrush() const
{
	return FAppStyle::GetBrush("ReferenceViewer.IndirectReference");
}

EVisibility SReferencedPropertyNode::GetIndirectReferenceVisibility() const
{
	if (TSharedPtr<FReferencingPropertyDescription> PropertyDescriptionPinned = PropertyDescription.Pin())
	{
		return PropertyDescriptionPinned->IsIndirect() ? EVisibility::Visible : EVisibility::Collapsed;
	}
	return EVisibility::Collapsed;
}

#undef LOCTEXT_NAMESPACE
