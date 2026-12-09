// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DetailCategoryBuilder.h"

class UMovieJobVariableAssignmentContainer;

namespace UE::MovieRenderPipelineEditor::Private
{
	/**
	 * Adds InVariableAssignments to the given InCategory. For each graph that is used within InVariableAssignments, a dedicated sub-category (named
	 * the name of the graph) is added under the given category.
	 */
	void AddVariableAssignments(TArray<TObjectPtr<UMovieJobVariableAssignmentContainer>>& InVariableAssignments, IDetailCategoryBuilder& InCategory, IDetailLayoutBuilder* InDetailBuilder);

	/**
	 * Adds the variable assignments of several owners (eg, several selected jobs) to the given InCategory, so that they can be edited together.
	 * Each entry in InVariableAssignmentsPerOwner holds the assignments of one owner (one container per graph). Only the graphs that every
	 * owner has assignments for are added; each of them gets a dedicated sub-category (named the name of the graph) which edits the matching
	 * containers of all owners at once. If some owners have assignments for graphs that are not shared by every owner, and InNotSharedInfoText
	 * is not empty, InNotSharedInfoText is shown at the top of the category.
	 *
	 * @return The number of owners that have assignments for at least one graph which is not shared by every owner.
	 */
	int32 AddVariableAssignmentsForMultipleOwners(
		TConstArrayView<const TArray<TObjectPtr<UMovieJobVariableAssignmentContainer>>*> InVariableAssignmentsPerOwner,
		IDetailCategoryBuilder& InCategory,
		IDetailLayoutBuilder* InDetailBuilder,
		const FText& InNotSharedInfoText = FText::GetEmpty());

	/** Adds a read-only row to InCategory that displays InInfoText. */
	void AddInfoRow(IDetailCategoryBuilder& InCategory, const FText& InInfoText);

	/** Adds the Naming Tokens token autocomplete widget to the given property row. */
	void AddTokenAutocompleteToPropertyRow(IDetailPropertyRow* InPropertyRow);
}
