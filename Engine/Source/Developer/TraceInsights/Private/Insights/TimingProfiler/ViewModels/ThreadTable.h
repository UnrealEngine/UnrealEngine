// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	virtual void Reset() override;

private:
	void AddDefaultColumns();
	void AddIdColumn(int32 ColumnIndex);
	void AddSystemIdColumn(int32 ColumnIndex);
	void AddNameColumn(int32 ColumnIndex);
	void AddGroupColumn(int32 ColumnIndex);
	void AddPriorityColumn(int32 ColumnIndex);
	void AddTrackVisibilityColumn(int32 ColumnIndex);
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler
