// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/NavigationStructScriptMethods.h"

#include "Kismet/KismetSystemLibrary.h"
#include "NavigationSystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NavigationStructScriptMethods)

namespace UE::Navigation::Private
{
	// Agents are addressed by their position in the project settings' Supported Agents. A project with none configured runs
	// on the fallback agent UNavigationSystemV1::ApplySupportedAgentsFilter adds; the details customization lists no row for
	// it, but it is accepted here, otherwise its navmesh could never be selected by name.
	static TArray<FName> ProjectAgentNames()
	{
		TArray<FName> AgentNames = UNavigationSystemV1::GetSupportedAgentNames();
		if (AgentNames.IsEmpty())
		{
			AgentNames.Add(FNavDataConfig().Name);
		}
		return AgentNames;
	}

	static int32 NumSelectableAgents(const TArray<FName>& AgentNames)
	{
		return FMath::Min(AgentNames.Num(), FNavAgentSelector::AgentsMaxCount);
	}

	static constexpr int32 NumFilterFlags = 16;
	static_assert(NumFilterFlags == sizeof(FNavigationFilterFlags::Packed) * 8, "set_flag ranges over every bit of the packed flags");
}

TArray<FName> UNavigationStructScriptMethods::GetNavAgentSelectorSelectedAgentNames(const FNavAgentSelector& Selector)
{
	const TArray<FName> AgentNames = UE::Navigation::Private::ProjectAgentNames();
	const int32 NumAgents = UE::Navigation::Private::NumSelectableAgents(AgentNames);

	TArray<FName> Selected;
	for (int32 AgentIndex = 0; AgentIndex < NumAgents; ++AgentIndex)
	{
		if (Selector.Contains(AgentIndex))
		{
			Selected.Add(AgentNames[AgentIndex]);
		}
	}
	return Selected;
}

void UNavigationStructScriptMethods::SetNavAgentSelectorAgentSelected(FNavAgentSelector& Selector, const FName AgentName, const bool bSelected)
{
	const TArray<FName> AgentNames = UE::Navigation::Private::ProjectAgentNames();
	const int32 NumAgents = UE::Navigation::Private::NumSelectableAgents(AgentNames);

	// duplicate names: the first one wins
	int32 AgentIndex = INDEX_NONE;
	if (!AgentName.IsNone())
	{
		for (int32 Index = 0; Index < NumAgents; ++Index)
		{
			if (AgentNames[Index] == AgentName)
			{
				AgentIndex = Index;
				break;
			}
		}
	}

	if (AgentIndex == INDEX_NONE)
	{
		TArray<FString> KnownNames;
		for (int32 Index = 0; Index < NumAgents; ++Index)
		{
			KnownNames.Add(AgentNames[Index].ToString());
		}
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Agent '%s' is not one of the project's supported agents: %s")
			, *AgentName.ToString(), *FString::Join(KnownNames, TEXT(", "))));
		return;
	}

	if (bSelected)
	{
		Selector.Set(AgentIndex);
	}
	else
	{
		// in range: NumSelectableAgents caps AgentIndex below AgentsMaxCount
		Selector.PackedBits &= ~(1u << AgentIndex);
	}
	// an uninitialized selector is overwritten from the legacy bSupportsAgentN flags when a NavArea registers it
	Selector.MarkInitialized();
}

void UNavigationStructScriptMethods::SetNavAgentSelectorAllAgents(FNavAgentSelector& Selector, const bool bSelected)
{
	Selector.PackedBits = FNavAgentSelector::InitializedBit | (bSelected ? FNavAgentSelector::AllAgentsMask : 0u);
}

TArray<int32> UNavigationStructScriptMethods::GetNavigationFilterFlagIndices(const FNavigationFilterFlags& Flags)
{
	TArray<int32> Indices;
	for (int32 FlagIndex = 0; FlagIndex < UE::Navigation::Private::NumFilterFlags; ++FlagIndex)
	{
		if (Flags.Packed & (1u << FlagIndex))
		{
			Indices.Add(FlagIndex);
		}
	}
	return Indices;
}

void UNavigationStructScriptMethods::SetNavigationFilterFlag(FNavigationFilterFlags& Flags, const int32 FlagIndex, const bool bSet)
{
	if (FlagIndex < 0 || FlagIndex >= UE::Navigation::Private::NumFilterFlags)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Flag index %d is outside 0-%d")
			, FlagIndex, UE::Navigation::Private::NumFilterFlags - 1));
		return;
	}

	const uint16 Bit = static_cast<uint16>(1u << FlagIndex);
	if (bSet)
	{
		Flags.Packed |= Bit;
	}
	else
	{
		Flags.Packed &= static_cast<uint16>(~Bit);
	}
}
