// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "UObject/NameTypes.h"

// TraceInsightsCore
#include "InsightsCore/Table/ViewModels/Table.h"

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

// Column identifiers
struct FThreadTableColumns
{
	static const FName IdColumnId;
	static const FName SystemIdColumnId;
	static const FName NameColumnId;
	static const FName GroupColumnId;
	static const FName PriorityColumnId;
	static const FName TrackVisibilityColumnId;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FThreadTable : public FTable
{
public:
	FThreadTable();
	virtual ~FThreadTable();

	virtual void Reset();

private:
	void AddDefaultColumns();
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler
