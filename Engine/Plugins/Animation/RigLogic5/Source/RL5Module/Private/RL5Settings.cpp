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
	return Value > static_cast<int32>(ERL5InstructionSet::Any) && Value <= static_cast<int32>(ERL5InstructionSet::NEON) ? static_cast<ERL5InstructionSet>(Value) : OfProcessorFamily(Target);
}

ERL5InstructionSet URL5Settings::GetCookedInstructionSet(const ITargetPlatform& Target) const
{
	switch (static_cast<ERL5CookedJointsLayout>(JointsLayout.GetValueForPlatform(*Target.IniPlatformName())))
	{
	case ERL5CookedJointsLayout::SixteenRows:
		return ERL5InstructionSet::AVX;
	case ERL5CookedJointsLayout::EightRows:
		return IsArm(Target) ? ERL5InstructionSet::NEON : ERL5InstructionSet::SSE;
	case ERL5CookedJointsLayout::FollowTheCookingMachine:
		return FRL5Configuration::OfPlatform(n2io::PersistentId(), nullptr).Resolved().InstructionSet;
	default:
		// An Arm platform IsArm does not name takes 8 Rows by its own value.
		return OfProcessorFamily(Target);
	}
}

FString URL5Settings::GetCompiledOnlyRefusal(const ITargetPlatform& Target) const
{
	const FString Platform = Target.IniPlatformName();
	if (static_cast<ERL5CookedJointsLayout>(JointsLayout.GetValueForPlatform(*Platform)) == ERL5CookedJointsLayout::FollowTheCookingMachine)
	{
		return FString::Printf(TEXT("its Cooked Content for %s is Compiled units only, and its Joints Layout follows the cooking machine, which need not be the target's: the compiled units would not all restore there"), *Platform);
	}
	return FString();
}

bool URL5Settings::IsArm(const ITargetPlatform& Target)
{
	const FString Name = Target.IniPlatformName();
	return Name == TEXT("Android") || Name == TEXT("IOS") || Name == TEXT("TVOS") || Name == TEXT("VisionOS") || Name == TEXT("LinuxArm64") || Name == TEXT("Mac")
		|| Name == TEXT("Switch") || Name == TEXT("Switch2");
}

ERL5InstructionSet URL5Settings::OfProcessorFamily(const ITargetPlatform& Target)
{
	return IsArm(Target) ? ERL5InstructionSet::NEON : ERL5InstructionSet::AVX;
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
