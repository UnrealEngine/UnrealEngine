// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RL5Settings.h"

#include "HAL/IConsoleManager.h"
#include "RL5Module.h"
#include "UObject/Class.h"

#if WITH_EDITOR
#include "Interfaces/ITargetPlatform.h"
#include "PlatformInfo.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(RL5Settings)

namespace UE::RL5Module::Private
{
	static void SetByProjectSetting(const TCHAR* Name, int32 Value)
	{
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			Variable->Set(Value, ECVF_SetByProjectSetting);
		}
	}

	static void SetByProjectSetting(const TCHAR* Name, float Value)
	{
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			Variable->Set(Value, ECVF_SetByProjectSetting);
		}
	}

	static void SetByProjectSetting(const TCHAR* Name, const FString& Value)
	{
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			Variable->Set(*Value, ECVF_SetByProjectSetting);
		}
	}

	int64 EnumeratorValueOf(const UEnum& Enum, const FString& Name)
	{
		if (Name.IsEmpty())
		{
			return INDEX_NONE;
		}
		const int64 Value = Enum.GetValueByNameString(Name);
		if (Value == INDEX_NONE)
		{
			UE_LOGF(LogRL5, Warning, "%ls names no enumerator of %ls: it overrides nothing", *Name, *Enum.GetName());
		}
		return Value;
	}
}

FName URL5Settings::GetCategoryName() const
{
	return TEXT("Plugins");
}

#if WITH_EDITOR
void URL5Settings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	SetConsoleVariableDefaults();
}

ERL5FloatingPointType URL5Settings::GetFloatingPointType(const ITargetPlatform& Target) const
{
	switch (static_cast<ERL5CookedFloatingPointType>(FloatingPointType.GetValueForPlatform(*Target.IniPlatformName())))
	{
	case ERL5CookedFloatingPointType::Float:
		return ERL5FloatingPointType::Float;
	case ERL5CookedFloatingPointType::HalfFloat:
		return ERL5FloatingPointType::HalfFloat;
	default:
		return Target.GetPlatformInfo().PlatformGroupName == FName(TEXT("Desktop")) ? ERL5FloatingPointType::Float : ERL5FloatingPointType::HalfFloat;
	}
}

ERL5FloatingPointModel URL5Settings::GetFloatingPointModel(const ITargetPlatform& Target) const
{
	return FloatingPointModel.GetValueForPlatform(*Target.IniPlatformName()) == static_cast<int32>(ERL5FloatingPointModel::Fast) ? ERL5FloatingPointModel::Fast : ERL5FloatingPointModel::Precise;
}

ERL5InstructionSet URL5Settings::GetInstructionSet(const ITargetPlatform& Target) const
{
	const int32 Value = InstructionSet.GetValueForPlatform(*Target.IniPlatformName());
	return Value > static_cast<int32>(ERL5InstructionSet::Any) && Value <= static_cast<int32>(ERL5InstructionSet::NEON) ? static_cast<ERL5InstructionSet>(Value) : ERL5InstructionSet::Any;
}

ERL5InstructionSet URL5Settings::GetJointsLayoutInstructionSet(const ITargetPlatform& Target) const
{
	switch (static_cast<ERL5CookedJointsLayout>(JointsLayout.GetValueForPlatform(*Target.IniPlatformName())))
	{
	case ERL5CookedJointsLayout::SixteenRows:
		return ERL5InstructionSet::AVX;
	case ERL5CookedJointsLayout::EightRows:
		return ERL5InstructionSet::SSE;
	case ERL5CookedJointsLayout::FollowTheCookingMachine:
		return ERL5InstructionSet::Any;
	default:
	{
		// No target platform states its processor family: the platforms named run Arm (a Mac, Apple silicon), every other
		// x86 or x64. An Arm platform not named takes 8 Rows by its own value.
		const FString Name = Target.IniPlatformName();
		const bool bArm = Name == TEXT("Android") || Name == TEXT("IOS") || Name == TEXT("TVOS") || Name == TEXT("VisionOS") || Name == TEXT("LinuxArm64") || Name == TEXT("Mac");
		return bArm ? ERL5InstructionSet::SSE : ERL5InstructionSet::AVX;
	}
	}
}
#endif

void URL5Settings::SetConsoleVariableDefaults() const
{
	using namespace UE::RL5Module::Private;

	check(IsInGameThread());
	SetByProjectSetting(TEXT("a.RigLogic5.RepresentationPolicy"), StaticEnum<ERL5RepresentationPolicy>()->GetNameStringByValue(static_cast<int64>(RepresentationPolicy)));
	SetByProjectSetting(TEXT("a.RigLogic5.ResidencyEvictionDelay"), ResidencyEvictionDelay);
	SetByProjectSetting(TEXT("a.RigLogic5.ResidencyRetryDelay"), ResidencyRetryDelay);
	SetByProjectSetting(TEXT("a.RigLogic5.StreamInEditor"), bStreamInEditor ? 1 : 0);
}
