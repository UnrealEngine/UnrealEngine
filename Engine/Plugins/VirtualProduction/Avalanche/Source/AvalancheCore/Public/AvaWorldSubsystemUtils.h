// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/DerivedFrom.h"
#include "Engine/World.h"
#include "Misc/AssertionMacros.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/UnrealTypeTraits.h"

#include <type_traits>

/**
 * Class to add some boilerplate functionality to world subsystems. Supports UObject and
 * non-UObject world contexts. If bInGenerateErrors is true, it will generate ensures.
 *
 * Example usage:
 *
 * Given a class that inherits from TAvaWorldUtility:
 *   class UMySubsystem : public UWorldSubsystem, public TAvaWorldSubsystemInterface<UMySubsystem>
 *
 * Then you can call Get using the subsystem class:
 *   UMySubsystem* Subsystem = UMySubsystem::Get(WorldContext);
 *
 * Without an inheriting class, you can use the utility struct directly:
 *   UMySubsystem* Subsystem = FAvaWorldSubsystemUtils::GetWorldSubstem<UMyOtherSubsystem>(WorldContext);
 */

struct CAvaWorldProvider
{
	template <typename T>
	auto Requires(UWorld*& OutWorld, const T& InObject) -> decltype(
		OutWorld = InObject.GetWorld()
	);
};

struct FAvaWorldSubsystemUtils
{
	template<UE::CDerivedFrom<UWorldSubsystem> InWorldSubsystemType, typename InWorldContextType>
		requires (TModels_V<CAvaWorldProvider, InWorldContextType>)
	static InWorldSubsystemType* GetWorldSubsystem(const InWorldContextType* InWorldContext, bool bInGenerateErrors = false)
	{
		if constexpr (std::is_base_of_v<UObject, InWorldContextType>)
		{
			if (!IsValid(InWorldContext))
			{
				if (bInGenerateErrors)
				{
					ensureMsgf(IsValid(InWorldContext), TEXT("Invalid world context object when trying to get %s subsystem."), *InWorldSubsystemType::StaticClass()->GetName());
				}

				return nullptr;
			}
		}
		else
		{
			if (!InWorldContext)
			{
				if (bInGenerateErrors)
				{
					ensureMsgf(InWorldContext, TEXT("Invalid world context object when trying to get %s subsystem."), *InWorldSubsystemType::StaticClass()->GetName());
				}

				return nullptr;
			}
		}

		UWorld* World = InWorldContext->GetWorld();

		if (!IsValid(World))
		{
			if (bInGenerateErrors)
			{
				ensureMsgf(IsValid(World), TEXT("Invalid world when trying to get %s subsystem."), *InWorldSubsystemType::StaticClass()->GetName());
			}

			return nullptr;
		}

		InWorldSubsystemType* Subsystem = World->GetSubsystem<InWorldSubsystemType>();

		if (!Subsystem && bInGenerateErrors)
		{
			ensureMsgf(Subsystem, TEXT("Subsystem %s missing from world."), *InWorldSubsystemType::StaticClass()->GetName());
		}

		return Subsystem;
	}
};

template<typename InWorldSubsystemType>
struct TAvaWorldSubsystemInterface
{
	template< typename InWorldContextType
		UE_REQUIRES(TModels_V<CAvaWorldProvider, InWorldContextType>)>
	static InWorldSubsystemType* Get(const InWorldContextType* InWorldContext, bool bInGenerateErrors = false)
	{
		return FAvaWorldSubsystemUtils::GetWorldSubsystem<InWorldSubsystemType, InWorldContextType>(InWorldContext, bInGenerateErrors);
	}

	template< typename InWorldContextType
		UE_REQUIRES(TModels_V<CAvaWorldProvider, InWorldContextType>)>
	static bool SupportsWorldType(InWorldContextType* InWorldContext)
	{
		if constexpr (std::is_base_of_v<UObject, InWorldContextType>)
		{
			if (!IsValid(InWorldContext))
			{
				return false;
			}
		}
		else
		{
			if (!InWorldContext)
			{
				return false;
			}
		}

		UWorld* World = InWorldContext->GetWorld();		
		return GetDefault<InWorldSubsystemType>()->ShouldCreateSubsystem(World);
	}
};
