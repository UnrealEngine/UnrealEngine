// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AnalyticsProviderConfigurationDelegate.h"
#include "AnalyticsET.h"
#include "IAnalyticsProviderET.h"
#include "Logic/Services/Interfaces/ITelemetryService.h"

class FStandAloneTelemetry : public ITelemetryService
{
public:
	// InSessionAttributes are added to every event of the session.
	FStandAloneTelemetry(const FString& InUrl, const FGuid& InSessionID, TArray<FAnalyticsEventAttribute> InSessionAttributes = {});
	virtual ~FStandAloneTelemetry();
	virtual void Start(const FString& InCurrentStream) const override;
	virtual void BlockFlush(float InTimeout) const override;
	virtual void SubmitSucceeded(TArray<FAnalyticsEventAttribute>&& InAttribs) const override;
	virtual void CustomEvent(const FString& InEventId, const TArray<FAnalyticsEventAttribute>& InAttribs) const override;
	virtual void Exit() override;

private:
	TArray<FAnalyticsEventAttribute> WithSessionAttributes(TArray<FAnalyticsEventAttribute> InAttribs) const;

	TSharedPtr<IAnalyticsProviderET> Provider;
	TArray<FAnalyticsEventAttribute> SessionAttributes;
	bool bExiting = false;
};
