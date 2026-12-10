// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SRenderTraceObjectView.h"

namespace UE
{
namespace RenderTraceInsights
{

namespace MaterialCacheRows
{
struct FConsumerInterval;
}

class SRenderTraceMaterialProxyView final : public SRenderTraceObjectView
{
public:
	SLATE_BEGIN_ARGS(SRenderTraceMaterialProxyView) {}
		SLATE_EVENT(FOnRenderTraceNavigate, OnNavigate)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

protected:
	virtual ERenderTraceObjectKind GetObjectKind() const override;
	virtual FString GetObjectTypeName() const override;
	virtual TArray<FRenderTraceColumn> GetListColumns() const override;
	virtual TArray<FRenderTraceEventType> GetEventTypes() const override;
	virtual TArray<FRenderTraceTableDesc> GetTables() const override;
	virtual void ReadObjectRows(const FRenderTraceReadContext& Context, TArray<FRenderTraceObjectRow>& OutRows) const override;
	virtual void ReadObjectDetails(const FRenderTraceReadContext& Context, uint32 ID, FRenderTraceObjectDetails& OutDetails) const override;

private:
	void ReadSummary(const FRenderTraceReadContext& Context, uint32 ID, TConstArrayView<MaterialCacheRows::FConsumerInterval> ConsumerIntervals,
		TArray<FRenderTraceSection>& OutSummary) const;
	void ReadEvents(const FRenderTraceReadContext& Context, uint32 ID, TArray<FRenderTraceEventRow>& OutEvents) const;
	void ReadBufferTable(const FRenderTraceReadContext& Context, uint32 ID, FRenderTraceTable& OutTable) const;
};

} //namespace RenderTraceInsights
} //namespace UE
