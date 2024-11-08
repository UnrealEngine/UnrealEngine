// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioMotorModelComponent.h"
#include "Engine.h"
#include "IAudioMotorSim.h"
#include "IAudioMotorSimOutput.h"
#include "Math/Color.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AudioMotorModelComponent)

namespace AudioMotorModelComponentPrivate	
{
	template <typename ParamType>
	void DebugPrintParam(const FName ParamName, ParamType Value, const FColor& TextColor)
	{
		static_assert(
		std::is_same_v<ParamType, float> ||
		std::is_same_v<ParamType, int32> ||
		std::is_same_v<ParamType, bool>,
		"Unsupported parameter type.");

		if(!GEngine)
		{
			return;
		}
		

		FString ParamNameAsString = ParamName.ToString();
		constexpr float TimeToDisplay = 0.f;
		uint64 DebugKey = GetTypeHash(ParamName.GetComparisonIndex()) + ParamName.GetNumber();

		
		// NOTE: This currently only supports the parameter types currently being used.
		// New cases will need to be added for new parameter types.
		if constexpr (std::is_same_v<ParamType, float>)
		{
			const FString Message = FString::Printf(TEXT("%s: %f"), *ParamNameAsString, Value);
			GEngine->AddOnScreenDebugMessage(DebugKey, TimeToDisplay, TextColor, Message);
		}
		else if constexpr (std::is_same_v<ParamType, int32>)
		{
			const FString Message = FString::Printf(TEXT("%s: %d"), *ParamNameAsString, Value);
			GEngine->AddOnScreenDebugMessage(DebugKey, TimeToDisplay, TextColor, Message);
		}
		else if constexpr (std::is_same_v<ParamType, bool>)
		{
			const FString Message = FString::Printf(TEXT("%s: %s"), *ParamNameAsString, Value ? TEXT("True") : TEXT("False"));
			GEngine->AddOnScreenDebugMessage(DebugKey, TimeToDisplay, TextColor, Message);
		}
	}
}

void UAudioMotorModelComponent::Update(const FAudioMotorSimInputContext& Input)
{
	CachedInputContext = Input;
	
	for(const FMotorSimEntry& Entry : SimComponents)
	{
		if(Entry.Sim && Entry.Sim->GetEnabled())
		{
			Entry.Sim->Update(CachedInputContext, CachedRuntimeContext);
		}
	}

	for(TScriptInterface<IAudioMotorSimOutput>& Component : AudioComponents)
	{
		if(Component)
		{
			Component->Update(CachedInputContext, CachedRuntimeContext);
		}
	}
}
	
void UAudioMotorModelComponent::Reset()
{
	for(FMotorSimEntry& Entry : SimComponents)
	{
		if(Entry.Sim)
		{
			Entry.Sim->Reset();
		}
	}
}

void UAudioMotorModelComponent::StartOutput()
{
	for(TScriptInterface<IAudioMotorSimOutput> Component : AudioComponents)
	{
		if(Component)
		{
			Component->StartOutput();
		}
	}
}
	
void UAudioMotorModelComponent::StopOutput()
{
	for(TScriptInterface<IAudioMotorSimOutput> Component : AudioComponents)
	{
		if(Component)
		{
			Component->StopOutput();
		}
	}
}

void UAudioMotorModelComponent::AddMotorAudioComponent(TScriptInterface<IAudioMotorSimOutput> InComponent)
{
	if(InComponent)
	{
		AudioComponents.Add(InComponent);
	}
}
	
void UAudioMotorModelComponent::RemoveMotorAudioComponent(TScriptInterface<IAudioMotorSimOutput> InComponent)
{
	if(InComponent)
	{
		AudioComponents.Remove(InComponent);
	}
}
	
void UAudioMotorModelComponent::AddMotorSimComponent(TScriptInterface<IAudioMotorSim> InComponent, const int32 SortOrder)
{
	const FMotorSimEntry NewEntry = {InComponent, SortOrder};
	
	for(auto SimIt = SimComponents.CreateIterator(); SimIt; ++SimIt)
	{
		if(SimIt->SortOrder > SortOrder)
		{
			const int32 Index = SimIt.GetIndex();
			if(SimIt.GetIndex() == 0)
			{
				SimComponents.Insert(NewEntry, 0);
				return;
			}
			
			SimComponents.Insert(NewEntry, Index);
			return;
		}
	}
	
	SimComponents.Add(NewEntry);
}
	
void UAudioMotorModelComponent::RemoveMotorSimComponent(TScriptInterface<IAudioMotorSim> InComponent)
{
	for(auto SimIt = SimComponents.CreateIterator(); SimIt; ++SimIt)
	{
		if(SimIt->Sim == InComponent)
		{
			SimIt.RemoveCurrent();
			return;
		}
	}
}

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
void UAudioMotorModelComponent::DebugPrintRuntimeInfo() const
{
	if(GEngine)
	{
		return;
	}
	
	const FColor TextColor = FColor::Red;
	
	AudioMotorModelComponentPrivate::DebugPrintParam("RPM", CachedRuntimeContext.Rpm, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("Gear", CachedRuntimeContext.Gear, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("Volume", CachedRuntimeContext.Volume, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("Is Shifting", CachedRuntimeContext.bShifting, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("Pitch", CachedRuntimeContext.Pitch, TextColor);
	
	const uint64 HeaderDebugKey = PointerHash("DebugPrintRuntimeInfo");
	FString HeaderDebugMessage = FString::Printf(TEXT("=== [%s] Audio Motor Model Component Runtime Info ==="), *this->GetFName().ToString());
	GEngine->AddOnScreenDebugMessage(HeaderDebugKey, 0.f,  TextColor, HeaderDebugMessage);
}

void UAudioMotorModelComponent::DebugPrintInputContext() const
{
	if(GEngine)
	{
		return;
	}
	
	const FColor TextColor = FColor::Red;
	
	AudioMotorModelComponentPrivate::DebugPrintParam("DeltaTime", CachedInputContext.DeltaTime, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("Throttle", CachedInputContext.Throttle, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("Brake", CachedInputContext.Brake, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("Speed", CachedInputContext.Speed, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("ForwardSpeed", CachedInputContext.ForwardSpeed, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("SideSpeed", CachedInputContext.SideSpeed, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("UpSpeed", CachedInputContext.UpSpeed, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("SurfaceFrictionModifier", CachedInputContext.SurfaceFrictionModifier, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("MotorFrictionModifier", CachedInputContext.MotorFrictionModifier, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("Boost", CachedInputContext.Boost, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("bDriving", CachedInputContext.bDriving, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("bGrounded", CachedInputContext.bGrounded, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("bCanShift", CachedInputContext.bCanShift, TextColor);
	AudioMotorModelComponentPrivate::DebugPrintParam("bClutchEngaged", CachedInputContext.bClutchEngaged, TextColor);
	
	const uint64 HeaderDebugKey = PointerHash("DebugPrintInputContext");
	FString HeaderDebugMessage = FString::Printf(TEXT("=== [%s] Audio Motor Model Input Context ==="), *this->GetFName().ToString());
	GEngine->AddOnScreenDebugMessage(HeaderDebugKey, 0.f,  TextColor, HeaderDebugMessage);
}

#endif