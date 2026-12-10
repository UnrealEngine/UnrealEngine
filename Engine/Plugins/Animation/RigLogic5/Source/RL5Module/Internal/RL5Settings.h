// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "UObject/PerPlatformProperties.h"

#include "DNA3Asset.h"
#include "RL5Configuration.h"

#include "RL5Settings.generated.h"

class ITargetPlatform;
class UEnum;

namespace UE::RL5Module::Private
{
	// The value of Enum's enumerator Name names; INDEX_NONE for an empty name and, logged, for one that names none: what
	// a console variable taking an enumerator's name overrides by.
	RL5MODULE_API int64 EnumeratorValueOf(const UEnum& Enum, const FString& Name);
}

UENUM()
enum class ERL5RepresentationPolicy : uint8
{
	// A cook writes compiled units beside the source units; a rig restores its modules from them where they are accepted.
	Compiled UMETA(DisplayName = "Compiled"),
	// A cook writes the source units alone; a rig compiles every module from them.
	Source UMETA(DisplayName = "Source"),
};

UENUM()
enum class ERL5CookedFloatingPointType : uint8
{
	// Float on a platform of the Desktop group, half float on every other.
	Auto UMETA(DisplayName = "Auto"),
	Float UMETA(DisplayName = "Float"),
	HalfFloat UMETA(DisplayName = "Half Float"),
};

// An ERL5CookedFloatingPointType by platform.
USTRUCT()
struct FPerPlatformRL5FloatingPointType : public FPerPlatformInt
{
	GENERATED_BODY()

	FPerPlatformRL5FloatingPointType()
		: FPerPlatformInt(static_cast<int32>(ERL5CookedFloatingPointType::Auto))
	{
	}
};

// An ERL5FloatingPointModel by platform; Precise where it names none.
USTRUCT()
struct FPerPlatformRL5FloatingPointModel : public FPerPlatformInt
{
	GENERATED_BODY()

	FPerPlatformRL5FloatingPointModel()
		: FPerPlatformInt(static_cast<int32>(ERL5FloatingPointModel::Precise))
	{
	}
};

// An ERL5InstructionSet by platform.
USTRUCT()
struct FPerPlatformRL5InstructionSet : public FPerPlatformInt
{
	GENERATED_BODY()

	FPerPlatformRL5InstructionSet()
		: FPerPlatformInt(static_cast<int32>(ERL5InstructionSet::Any))
	{
	}
};

UENUM()
enum class ERL5CookedJointsLayout : uint8
{
	// AVX stated on an x86 or x64 platform, NEON on an Arm one.
	Auto UMETA(DisplayName = "Automatic"),
	// AVX stated.
	SixteenRows UMETA(DisplayName = "16 Rows"),
	// SSE stated, NEON on an Arm platform.
	EightRows UMETA(DisplayName = "8 Rows"),
	// The set a rig made on the cooking machine runs stated: its platform's Instruction Set, else its family's.
	FollowTheCookingMachine UMETA(DisplayName = "Follow the Cooking Machine"),
};

// An ERL5CookedJointsLayout by platform.
USTRUCT()
struct FPerPlatformRL5JointsLayout : public FPerPlatformInt
{
	GENERATED_BODY()

	FPerPlatformRL5JointsLayout()
		: FPerPlatformInt(static_cast<int32>(ERL5CookedJointsLayout::Auto))
	{
	}
};

// RigLogic 5's project settings: the defaults its console variables override, and every value a cook reads.
// A console variable set by an ini's [ConsoleVariables], the command line, code or the console keeps its value over
// the setting.
UCLASS(MinimalAPI, config = Engine, defaultconfig, meta = (DisplayName = "RigLogic 5"))
class URL5Settings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/**
	 * Whether a cook writes compiled units into each DNA3 asset beside its source units, and whether a rig restores its
	 * modules from them. Overridden by the console variable a.RigLogic5.RepresentationPolicy.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Cook")
	ERL5RepresentationPolicy RepresentationPolicy = ERL5RepresentationPolicy::Compiled;

	/**
	 * The floating point type compiled units are cooked in, by platform: Auto, float on desktop platforms and half float on
	 * the others; Float; Half Float.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Cook")
	FPerPlatformRL5FloatingPointType FloatingPointType;

	/**
	 * The instruction set a cook states for the compiled units, by platform: Automatic, AVX on x86 and x64 platforms and
	 * NEON on Arm ones; 16 Rows, AVX; 8 Rows, SSE, NEON on Arm platforms; Follow the Cooking Machine, the set a rig made
	 * on the cooking machine runs, for a cook on the machine that runs the game. A cooking machine that cannot lay the
	 * units for that set, or write them in the floating point type, cooks no compiled unit and says why. A machine whose
	 * resolved set does not walk the layout compiles its Joints from source, or refuses the rig under Compiled units
	 * only: on Windows, Linux, Mac and Android an x86 machine without F16C runs Scalar, which walks no layout but its own.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Cook")
	FPerPlatformRL5JointsLayout JointsLayout;

	/**
	 * Seconds a mesh LOD stays in use behind the last frame a node's update told it in, and a rig no LOD is in use for
	 * stays resident. Overridden by the console variable a.RigLogic5.ResidencyEvictionDelay.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Residency", meta = (Units = "s"))
	float ResidencyEvictionDelay = 2.0f;

	/**
	 * Seconds behind a fetch that did not bring every unit it asked before it is issued again; 0: never. Overridden by
	 * the console variable a.RigLogic5.ResidencyRetryDelay.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Residency", meta = (ClampMin = "0", Units = "s"))
	float ResidencyRetryDelay = 5.0f;

	/**
	 * Which LODs of a streamed rig are resident, by platform, of every DNA3 asset whose Override Residency is off: On
	 * Demand, the LOD in use and every coarser one; Eager, every LOD. A cook writes its target's value into each such
	 * asset. Overridden for every asset by the console variable a.RigLogic5.ResidencyPolicy.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Residency")
	FPerPlatformDNA3ResidencyPolicy ResidencyPolicy;

	/**
	 * Under On Demand, by platform, whether finer LODs no character uses are evicted (When Unused) or stay (Never), of
	 * every DNA3 asset whose Override Residency is off; a platform whose Residency Policy is Eager ignores it. Overridden
	 * for every asset by the console variable a.RigLogic5.EvictionPolicy.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Residency")
	FPerPlatformDNA3EvictionPolicy EvictionPolicy;

	/**
	 * Whether an editor hands out a DNA3 asset's image streamed, as a game does. Overridden by the console variable
	 * a.RigLogic5.StreamInEditor.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Residency")
	bool bStreamInEditor = false;

	/**
	 * The widest CPU instruction set a rig's kernels run, by platform: Any, the set of the platform's processor family,
	 * AVX on x86 and x64 platforms and NEON on Arm ones, a wider set run only where it is named; Scalar; SSE; AVX;
	 * AVX512; NEON. A game reads its own platform's; a change cooks no compiled unit again, but the running platform's
	 * cooks again every platform whose Joints Layout follows the cooking machine.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Rig")
	FPerPlatformRL5InstructionSet InstructionSet;

	/**
	 * The minimum rig LOD a platform evaluates, of every DNA3 asset whose Override LOD Limit is off: LOD 0, the default, is
	 * the finest. A cook writes its target's value into each such asset.
	 */
	UPROPERTY(config, EditAnywhere, Category = "LODs", meta = (DisplayName = "Minimum LOD"))
	FPerPlatformInt MinLOD = FPerPlatformInt(FDNA3AssetSettings().MinLOD);

	/**
	 * The maximum rig LOD a platform evaluates, of every DNA3 asset whose Override LOD Limit is off: 255, the default, is
	 * every rig's last LOD. A cook writes its target's value into each such asset, and refuses one coarser than Maximum.
	 */
	UPROPERTY(config, EditAnywhere, Category = "LODs", meta = (DisplayName = "Maximum LOD"))
	FPerPlatformInt MaxLOD = FPerPlatformInt(FDNA3AssetSettings().MaxLOD);

	/**
	 * The floating point model a cook carries and a game requests, by platform: Precise; Fast. This build compiles one
	 * kernel set, which every model runs. A change cooks no compiled unit again.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Rig")
	FPerPlatformRL5FloatingPointModel FloatingPointModel;

	/** The joint translation a rig leaves out below; 0: none. */
	UPROPERTY(config, EditAnywhere, Category = "Rig", meta = (ClampMin = "0"))
	float TranslationPruningThreshold = 0.0f;

	/** The joint rotation a rig leaves out below; 0: none. */
	UPROPERTY(config, EditAnywhere, Category = "Rig", meta = (ClampMin = "0"))
	float RotationPruningThreshold = 0.0f;

	/** The joint scale a rig leaves out below; 0: none. */
	UPROPERTY(config, EditAnywhere, Category = "Rig", meta = (ClampMin = "0"))
	float ScalePruningThreshold = 0.0f;

	virtual FName GetCategoryName() const override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	// The floating point type a cook for Target writes compiled units in: Target's value, Auto resolved by its platform group.
	ERL5FloatingPointType GetFloatingPointType(const ITargetPlatform& Target) const;
	// Target's floating point model; Precise for a value that names no model.
	ERL5FloatingPointModel GetFloatingPointModel(const ITargetPlatform& Target) const;
	// The instruction set Target's rigs are stated to run, never Any: Target's Instruction Set where that names a set, else
	// the set of its processor family.
	ERL5InstructionSet GetInstructionSet(const ITargetPlatform& Target) const;
	// The instruction set a cook for Target states to the library, never Any: Target's Joints Layout, Automatic the set of
	// its processor family, Follow the Cooking Machine the set a rig made on this machine runs. The library lays the units
	// for it or refuses.
	ERL5InstructionSet GetCookedInstructionSet(const ITargetPlatform& Target) const;
	// Why a cook for Target may not keep Compiled units only, empty where it may: policy alone. Refused: a Joints Layout
	// that follows the cooking machine. Whether the units restore under the stated sets is the library's Restore verdict
	// (FRL5ImageExtension::ValidateCookedImage), for the stated sets alone: a machine that resolves another set is not
	// judged.
	FString GetCompiledOnlyRefusal(const ITargetPlatform& Target) const;
#endif

	// Each setting a console variable overrides becomes that variable's value at the project setting's priority, an
	// enumerator by its name: a setter of higher priority keeps its own. Game thread.
	RL5MODULE_API void SetConsoleVariableDefaults() const;

private:
#if WITH_EDITOR
	// No target platform states its processor family: the platforms named run Arm (a Mac, Apple silicon), every other x86
	// or x64.
	static bool IsArm(const ITargetPlatform& Target);
	// The set of Target's processor family: NEON on Arm, AVX on x86 and x64.
	static ERL5InstructionSet OfProcessorFamily(const ITargetPlatform& Target);
#endif
};
