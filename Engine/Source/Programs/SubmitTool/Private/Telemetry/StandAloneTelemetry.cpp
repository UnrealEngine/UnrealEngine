// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StandAloneTelemetry.h"
#include "Misc/Build.h"
#include "Logging/SubmitToolLog.h"
#include "Version/AppVersion.h"
#include "AnalyticsEventAttribute.h"
#include "CommandLine/CmdLineParameters.h"

FStandAloneTelemetry::FStandAloneTelemetry(const FString& InUrl, const FGuid& InSessionID, TArray<FAnalyticsEventAttribute> InSessionAttributes)
	: SessionAttributes(MoveTemp(InSessionAttributes))
{
	FAnalyticsET::Config Config;

#if defined(SUBMIT_TOOL_PRERELEASE)
	Config.APIKeyET = TEXT("SubmitToolStandalone.PreRelease");
#elif defined(SUBMIT_TOOL_RELEASE)
	Config.APIKeyET = TEXT("SubmitToolStandalone.Live");
#else
	Config.APIKeyET = TEXT("SubmitToolStandalone.Source");
#endif

	Config.APIServerET = InUrl;

	// This will become the AppVersion URL parameter. It can be whatever makes sense for your app.
	Config.AppVersionET = FAppVersion::GetVersion();

	// This will become the Environment URL parameter. It can be arbitrary.
	Config.AppEnvironment = TEXT("SubmitTool.Standalone");

	// There are other things to configure, but the default are usually fine.

	Provider = FAnalyticsET::Get().CreateAnalyticsProvider(Config);
	checkf(Provider.IsValid(), TEXT("Failure constructing analytics provider!"));

	Provider->SetUserID(InSessionID.ToString());
}

FStandAloneTelemetry::~FStandAloneTelemetry()
{

}

TArray<FAnalyticsEventAttribute> FStandAloneTelemetry::WithSessionAttributes(TArray<FAnalyticsEventAttribute> InAttribs) const
{
	InAttribs.Append(SessionAttributes);
	return InAttribs;
}

void FStandAloneTelemetry::Start(const FString& InCurrentStream) const
{
	Provider->RecordEvent(
		TEXT("SubmitTool.StandAlone.Start"),
		WithSessionAttributes(MakeAnalyticsEventAttributeArray(
			TEXT("Version"), FAppVersion::GetVersion(),
			TEXT("Stream"), InCurrentStream,
			TEXT("Headless"), FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::Validate),
			TEXT("AutoSubmit"), FCmdLineParameters::Get().Contains(FSubmitToolCmdLine::AutoSubmit)
		))
	);
}

void FStandAloneTelemetry::BlockFlush(float InTimeout) const
{
	Provider->BlockUntilFlushed(InTimeout);
}

void FStandAloneTelemetry::CustomEvent(const FString& InEventId, const TArray<FAnalyticsEventAttribute>& InAttribs) const
{
	if (bExiting)
	{
		return;
	}

	Provider->RecordEvent(InEventId, WithSessionAttributes(InAttribs));
}

void FStandAloneTelemetry::Exit()
{
	bExiting = true;

	Provider->RecordEvent(
		TEXT("SubmitTool.StandAlone.Exit"),
		WithSessionAttributes(MakeAnalyticsEventAttributeArray(
			TEXT("Version"), FAppVersion::GetVersion()
		))
	);
}

void FStandAloneTelemetry::SubmitSucceeded(TArray<FAnalyticsEventAttribute>&& InAttribs) const
{
	if (bExiting)
	{
		return;
	}

	Provider->RecordEvent(
		TEXT("SubmitTool.StandAlone.Submit.Succeeded"),
		WithSessionAttributes(AppendAnalyticsEventAttributeArray(
			InAttribs,
			TEXT("Version"), FAppVersion::GetVersion()
		))
	);
}
