// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "TraceServices/ModuleService.h"

class FAIAwarenessInsightsTraceModule : public TraceServices::IModule
{
public:
	//~ Begin TraceServices::IModule interface
	virtual void GetModuleInfo(TraceServices::FModuleInfo& OutModuleInfo) override;
	virtual void OnAnalysisBegin(TraceServices::IAnalysisSession& InSession) override;
	virtual void GetLoggers(TArray<const TCHAR*>& OutLoggers) override;
	virtual const TCHAR* GetCommandLineArgument() override { return TEXT("aiawarenesstrace"); }
	//~ End TraceServices::IModule interface

private:
	static FName ModuleName;
};
