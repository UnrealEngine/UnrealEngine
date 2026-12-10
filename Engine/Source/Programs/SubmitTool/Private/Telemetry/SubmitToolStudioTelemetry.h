// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logic/Services/Interfaces/ITelemetryService.h"

class FSubmitToolStudioTelemetry : public ITelemetryService
{
public:
	// InSessionAttributes are added to every event of the session.
	explicit FSubmitToolStudioTelemetry(TArray<FAnalyticsEventAttribute> InSessionAttributes = {});
	virtual ~FSubmitToolStudioTelemetry();
	virtual void Start(const FString& InCurrentStream) const override;
	virtual void BlockFlush(float InTimeout) const override;
	virtual void SubmitSucceeded(TArray<FAnalyticsEventAttribute>&& InAttribs) const override;
	virtual void CustomEvent(const FString& InEventId, const TArray<FAnalyticsEventAttribute>& InAttribs) const override;
	virtual void Exit() override;

private:
	TArray<FAnalyticsEventAttribute> WithSessionAttributes(TArray<FAnalyticsEventAttribute> InAttribs) const;

	TArray<FAnalyticsEventAttribute> SessionAttributes;
	bool bExiting = false;
};
