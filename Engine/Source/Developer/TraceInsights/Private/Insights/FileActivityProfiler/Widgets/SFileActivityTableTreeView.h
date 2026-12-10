// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// TraceInsightsCore
#include "InsightsCore/Table/Widgets/SUntypedTableTreeView.h"

namespace UE::Insights::FileActivityProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 * The File Activity table, rebuilt from the provider whenever the Timing Insights time selection changes.
 * The untyped table has no selection awareness of its own, so the query range is polled here.
 */
class SFileActivityTableTreeView : public SUntypedTableTreeView
{
public:
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	virtual void Reset() override;

private:
	void UpdateSourceTableForSelection(bool bForceUpdate);

private:
	/** Time range the currently displayed table was built for. Start >= End means nothing has been queried yet. */
	double QueryStartTime = 0.0;
	double QueryEndTime = 0.0;
};

} // namespace UE::Insights::FileActivityProfiler
