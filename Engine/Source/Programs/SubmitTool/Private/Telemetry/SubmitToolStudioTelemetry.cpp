// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubmitToolStudioTelemetry.h"
#include "Logging/SubmitToolLog.h"
#include "Version/AppVersion.h"
#include "AnalyticsEventAttribute.h"
#include "CommandLine/CmdLineParameters.h"
#include "StudioTelemetry.h"

const FName SpanId = TEXT("SubmitTool.Session");

FSubmitToolStudioTelemetry::FSubmitToolStudioTelemetry(TArray<FAnalyticsEventAttribute> InSessionAttributes)
	: SessionAttributes(MoveTemp(InSessionAttributes))
{
	FStudioTelemetry::Get().StartSession();	
	FStudioTelemetry::Get().StartSpan(SpanId, SessionAttributes);
}

FSubmitToolStudioTelemetry::~FSubmitToolStudioTelemetry()
{
	FStudioTelemetry::Get().EndSpan(SpanId, SessionAttributes);
	FStudioTelemetry::Get().EndSession();
}

TArray<FAnalyticsEventAttribute> FSubmitToolStudioTelemetry::WithSessionAttributes(TArray<FAnalyticsEventAttribute> InAttribs) const
{
	InAttribs.Append(SessionAttributes);
	return InAttribs;
}

void FSubmitToolStudioTelemetry::Start(const FString& InCurrentStream) const
{
	FStudioTelemetry::Get().RecordEvent(
		TEXT("SubmitTool.StandAlone.Start"),
		WithSessionAttributes(MakeAnalyticsEventAttributeArray(
			TEXT("Version"), FAppVersion::GetVersion(),
			TEXT("Stream"), InCurrentStream,
			TEXT("Headless"), FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::Validate),
			TEXT("AutoSubmit"), FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::AutoSubmit)
		))
	);
}

void FSubmitToolStudioTelemetry::BlockFlush(float InTimeout) const
{
	FStudioTelemetry::Get().FlushEvents();
}
void FSubmitToolStudioTelemetry::CustomEvent(const FString& InEventId, const TArray<FAnalyticsEventAttribute>& InAttribs) const
{
	if (!bExiting)
	{
		FStudioTelemetry::Get().RecordEvent(InEventId, WithSessionAttributes(InAttribs));
	}
}

void FSubmitToolStudioTelemetry::Exit()
{
	bExiting = true;
	FStudioTelemetry::Get().RecordEvent(
		TEXT("SubmitTool.StandAlone.Exit"),
		WithSessionAttributes(MakeAnalyticsEventAttributeArray(
			TEXT("Version"), FAppVersion::GetVersion()
		))
	);
}

void FSubmitToolStudioTelemetry::SubmitSucceeded(TArray<FAnalyticsEventAttribute>&& InAttribs) const
{
	if (!bExiting)
	{ 
		FStudioTelemetry::Get().RecordEvent(
			TEXT("SubmitTool.StandAlone.Submit.Succeeded"),
			WithSessionAttributes(AppendAnalyticsEventAttributeArray(
				InAttribs,
				TEXT("Version"), FAppVersion::GetVersion()
			))
		);
	}
}