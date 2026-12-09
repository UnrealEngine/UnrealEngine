// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MovieGraphCustomizationUtils.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Graph/MovieGraphConfig.h"
#include "IDetailGroup.h"
#include "MovieJobVariableAssignmentContainer.h"
#include "MovieJobVariableAssignmentsDetails.h"
#include "MovieRenderPipelineCoreModule.h"
#include "MovieRenderPipelineStyle.h"
#include "NamingTokensEngineSubsystem.h"
#include "SNamingTokensEditableTextBox.h"
#include "StructUtilsMetadata.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::MovieRenderPipelineEditor::Private
{
	void AddVariableAssignments(TArray<TObjectPtr<UMovieJobVariableAssignmentContainer>>& InVariableAssignments, IDetailCategoryBuilder& InCategory, IDetailLayoutBuilder* InDetailBuilder)
	{
		const TArray<TObjectPtr<UMovieJobVariableAssignmentContainer>>* VariableAssignmentsPerOwner[] = { &InVariableAssignments };
		AddVariableAssignmentsForMultipleOwners(VariableAssignmentsPerOwner, InCategory, InDetailBuilder);
	}

	int32 AddVariableAssignmentsForMultipleOwners(
		TConstArrayView<const TArray<TObjectPtr<UMovieJobVariableAssignmentContainer>>*> InVariableAssignmentsPerOwner,
		IDetailCategoryBuilder& InCategory,
		IDetailLayoutBuilder* InDetailBuilder,
		const FText& InNotSharedInfoText)
	{
		if (!InDetailBuilder || InVariableAssignmentsPerOwner.IsEmpty())
		{
			return 0;
		}

		// Returns the graph that the container is displayed for, or null if there is nothing to display for it. Containers are matched by the
		// graph object (as the assignment lookups are), since containers referring to the same graph can store different paths for it (eg,
		// one saved before the graph was renamed).
		auto GetDisplayedGraph = [](const UMovieJobVariableAssignmentContainer* InContainer) -> const UMovieGraphConfig*
		{
			// Skip if the graph associated with this container has no variables in it, or if the graph cannot be found
			if (!InContainer || (InContainer->GetNumAssignments() <= 0))
			{
				return nullptr;
			}

			return InContainer->GetGraphConfig().Get();
		};

		// Gather the containers of each graph. Each owner has one container per graph (including subgraphs), so a graph is shared if every
		// owner has a container for it.
		TMap<const UMovieGraphConfig*, TArray<UObject*>> ContainersPerGraph;
		for (const TArray<TObjectPtr<UMovieJobVariableAssignmentContainer>>* OwnerAssignments : InVariableAssignmentsPerOwner)
		{
			if (!OwnerAssignments)
			{
				continue;
			}

			TSet<const UMovieGraphConfig*> OwnerGraphs;
			for (const TObjectPtr<UMovieJobVariableAssignmentContainer>& Container : *OwnerAssignments)
			{
				const UMovieGraphConfig* Graph = GetDisplayedGraph(Container);
				bool bIsAlreadyInOwner = false;
				OwnerGraphs.Add(Graph, &bIsAlreadyInOwner);
				if (Graph && !bIsAlreadyInOwner)
				{
					ContainersPerGraph.FindOrAdd(Graph).Add(Container);
				}
			}
		}

		auto IsGraphShared = [&ContainersPerGraph, NumOwners = InVariableAssignmentsPerOwner.Num()](const UMovieGraphConfig* InGraph)
		{
			const TArray<UObject*>* GraphContainers = ContainersPerGraph.Find(InGraph);
			return GraphContainers && (GraphContainers->Num() == NumOwners);
		};

		int32 NumOwnersWithGraphsNotShared = 0;
		for (const TArray<TObjectPtr<UMovieJobVariableAssignmentContainer>>* OwnerAssignments : InVariableAssignmentsPerOwner)
		{
			const bool bHasGraphNotShared = OwnerAssignments && OwnerAssignments->ContainsByPredicate(
				[&GetDisplayedGraph, &IsGraphShared](const UMovieJobVariableAssignmentContainer* InContainer)
				{
					const UMovieGraphConfig* Graph = GetDisplayedGraph(InContainer);
					return Graph && !IsGraphShared(Graph);
				});

			if (bHasGraphNotShared)
			{
				++NumOwnersWithGraphsNotShared;
			}
		}

		if ((NumOwnersWithGraphsNotShared > 0) && !InNotSharedInfoText.IsEmpty())
		{
			AddInfoRow(InCategory, InNotSharedInfoText);
		}

		const TArray<TObjectPtr<UMovieJobVariableAssignmentContainer>>* FirstOwnerAssignments = InVariableAssignmentsPerOwner[0];
		if (!FirstOwnerAssignments)
		{
			return NumOwnersWithGraphsNotShared;
		}

		// Add a sub-category for each shared graph, in the order the first owner has them
		const FString DetailsExtensionClassPath = UMovieJobVariableAssignmentsDetailsExtension::StaticClass()->GetPathName();
		for (const TObjectPtr<UMovieJobVariableAssignmentContainer>& FirstOwnerContainer : *FirstOwnerAssignments)
		{
			const UMovieGraphConfig* GraphConfig = GetDisplayedGraph(FirstOwnerContainer);
			if (!GraphConfig || !IsGraphShared(GraphConfig))
			{
				continue;
			}

			// The containers can only be edited together if they share a bag struct. Containers that are up to date with the same graph always
			// do; if one of them is not, leave the graph out rather than display rows that cannot be edited.
			const TArray<UObject*>& GraphContainers = ContainersPerGraph.FindChecked(GraphConfig);
			const UPropertyBag* BagStruct = FirstOwnerContainer->GetPropertyBagStruct();
			const bool bAllShareBagStruct = !GraphContainers.ContainsByPredicate([BagStruct](const UObject* InContainer)
			{
				return CastChecked<UMovieJobVariableAssignmentContainer>(InContainer)->GetPropertyBagStruct() != BagStruct;
			});
			if (!bAllShareBagStruct)
			{
				UE_LOGF(LogMovieRenderPipeline, Verbose, "Not displaying the variable assignments of graph '%ls': the assignments of the selected items are not up to date with the graph.", *GraphConfig->GetPathName());
				continue;
			}

			constexpr bool bForAdvanced = false;
			constexpr bool bStartExpanded = true;
			IDetailGroup& GraphGroup = InCategory.AddGroup(GraphConfig->GetFName(), FText::FromString(GraphConfig->GetName()), bForAdvanced, bStartExpanded);

			// "Value" is private so we can't use GET_MEMBER_NAME_CHECKED unfortunately
			TSharedPtr<IPropertyHandle> ValueProperty = InDetailBuilder->AddObjectPropertyData(GraphContainers, FName("Value"));
			if (!ValueProperty.IsValid())
			{
				continue;
			}

			ValueProperty->SetInstanceMetaData(UE::StructUtils::Metadata::ExtensionClass, DetailsExtensionClassPath);
			GraphGroup.AddPropertyRow(ValueProperty.ToSharedRef());

			// Un-hide the category if it's currently visible
			InCategory.SetCategoryVisibility(true);
		}

		return NumOwnersWithGraphsNotShared;
	}

	void AddInfoRow(IDetailCategoryBuilder& InCategory, const FText& InInfoText)
	{
		InCategory.AddCustomRow(InInfoText)
			.WholeRowContent()
			[
				SNew(STextBlock)
				.Text(InInfoText)
				.Font(IDetailLayoutBuilder::GetDetailFontItalic())
				.AutoWrapText(true)
			];

		InCategory.SetCategoryVisibility(true);
	}

	void AddTokenAutocompleteToPropertyRow(IDetailPropertyRow* InPropertyRow)
	{
		/** Determines if the given property points to a FDirectoryPath struct. */
		auto IsDirectoryPathProperty = [](const TSharedPtr<IPropertyHandle>& InPropertyHandle)
		{
			const FProperty* Property = InPropertyHandle->GetProperty();
			if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
			{
				if (const TObjectPtr<UScriptStruct> Struct = StructProperty->Struct)
				{
					return Struct->IsChildOf<FDirectoryPath>();
				}
			}

			return false;
		};

		if (!InPropertyRow)
		{
			return;
		}

		// Note: For now, FDirectoryPath support is disabled because it causes the "..." button to disappear. At some point ideally FDirectoryPath
		// also includes token autocomplete, but the "..." button is more important.
		TSharedPtr<IPropertyHandle> PropertyHandle = InPropertyRow->GetPropertyHandle();
		if (IsDirectoryPathProperty(PropertyHandle))
		{
			return;
		}

		// Most token format strings are specified via simple FString properties. However, there are cases where token autocomplete is needed for
		// FDirectoryPath structs too, so those need to be special-cased here.
		if (IsDirectoryPathProperty(PropertyHandle))
		{
			if (const TSharedPtr<IPropertyHandle> PathProperty = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FDirectoryPath, Path)))
			{
				PropertyHandle = PathProperty;
			}
		}

		// The MRG namespace in Naming Tokens is private, so we need to explicitly include the namespace so the MRG tokens show up
		FNamingTokenFilterArgs NamingTokenFilterArgs;
		NamingTokenFilterArgs.AdditionalNamespacesToInclude.Add(UMovieRenderPipelineNamingTokens::TokenNamespace);

		InPropertyRow->CustomWidget()
			.PropertyHandleList({PropertyHandle})
			.NameContent()
			[
				PropertyHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MinDesiredWidth(200.0f)
			[
				SNew(SNamingTokensEditableTextBox)
					.Text_Lambda([WeakAutocompleteProperty = PropertyHandle.ToWeakPtr()]()
					{
						FString InitialTextString;
						
						if (const TSharedPtr<IPropertyHandle> PropertyPin = WeakAutocompleteProperty.Pin())
						{
							PropertyPin->GetValue(InitialTextString);
						}

						return FText::FromString(InitialTextString);
					})
					.OnTextCommitted_Lambda([WeakAutocompleteProperty = PropertyHandle.ToWeakPtr()](const FText& InNewText, ETextCommit::Type CommitType)
					{
						if (const TSharedPtr<IPropertyHandle> PropertyPin = WeakAutocompleteProperty.Pin())
						{
							const FPropertyAccess::Result Result = PropertyPin->SetValueFromFormattedString(InNewText.ToString());
							
							if (Result != FPropertyAccess::Success)
							{
								UE_LOGF(LogMovieRenderPipeline, Warning, "Unable to insert token into format string (could not update FProperty).");
							}
						}
					})
					.Contexts({})
					.FilterArgs(NamingTokenFilterArgs)
					.NamespaceSuggestionPriority({ UMovieRenderPipelineNamingTokens::TokenNamespace })
					.IsReadOnly(false)
					.CanDisplayResolvedText(false)
					.AllowMultiLine(false)
					.EnableSuggestionDropdown(true)
					.TextBoxPadding(FMargin(4))
					.Style(&FMovieRenderPipelineStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("MovieRenderPipeline.AutocompleteTextStyle"))
					.ArgumentStyle(&FMovieRenderPipelineStyle::Get().GetWidgetStyle<FTextBlockStyle>("MovieRenderPipeline.AutocompleteArgumentTextStyle"))
			];
	}
}
