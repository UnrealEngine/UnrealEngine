// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RL5ImageExtension.h"

#include "DNA3Image.h"
#include "DNA3Module.h"
#include "DNA3VendoredRevisions.h"
#include "HAL/IConsoleManager.h"
#include "RL5Configuration.h"
#include "RL5Result.h"
#include "RL5RigLogic.h"
#include "UObject/UObjectGlobals.h"

#include "RL5Module.h"
#include "RL5Settings.h"

#if WITH_EDITOR
#include "Cooker/CookDependency.h"
#include "Cooker/CookDependencyContext.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Serialization/CompactBinary.h"
#include "UObject/Class.h"
#include "UObject/ObjectSaveContext.h"
#endif

namespace UE::RL5Module::Private
{
	// Read where a residency is made, which keeps it (turned to Source by a refused compiled unit, never back), and by a
	// cook's dump. URL5Settings::RepresentationPolicy sets it at the project setting's priority.
	static TAutoConsoleVariable<FString> CVarRepresentationPolicy(
		TEXT("a.RigLogic5.RepresentationPolicy"),
		TEXT(""),
		TEXT("How every DNA3 asset's rig made from here on, and every cook from here on, takes its units; overrides the project setting RigLogic 5 > Representation Policy; empty: Compiled.\n")
		TEXT("Compiled: a cook dumps the compiled units of each target into the asset and a rig restores a module from its compiled units where they are accepted, else compiles it from its source units.\n")
		TEXT("Source: a cook writes the asset's own image and a rig compiles every module from its source units."),
		ECVF_Default);

	rl5::UnitRepresentation RepresentationPolicy()
	{
		const int64 Policy = EnumeratorValueOf(*StaticEnum<ERL5RepresentationPolicy>(), CVarRepresentationPolicy.GetValueOnGameThread());
		return Policy == static_cast<int64>(ERL5RepresentationPolicy::Source) ? rl5::UnitRepresentation::Source : rl5::UnitRepresentation::Compiled;
	}

#if WITH_EDITOR
	// The code a cook's package is made by: the RigLogic 5 revision the compiled units are dumped by, and the form of the
	// configuration the package carries.
	static void HashRigLogic5Revision(FCbFieldViewIterator, UE::Cook::FCookDependencyContext& Context)
	{
		Context.Update(DNA3LIB_RIGLOGIC5_REVISION, sizeof(DNA3LIB_RIGLOGIC5_REVISION) - 1);
		const uint8 Form = FRL5Configuration::CookedConfigurationForm;
		Context.Update(&Form, sizeof(Form));
	}
#endif
}

#if WITH_EDITOR
UE_COOK_DEPENDENCY_FUNCTION(HashRigLogic5Revision, UE::RL5Module::Private::HashRigLogic5Revision);
#endif

const n2io::ImageFilter* FRL5ImageExtension::GetInlineUnits() const
{
	return &InlineUnits;
}

FDNA3AssetSettings FRL5ImageExtension::GetProjectSettings(FName PlatformName) const
{
	const URL5Settings* Settings = GetDefault<URL5Settings>();
	return FDNA3AssetSettings(Settings->MinLOD, Settings->MaxLOD, Settings->ResidencyPolicy, Settings->EvictionPolicy, PlatformName);
}

#if WITH_EDITOR
FDNA3CookedImage FRL5ImageExtension::CookImage(const FDNA3Image& SourceImage, n2io::PersistentId Composition, const ITargetPlatform* Target) const
{
	check(IsInGameThread());
	if (UE::RL5Module::Private::RepresentationPolicy() == rl5::UnitRepresentation::Source)
	{
		return FDNA3CookedImage();
	}
	pma::MemoryResource* const Scratch = FDNA3Module::Get().GetMemoryResources()->Get(EDNA3MemoryCategory::Scratch);
	const FRL5Configuration Configuration = GetDumpConfiguration(Composition, Target);
	if (Target != nullptr)
	{
		UE_LOGF(LogRL5, Log, "compiled units are cooked for %ls in %ls, in the joints block layout of %ls", *Target->IniPlatformName(),
			Configuration.FloatingPointType == ERL5FloatingPointType::Float ? TEXT("Float") : TEXT("HalfFloat"),
			*StaticEnum<ERL5InstructionSet>()->GetNameStringByValue(static_cast<int64>(Configuration.InstructionSet)));
	}
	return FRL5RigLogic::DumpCompiledUnits(SourceImage.GetBytes(), Configuration, Scratch);
}

FString FRL5ImageExtension::ValidateCookedImage(const FDNA3Image& Cooked, n2io::PersistentId Composition, const ITargetPlatform* Target) const
{
	check(IsInGameThread());
	const FDNA3LockedImage Locked = Cooked.TryLock();
	FRL5Configuration Configuration = GetDumpConfiguration(Composition, Target);
	// The storage type this machine's rig runs Configuration under is the one its dump states; a rig's Stats is the library's
	// one reading of it, so each check makes one rig of Cooked. The asked type, not the resolved one, would refuse every dump
	// of a machine that resolves it to the other.
	const TValueOrError<TSharedRef<FRL5RigLogic>, rl5::Result> Rig = FRL5RigLogic::Create(Locked, Configuration);
	if (Rig.HasError())
	{
		return FString::Printf(TEXT("the create refused: %s"), *UE::RL5Module::Private::DescribeResult(Rig.GetError(), &Locked.GetDNA()));
	}
	Configuration.FloatingPointType = static_cast<ERL5FloatingPointType>(Rig.GetValue()->GetStats(nullptr).floatingPointType);
	const rl5::Result Result = UE::RL5Module::Private::ValidateCompiledUnits(Locked, Configuration, rl5::CompiledUnitCheck::StorageType);
	return Result.status == rl5::Status::Ok ? FString() : FString::Printf(TEXT("the StorageType check refused: %s"), *UE::RL5Module::Private::DescribeResult(Result));
}

FRL5Configuration FRL5ImageExtension::GetDumpConfiguration(n2io::PersistentId Composition, const ITargetPlatform* Target) const
{
	FRL5Configuration Result = FRL5Configuration::OfPlatform(Composition, Target);
	Result.InstructionSet = GetDefault<URL5Settings>()->GetJointsLayoutInstructionSet(Target != nullptr ? *Target : *GetTargetPlatformManagerRef().GetRunningTargetPlatform());
	Result.FloatingPointModel = FRL5Configuration().FloatingPointModel;
	return Result;
}

FString FRL5ImageExtension::GetCookKey(const ITargetPlatform* Target) const
{
	check(IsInGameThread());
	// Every field DumpCompiledUnits takes but the composition, which DNA3's part of the key holds, and the floating point
	// model, which GetDumpConfiguration holds at its default.
	const FRL5Configuration Configuration = GetDumpConfiguration(n2io::PersistentId(), Target);
	return FString::Printf(TEXT("RigLogic5=%hs ConfigurationForm=%d Policy=%d Rotation=%d Pruning=%g,%g,%g GUIMapping=%llu:%llu InstructionSet=%d FloatingPointType=%d Prefetch=%d"),
		DNA3LIB_RIGLOGIC5_REVISION, static_cast<int32>(FRL5Configuration::CookedConfigurationForm), static_cast<int32>(UE::RL5Module::Private::RepresentationPolicy()), static_cast<int32>(Configuration.RotationType),
		static_cast<double>(Configuration.TranslationPruningThreshold), static_cast<double>(Configuration.RotationPruningThreshold),
		static_cast<double>(Configuration.ScalePruningThreshold), static_cast<unsigned long long>(Configuration.GUIMapping.hi),
		static_cast<unsigned long long>(Configuration.GUIMapping.lo), static_cast<int32>(Configuration.InstructionSet),
		static_cast<int32>(Configuration.FloatingPointType), Configuration.bPrefetch ? 1 : 0);
}

TArray<uint8> FRL5ImageExtension::GetCookedConfiguration(const ITargetPlatform* Target) const
{
	check(IsInGameThread());
	return FRL5Configuration::OfPlatform(n2io::PersistentId(), Target).ToCookedConfiguration();
}

TArray<UE::Cook::FCookDependency, TInlineAllocator<3>> FRL5ImageExtension::GetCookDependencies(const ITargetPlatform* Target) const
{
	TArray<UE::Cook::FCookDependency, TInlineAllocator<3>> Dependencies;
	Dependencies.Add(UE::Cook::FCookDependency::Function(UE_COOK_DEPENDENCY_FUNCTION_CALL(HashRigLogic5Revision), FCbFieldIterator()));
	Dependencies.Add(UE::Cook::FCookDependency::ConsoleVariable(TEXT("a.RigLogic5.RepresentationPolicy"), Target, true));
	Dependencies.Add(UE::Cook::FCookDependency::SettingsObject(GetDefault<URL5Settings>()));
	return Dependencies;
}

void FRL5ImageExtension::OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext) const
{
	if (CookEvent != UE::Cook::ECookEvent::PlatformCookDependencies || !CookContext.IsCooking())
	{
		return;
	}
	for (UE::Cook::FCookDependency& Dependency : GetCookDependencies(CookContext.GetTargetPlatform()))
	{
		CookContext.AddSaveBuildDependency(MoveTemp(Dependency));
	}
}
#endif
