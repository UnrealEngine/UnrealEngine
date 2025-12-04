// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/Views/SHeaderRow.h"

namespace UE::SandboxedEditing
{
/** API for the presentation layer to represent a layer, i.e. its view-model functionality, like sorting, search terms, etc. */
template<typename TRowData>
class IColumnBehavior
{
public:

	/** Search terms for this column */
	virtual void PopulateSearchTerms(const TRowData& InRowData, TArray<FString>& OutSearchTerms) const = 0;

	virtual ~IColumnBehavior() = default;
};
}
