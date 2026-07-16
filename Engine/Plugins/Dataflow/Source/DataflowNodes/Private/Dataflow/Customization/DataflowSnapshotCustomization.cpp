// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/Customization/DataflowSnapshotCustomization.h"

#if WITH_EDITOR

#include "Dataflow/DataflowToolNode.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"

#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "DataflowSnapshotCustomization"

FDataflowSnapshotCustomization::FDataflowSnapshotCustomization(
	TWeakObjectPtr<UObject> InWeakBoundAsset,
	FGuid                   InNodeGuid)
	: WeakBoundAsset(InWeakBoundAsset)
	, NodeGuid(InNodeGuid)
{
}

FDataflowSnapshotCustomization::~FDataflowSnapshotCustomization() = default;

void FDataflowSnapshotCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	if (!NodeGuid.IsValid())
	{
		return;
	}

	UObject* BoundAsset = WeakBoundAsset.Get();
	if (!BoundAsset || !FDataflowToolNode::IsSnapshotOverridesSupported(BoundAsset, NodeGuid))
	{
		return;
	}

	// The snapshot list and its Add/Clear-Override actions live in SDataflowSnapshotPanel
	// (below the details view). Hide the node's Snapshots UPROPERTY so it does not
	// double-render.
	static const FName SnapshotsPropertyName("Snapshots");
	if (TSharedPtr<IPropertyHandle> Handle = DetailBuilder.GetProperty(SnapshotsPropertyName, FDataflowToolNode::StaticStruct()))
	{
		if (Handle->IsValidHandle())
		{
			DetailBuilder.HideProperty(Handle);
		}
	}

	const bool bHasOverride = (FDataflowToolNode::GetSnapshotOverrides(BoundAsset, NodeGuid) != nullptr);
	if (!bHasOverride)
	{
		return;
	}

	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(
		"Snapshots",
		LOCTEXT("SnapshotsCategory", "Snapshots"),
		ECategoryPriority::Uncommon);

	Category.SetColor(FColor::Orange);

	Category.AddCustomRow(LOCTEXT("OverrideActiveFilter", "Override active"))
		.WholeRowContent()
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text(LOCTEXT("OverrideActiveInfo",
				"Snapshots are overridden on the bound asset. Use the panel below to manage them."))
		];
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITOR
