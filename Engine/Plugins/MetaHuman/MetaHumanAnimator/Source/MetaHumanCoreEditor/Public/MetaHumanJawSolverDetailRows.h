// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Attribute.h"
#include "Layout/Visibility.h"

class IDetailCategoryBuilder;

namespace UE::MetaHuman
{

/**
 * Adds the "Jaw Solver Type" read-only row and the "no preview solvers trained" warning row to a details category.
 * Both rows are always added and bound to the given attributes, which are polled while the panel is drawn, so they
 * appear and update as soon as the Identity is re-prepared without needing a details panel refresh.
 *
 * Shared by the Identity and Performance details customizations so the two panels cannot drift apart.
 *
 * @param InCategory The category to add the rows to.
 * @param InTypeRowVisibility Visibility of the jaw solver type row; should be visible for any non-default jaw solver type.
 * @param InNoPreviewWarningVisibility Visibility of the warning row; should be visible only when preview solvers are missing,
 *        which is a separate question from the jaw solver type (an Identity can hold both a direct jaw model and preview solvers).
 * @param InJawSolverTypeText The display name of the jaw solver type the Identity was trained with.
 */
METAHUMANCOREEDITOR_API void AddJawSolverTypeRows(IDetailCategoryBuilder& InCategory, const TAttribute<EVisibility>& InTypeRowVisibility, const TAttribute<EVisibility>& InNoPreviewWarningVisibility, const TAttribute<FText>& InJawSolverTypeText);

}
