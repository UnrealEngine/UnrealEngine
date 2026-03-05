// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Trace/Analyzer.h"
#include "TraceServices/Model/ObjectProvider.h"

namespace TraceServices
{

class IAnalysisSession;
class IEditableObjectProvider;

class FObjectAnalyzer : public UE::Trace::IAnalyzer
{
private:
	enum : uint16
	{
		RouteId_BeginSnapshot,
		RouteId_EndSnapshot,
		RouteId_ObjectSpec,
		RouteId_ObjectRef,
	};

public:
	FObjectAnalyzer(IAnalysisSession& Session, IEditableObjectProvider& InEditableObjectProvider);
	virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override;
	virtual void OnAnalysisEnd() override;
	virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override;

private:
	IAnalysisSession& Session;
	IEditableObjectProvider& EditableProvider;

	IObjectEditableSnapshot* CurrentSnapshot = nullptr;
	double SnapshotLastTime = 0.0;
};

} // namespace TraceServices
