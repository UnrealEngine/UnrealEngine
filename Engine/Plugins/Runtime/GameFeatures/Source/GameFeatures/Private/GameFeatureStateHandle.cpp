// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameFeatureStateHandle.h"
#include "GameFeatureStateHandleInternal.h"
#include "GameFeatureStateHandleReferenceController.h"
#include "GameFeaturesSubsystem.h"

FGameFeatureStateHandle FGameFeatureStateHandle::Create(const FString& Owner, EGameFeatureStateHandleOptions Options)
{
	FGameFeatureStateHandle Handle;

	if (FGameFeatureStateHandleReferenceController::Get().IsLifetimeControlEnabled())
	{
		Handle.UniqueId = FGuid::NewGuid();
		Handle.Owner    = Owner;
		Handle.Options  = Options;

		FGameFeatureStateHandleReferenceController::Get().RegisterNewStateHandle(Handle);
	}

	return Handle;
}

void FGameFeatureStateHandle::Invalidate()
{
	UniqueId.Invalidate();
}

void FGameFeatureStateHandle::TakeOwnership(FGameFeatureStateHandle& FromStateHandle)
{
	if (*this == FromStateHandle)
	{
		return;
	}

	FGameFeatureStateHandleReferenceController::Get().MergeGameFeatureStateHandle(FromStateHandle, *this);
	FGameFeatureStateHandleReferenceController::Get().UnregisterStateHandle(FromStateHandle); // removes from the internal list + invalidates the StateHandle
}

FString FGameFeatureStateHandle::GetOwner() const
{
	return Owner;
}

FString FGameFeatureStateHandle::ToString() const
{
	return Owner + TEXT(" ") + UniqueId.ToString(EGuidFormats::DigitsWithHyphensInParentheses);
}

bool FGameFeatureStateHandle::IsValid() const
{
	return UniqueId.IsValid();
}

bool FGameFeatureStateHandle::TrackDependencies() const
{
	return EnumHasAnyFlags(Options, EGameFeatureStateHandleOptions::TrackDependencies);
}

bool FGameFeatureStateHandle::KeepRegistered() const
{
	return EnumHasAnyFlags(Options, EGameFeatureStateHandleOptions::KeepRegistered);
}

bool FGameFeatureStateHandle::operator==(const FGameFeatureStateHandle& Other) const
{
	return UniqueId == Other.UniqueId;
}

uint32 GetTypeHash(const FGameFeatureStateHandle& StateHandle)
{
	return GetTypeHash(StateHandle.UniqueId);
}

FGameFeatureStateHandleInternal::~FGameFeatureStateHandleInternal()
{
	// if we failed this we are leaking GameFeaturePlugins ref counts
	// ensureMsgf(StateHandleData.IsEmpty(), TEXT("[FGameFeatureStateHandle] We are leaking %i GFPs and need to call \"ResetGameFeatureStateHandle\" to clear these ref counts up"), StateHandleData.Num());
}

void FGameFeatureStateHandleInternal::TakeOwnership(FGameFeatureStateHandleInternal& StateHandle)
{
	StateHandleData.Append(StateHandle.StateHandleData);
	StateHandle.Empty();
}

void FGameFeatureStateHandleInternal::AddOrUpdateOwnershipIfHighestDestState(const FString& PluginURL, EGameFeaturePluginState DestPluginState)
{
	EGameFeaturePluginState& PluginState = StateHandleData.FindOrAdd(PluginURL);
	if (DestPluginState > PluginState)
	{
		PluginState = DestPluginState;
	}
}

const TArray<FString> FGameFeatureStateHandleInternal::GetPlugins() const
{
	TArray<FString> OutPlugins;
	StateHandleData.GetKeys(OutPlugins);

	return OutPlugins;
}

int FGameFeatureStateHandleInternal::GetPluginCount() const
{
	return StateHandleData.Num();
}

void FGameFeatureStateHandleInternal::Remove(const FString& PluginURL)
{
	StateHandleData.Remove(PluginURL);
}

// Should only be called after you ResetGameFeatureStateHandle, otherwise you will leak references
void FGameFeatureStateHandleInternal::Empty()
{
	StateHandleData.Empty();
}

bool FGameFeatureStateHandleInternal::IsEmpty() const
{
	return StateHandleData.IsEmpty();
}

FString FGameFeatureStateHandleInternal::ToString() const
{
	TStringBuilder<512> Out;
	Out.Appendf(TEXT("(%i) ("), StateHandleData.Num());
	for (const TPair<FString, EGameFeaturePluginState>& StateHandle : StateHandleData)
	{
		FGameFeaturePluginIdentifier GFPId(StateHandle.Key);
		Out.Appendf(TEXT("%s (%s) "), *FString(GFPId.GetPluginName()), *UE::GameFeatures::ToString(StateHandle.Value));
	}
	Out.Appendf(TEXT(")"));

	return Out.ToString();
}
