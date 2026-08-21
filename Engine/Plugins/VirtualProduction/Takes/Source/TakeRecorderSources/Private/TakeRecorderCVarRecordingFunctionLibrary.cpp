// Copyright Epic Games, Inc. All Rights Reserved.

#include "TakeRecorderCVarRecordingFunctionLibrary.h"

#include "HAL/IConsoleManager.h"
#include "TakeRecorderCVarsSource.h"
#include "TakeRecorderSource.h"
#include "TakeRecorderSources.h"

namespace UE::TakeRecorder::Private
{

static UTakeRecorderCVarsSource* GetCVarSource(UTakeRecorderSources& InSources)
{
	UTakeRecorderSource* const* ExistingSource = InSources.GetSources().FindByPredicate([](UTakeRecorderSource* InSource)
		{
			return IsValid(InSource) && InSource->IsA<UTakeRecorderCVarsSource>();
		}
	);
	return ExistingSource != nullptr ? Cast<UTakeRecorderCVarsSource>(*ExistingSource) : nullptr;
}

static void StartRecordingSourceIfRecording(UTakeRecorderSources& InSources, UTakeRecorderSource& InSource)
{
	if (InSources.IsRecording())
	{
		InSources.StartRecordingSource({ &InSource }, InSources.GetCachedFrameTime());
	}
}

} // namespace UE::TakeRecorder::Private

bool UTakeRecorderCVarRecordingFunctionLibrary::HasCVarSource(UTakeRecorderSources* InSources)
{
	return IsValid(InSources) && IsValid(UE::TakeRecorder::Private::GetCVarSource(*InSources));
}

UTakeRecorderSource* UTakeRecorderCVarRecordingFunctionLibrary::GetOrAddCVarSource(UTakeRecorderSources* InSources, bool bStartIfRecording)
{
	if (!IsValid(InSources))
	{
		return nullptr;
	}

	UTakeRecorderCVarsSource* Source = UE::TakeRecorder::Private::GetCVarSource(*InSources);
	if (!IsValid(Source))
	{
		Source = InSources->AddSource<UTakeRecorderCVarsSource>();
	}

	if (!IsValid(Source))
	{
		return nullptr;
	}

	if (bStartIfRecording && !Source->IsRecording())
	{
		UE::TakeRecorder::Private::StartRecordingSourceIfRecording(*InSources, *Source);
	}

	return Source;
}

bool UTakeRecorderCVarRecordingFunctionLibrary::StartRecordingCVar(UTakeRecorderSources* InSources, FName InCVar, bool bStartIfRecording)
{
	if (!IsValid(InSources))
	{
		return false;
	}

	// Checked before the source is fetched so an unresolvable name does not leave an empty CVar source on the take.
	if (IConsoleManager::Get().FindConsoleVariable(*InCVar.ToString()) == nullptr)
	{
		return false;
	}

	UTakeRecorderCVarsSource* Source = Cast<UTakeRecorderCVarsSource>(GetOrAddCVarSource(InSources, /*bStartIfRecording*/ false));
	if (!IsValid(Source))
	{
		return false;
	}

	bool bAdded = Source->AddCVar(InCVar);

	if (bStartIfRecording && !Source->IsRecording())
	{
		UE::TakeRecorder::Private::StartRecordingSourceIfRecording(*InSources, *Source);
	}

	return bAdded;
}

bool UTakeRecorderCVarRecordingFunctionLibrary::StopRecordingCVar(UTakeRecorderSources* InSources, FName InCVar)
{
	if (!IsValid(InSources))
	{
		return false;
	}

	UTakeRecorderCVarsSource* Source = UE::TakeRecorder::Private::GetCVarSource(*InSources);
	if (!IsValid(Source))
	{
		return false;
	}

	return Source->RemoveCVar(InCVar);
}

TSet<FName> UTakeRecorderCVarRecordingFunctionLibrary::GetRecordedCVars(UTakeRecorderSources* InSources)
{
	if (!IsValid(InSources))
	{
		return {};
	}

	UTakeRecorderCVarsSource* Source = UE::TakeRecorder::Private::GetCVarSource(*InSources);
	return IsValid(Source) ? Source->GetCVars() : TSet<FName>();
}
