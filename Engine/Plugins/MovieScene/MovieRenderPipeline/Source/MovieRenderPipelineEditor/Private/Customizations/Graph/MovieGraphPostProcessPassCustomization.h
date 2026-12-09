// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Customizations/Graph/MovieGraphConnectedPinUtils.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "Graph/Nodes/MovieGraphImagePassBaseNode.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "IPropertyTypeCustomization.h"
#include "IPropertyUtilities.h"
#include "MovieGraphCustomizationUtils.h"
#include "MoviePipelineDeferredPasses.h"
#include "PropertyHandle.h"

#define LOCTEXT_NAMESPACE "MoviePipelineEditor"

/** Customize how post process passes appear in the details panel. */
class FMovieGraphPostProcessPassCustomization final : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance()
	{
		return MakeShared<FMovieGraphPostProcessPassCustomization>();
	}

protected:
	//~ Begin IPropertyTypeCustomization interface
	virtual void CustomizeHeader(
		TSharedRef<IPropertyHandle> InStructPropertyHandle,
		FDetailWidgetRow& HeaderRow,
		IPropertyTypeCustomizationUtils& CustomizationUtils) override
	{
		// While the owning pin is connected, the value comes from the connection, so hide this element's rows.
		ConnectedPinRowVisibility = UE::MovieRenderPipelineEditor::MakeConnectedPinVisibilityAttribute(InStructPropertyHandle);

		HeaderRow
			.Visibility(ConnectedPinRowVisibility)
			.NameContent()
			[
				InStructPropertyHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			[
				InStructPropertyHandle->CreatePropertyValueWidget()
			];
	}

	virtual void CustomizeChildren(
		TSharedRef<IPropertyHandle> InStructPropertyHandle,
		IDetailChildrenBuilder& StructBuilder,
		IPropertyTypeCustomizationUtils& StructCustomizationUtils) override
	{
		if (!InStructPropertyHandle->IsValidHandle())
		{
			return;
		}

		// The pins for the properties of a pass are on the node that has the pass. With several nodes selected there is no single node, so
		// the rows aren't locked (the same as for the properties of a node).
		TArray<UObject*> OuterObjects;
		InStructPropertyHandle->GetOuterObjects(OuterObjects);
		UMovieGraphImagePassBaseNode* Node = (OuterObjects.Num() == 1) ? Cast<UMovieGraphImagePassBaseNode>(OuterObjects[0]) : nullptr;

		void* PassData = nullptr;
		const FString PassName = (Node && (InStructPropertyHandle->GetValueData(PassData) == FPropertyAccess::Success) && PassData)
			? UMovieGraphImagePassBaseNode::GetPostProcessMaterialPassName(*static_cast<const FMoviePipelinePostProcessPass*>(PassData))
			: FString();

		// The name of a pass (or the material that names it) is part of the names of its pins, so the rows are rebuilt when one of them
		// changes
		const TSharedPtr<IPropertyUtilities> PropertyUtilities = StructCustomizationUtils.GetPropertyUtilities();
		FSimpleDelegate RebuildRows;
		if (PropertyUtilities.IsValid())
		{
			RebuildRows = FSimpleDelegate::CreateSP(PropertyUtilities.ToSharedRef(), &IPropertyUtilities::RequestForceRefresh);
		}

		// A property is promoted to a pin from the node's context menu, which doesn't go through this details view. A row is only locked
		// for a pin that exists when the row is made, so the rows are rebuilt when the node's pins change. Undo and redo change the pins
		// without telling the node, so the rows are rebuilt after them as well.
		if (Node && PropertyUtilities.IsValid())
		{
			Node->OnNodeChangedDelegate.AddSPLambda(this, [WeakPropertyUtilities = PropertyUtilities.ToWeakPtr()](const UMovieGraphNode* InChangedNode)
			{
				if (const TSharedPtr<IPropertyUtilities> PinnedPropertyUtilities = WeakPropertyUtilities.Pin())
				{
					PinnedPropertyUtilities->RequestForceRefresh();
				}
			});

			FEditorDelegates::PostUndoRedo.AddSPLambda(this, [WeakPropertyUtilities = PropertyUtilities.ToWeakPtr()](TConstArrayView<UObject*> InObjects)
			{
				if (const TSharedPtr<IPropertyUtilities> PinnedPropertyUtilities = WeakPropertyUtilities.Pin())
				{
					PinnedPropertyUtilities->RequestForceRefresh();
				}
			});
		}

		uint32 NumChildren = 0;
		InStructPropertyHandle->GetNumChildren(NumChildren);

		for (uint32 Index = 0; Index < NumChildren; ++Index)
		{
			const TSharedPtr<IPropertyHandle> ChildHandle = InStructPropertyHandle->GetChildHandle(Index);
			const FProperty* ChildProperty = ChildHandle.IsValid() ? ChildHandle->GetProperty() : nullptr;
			if (!ChildProperty)
			{
				continue;
			}

			IDetailPropertyRow& PropertyRow = StructBuilder.AddProperty(ChildHandle.ToSharedRef());
			PropertyRow.Visibility(ConnectedPinRowVisibility);

			if (ChildProperty->GetFName() == GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, Name))
			{
				ChildHandle->SetOnPropertyValueChanged(RebuildRows);

				// Give the "Name" property the token autocomplete widget
				UE::MovieRenderPipelineEditor::Private::AddTokenAutocompleteToPropertyRow(&PropertyRow);

				continue;
			}

			if (ChildProperty->GetFName() == GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, Material))
			{
				ChildHandle->SetOnPropertyValueChanged(RebuildRows);
			}

			// A property that a pin drives is locked while its pin is connected, like the properties of the node: the row is disabled,
			// its value is hidden and an icon for the connection is shown next to its name
			const FName PinName = UMovieGraphImagePassBaseNode::GetPostProcessMaterialPinNameIfPromotable(PassName, ChildProperty);
			if (!Node || PinName.IsNone() || !Node->GetInputPin(PinName))
			{
				continue;
			}

			// Locking the row makes its widgets again, which keeps their content but not the width of the value
			TSharedPtr<SWidget> NameWidget;
			TSharedPtr<SWidget> ValueWidget;
			FDetailWidgetRow DefaultRow;
			PropertyRow.GetDefaultWidgets(NameWidget, ValueWidget, DefaultRow, /* bAddWidgetDecoration= */ true);

			UE::MovieRenderPipelineEditor::ApplyConnectedPinLockToRow(PropertyRow, Node, PinName);

			if (FDetailWidgetDecl* ValueDecl = PropertyRow.CustomValueWidget())
			{
				ValueDecl->MinDesiredWidth(DefaultRow.ValueWidget.MinWidth).MaxDesiredWidth(DefaultRow.ValueWidget.MaxWidth);
			}
		}
	}
	//~ End IPropertyTypeCustomization interface

private:
	/** Collapses this element's rows while the owning pin is connected (value comes from the connection). */
	TAttribute<EVisibility> ConnectedPinRowVisibility = EVisibility::Visible;
};

#undef LOCTEXT_NAMESPACE