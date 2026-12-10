// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TakeRecorderCVarRecordingFunctionLibrary.h"

#include "HAL/IConsoleManager.h"
#include "TakeRecorderCVarsSource.h"
#include "TakeRecorderSource.h"
#include "TakeRecorderSources.h"
#include "Templates/UnrealTemplate.h"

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

/**
 * Implementation function to start recording the CVar with name InCVar into InSources. Runs AddFunc after retrieving the CVar source to allow custom addition logic to the source.
 * Once successfully added and if bStartIfRecording is true, will call StartRecordingSourceIfRecording on the CVar source.
 * AddFunc is invoked at most once.
 */
static bool StartRecordingCVarImpl(
	UTakeRecorderSources* InSources,
	FName InCVar,
	bool bStartIfRecording,
	TFunctionRef<bool(FName, UTakeRecorderCVarsSource&)> AddFunc)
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

	UTakeRecorderCVarsSource* Source = Cast<UTakeRecorderCVarsSource>(UTakeRecorderCVarRecordingFunctionLibrary::GetOrAddCVarSource(InSources, /*bStartIfRecording*/ false));
	if (!IsValid(Source))
	{
		return false;
	}

	bool bAdded = AddFunc(InCVar, *Source);

	if (bStartIfRecording && !Source->IsRecording())
	{
		StartRecordingSourceIfRecording(*InSources, *Source);
	}

	return bAdded;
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
	return UE::TakeRecorder::Private::StartRecordingCVarImpl(InSources, InCVar, bStartIfRecording,
		[](FName CVar, UTakeRecorderCVarsSource& InSource)
		{
			return InSource.AddCVar(CVar);
		});
}

bool UTakeRecorderCVarRecordingFunctionLibrary::StartRecordingCVarWithGetter(UTakeRecorderSources* InSources, FName InCVar, TFunction<FString()> InValueFunc, bool bStartIfRecording)
{
	return UE::TakeRecorder::Private::StartRecordingCVarImpl(InSources, InCVar, bStartIfRecording,
		[&InValueFunc](FName CVar, UTakeRecorderCVarsSource& InSource)
		{
			return InSource.AddCVar(CVar, MoveTemp(InValueFunc));
		});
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
