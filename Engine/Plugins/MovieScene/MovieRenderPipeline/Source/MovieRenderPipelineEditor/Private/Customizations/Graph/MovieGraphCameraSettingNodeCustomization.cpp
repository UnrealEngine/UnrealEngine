// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Customizations/Graph/MovieGraphCameraSettingNodeCustomization.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Graph/Nodes/MovieGraphCameraNode.h"
#include "Widgets/Graph/SModifierCollectionsHeader.h"
#include "Widgets/Graph/SMovieGraphModifierCollectionsList.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "MoviePipelineEditor"

const FName FMovieGraphCameraSettingNodeCustomization::CollectionsCategoryName(TEXT("Collections"));

TSharedRef<IDetailCustomization> FMovieGraphCameraSettingNodeCustomization::MakeInstance()
{
	return MakeShared<FMovieGraphCameraSettingNodeCustomization>();
}

bool FMovieGraphCameraSettingNodeCustomization::AreCollectionsEnabled(const UMovieGraphCameraSettingNode* InNode)
{
	// The same rule decides whether the node's collections take part when the graph is evaluated.
	return InNode && InNode->UsesOwnRenderCameraCollections();
}

void FMovieGraphCameraSettingNodeCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	// The collections are chosen on one node at a time.
	const TArray<TWeakObjectPtr<UMovieGraphCameraSettingNode>> WeakNodes = InDetailBuilder.GetObjectsOfTypeBeingCustomized<UMovieGraphCameraSettingNode>();
	if (WeakNodes.Num() != 1 || !WeakNodes[0].IsValid())
	{
		return;
	}

	const TWeakObjectPtr<UMovieGraphCameraSettingNode> WeakCameraNode = WeakNodes[0];

	// Render Camera Method can change without the details panel being rebuilt (eg, by connecting its pin), so the enabled state is checked
	// whenever the section is drawn.
	const TAttribute<bool> IsEnabledAttribute = TAttribute<bool>::CreateLambda([WeakCameraNode]()
	{
		return AreCollectionsEnabled(WeakCameraNode.Get());
	});

	// Both the header (to filter the picker) and the list show the node's collections.
	auto GetCollections = [WeakCameraNode]()
	{
		const UMovieGraphCameraSettingNode* CameraNode = WeakCameraNode.Get();
		return CameraNode ? CameraNode->GetRenderCameraCollections() : TArray<FName>();
	};

	IDetailCategoryBuilder& CollectionsCategory = InDetailBuilder.EditCategory(CollectionsCategoryName, LOCTEXT("CameraCollectionsCategory", "Collections"), ECategoryPriority::Important);
	CollectionsCategory.HeaderContent
	(
		SNew(SBox)
		.IsEnabled(IsEnabledAttribute)
		[
			SNew(SMovieGraphCollectionsHeaderWidget)
			.CollectionsOwner(WeakCameraNode)
			.OnGetCollections_Lambda(GetCollections)
			.OnAddCollection_Lambda([WeakCameraNode](const FName InCollectionName)
			{
				if (UMovieGraphCameraSettingNode* CameraNode = WeakCameraNode.Get())
				{
					CameraNode->AddRenderCameraCollection(InCollectionName);
				}
			})
			.AddCollectionToolTipText(LOCTEXT("AddCameraCollectionTooltip", "Add a collection. The cameras in the chosen collections are rendered."))
			.AddCollectionTransactionText(LOCTEXT("AddCameraCollection", "Add Camera Collection"))
			.OnCollectionPicked_Lambda([this](const FName InCollectionName)
			{
				if (CollectionsList)
				{
					CollectionsList->Refresh();
				}
			})
		]
	, /* bWholeRowContent */ true);

	CollectionsCategory.AddCustomRow(LOCTEXT("CameraCollectionsFilterText", "Collections"))
	.WholeRowWidget
	[
		SNew(SBox)
		.IsEnabled(IsEnabledAttribute)
		.ToolTipText_Lambda([WeakCameraNode]()
		{
			return AreCollectionsEnabled(WeakCameraNode.Get())
				? FText::GetEmpty()
				: LOCTEXT("CameraCollectionsDisabledTooltip", "These collections are only used when this node sets Render Camera Method to Collection.");
		})
		[
			SAssignNew(CollectionsList, SMovieGraphModifierCollectionsList)
			.OnGetCollections_Lambda(GetCollections)
			.OnRemoveCollection_Lambda([WeakCameraNode](const FName InCollectionName)
			{
				if (UMovieGraphCameraSettingNode* CameraNode = WeakCameraNode.Get())
				{
					CameraNode->RemoveRenderCameraCollection(InCollectionName);
				}
			})
			.RemoveCollectionsTransactionText(LOCTEXT("RemoveCameraCollections", "Remove Camera Collections"))
			.OnGetCollectionEnabled_Lambda([WeakCameraNode](const FName InCollectionName)
			{
				const UMovieGraphCameraSettingNode* CameraNode = WeakCameraNode.Get();
				return CameraNode ? CameraNode->IsRenderCameraCollectionEnabled(InCollectionName) : true;
			})
			.OnSetCollectionEnabled_Lambda([WeakCameraNode](const FName InCollectionName, const bool bIsEnabled)
			{
				if (UMovieGraphCameraSettingNode* CameraNode = WeakCameraNode.Get())
				{
					CameraNode->SetRenderCameraCollectionEnabled(InCollectionName, bIsEnabled);
				}
			})
		]
	];

	// The connected-pin lock (ApplyConnectedPinLockToNodeProperties) is not applied here: FMovieGraphNodeCustomization already applies it to
	// every node, and applying it twice adds a second connection icon to each pin-driven row.
}

#undef LOCTEXT_NAMESPACE
