// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioGameplayVolumeListener.h"
#include "AudioGameplayVolumeMutator.h"
#include "AudioGameplayVolumeSubsystem.h"
#include "Misc/App.h"

void FInterpolatedInteriorSettings::Apply(const FInteriorSettings& NewSettings)
{
	if (InteriorSettings != NewSettings)
	{
		InteriorStartTime = FApp::GetCurrentTime();
		if (NewSettings.bIsWorldSettings)
		{
			// If we're going to default world settings, use our previous / current interpolation times.
			InteriorEndTime = InteriorStartTime + InteriorSettings.InteriorTime;
			ExteriorEndTime = InteriorStartTime + InteriorSettings.ExteriorTime;
			InteriorLPFEndTime = InteriorStartTime + InteriorSettings.InteriorLPFTime;
			ExteriorLPFEndTime = InteriorStartTime + InteriorSettings.ExteriorLPFTime;
		}
		else
		{
			InteriorEndTime = InteriorStartTime + NewSettings.InteriorTime;
			ExteriorEndTime = InteriorStartTime + NewSettings.ExteriorTime;
			InteriorLPFEndTime = InteriorStartTime + NewSettings.InteriorLPFTime;
			ExteriorLPFEndTime = InteriorStartTime + NewSettings.ExteriorLPFTime;
		}

		InteriorSettings = NewSettings;
	}
}

float FInterpolatedInteriorSettings::Interpolate(double CurrentTime, double EndTime) const
{
	if (CurrentTime < InteriorStartTime)
	{
		return 0.0f;
	}

	if (CurrentTime >= EndTime)
	{
		return 1.0f;
	}

	float InterpValue = (float)((CurrentTime - InteriorStartTime) / (EndTime - InteriorStartTime));
	return FMath::Clamp(InterpValue, 0.0f, 1.0f);
}

void FInterpolatedInteriorSettings::UpdateInteriorValues()
{
	// Store the interpolation value, not the actual value
	double CurrentTime = FApp::GetCurrentTime();
	InteriorVolumeInterp = Interpolate(CurrentTime, InteriorEndTime);
	ExteriorVolumeInterp = Interpolate(CurrentTime, ExteriorEndTime);
	InteriorLPFInterp = Interpolate(CurrentTime, InteriorLPFEndTime);
	ExteriorLPFInterp = Interpolate(CurrentTime, ExteriorLPFEndTime);
}

void FAudioGameplayVolumeListener::Update(const FAudioProxyMutatorSearchResult& Result, const FVector& InPosition, uint32 InDeviceId)
{
	check(IsInAudioThread());

	Position = InPosition;

	PreviousProxies = MoveTemp(CurrentProxies);
	CurrentProxies = Result.VolumeSet;

	TSet<uint32> EnteredProxies = CurrentProxies.Difference(PreviousProxies);
	TSet<uint32> ExitedProxies = PreviousProxies.Difference(CurrentProxies);

	// Remove the mutators we were previously affected by and add the new ones if:
	// We are a new listener to this audio device OR if we have entered or exited any proxies
	bool bMutatorsOutOfDate = (OwningDeviceId != InDeviceId) || EnteredProxies.Num() || ExitedProxies.Num();

	if (bMutatorsOutOfDate)
	{
		OwningDeviceId = InDeviceId;

		// Call remove on all the mutators we were previously affected by 
		for (const TSharedPtr<FProxyVolumeMutator>& Mutator : ActiveMutators)
		{
			Mutator->Remove(*this);
		}

		// Now cache and apply the currently matching mutators.
		// Mutators are sorted by type (name) and descending priority, so we can quickly apply the highest priority mutators.
		ActiveMutators = Result.MatchingMutators;
		FName MutatorGroup;
		int32 CurrentPriority = INDEX_NONE;
		for (const TSharedPtr<FProxyVolumeMutator>& Mutator : ActiveMutators)
		{
			// If we encounter a new name, it's a new type - with the highest priority for that group
			if (!Mutator->MutatorName.IsEqual(MutatorGroup))
			{
				MutatorGroup = Mutator->MutatorName;
				CurrentPriority = Mutator->Priority;
			}

			// Lower priority mutators are ignored, we need to advance to the next named group
			if (Mutator->Priority < CurrentPriority)
			{
				continue;
			}

			Mutator->Apply(*this);
		}

		// Reapply interior from mutators
		InteriorSettings.Apply(Result.InteriorSettings);
	}

	// Update interpolation
	InteriorSettings.UpdateInteriorValues();
}
