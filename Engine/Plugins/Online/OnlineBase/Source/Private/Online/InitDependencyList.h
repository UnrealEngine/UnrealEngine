// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Online/OnlineBase.h"

#include "Containers/Ticker.h"

class FInitDependencyList  final
{
public:
	FInitDependencyList(const FString& InConfigSection);
	~FInitDependencyList();

	bool IsReady();
	void NotifyDependencyResolved(FName Dependency);

private:
	void LoadConfig();
	void SignalReady();

	void ScheduleUpdateLog();
	void CancelUpdateLog();
	bool OnUpdateLogTimerElapsed(float Dt);

	FString ConfigSection;
	TSet<FName> WaitingDependencies;
	double InitStartTime;
	double LogFrequencySeconds;
	FTSTicker::FDelegateHandle LogTimerDelegateHandle;
};
