// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AssetRegistry/AssetData.h"
#include "Curves/RichCurve.h"
#include "NiagaraEmitter.h"
#include "NiagaraMessages.h" // ENiagaraMessageSeverity
#include "UObject/ObjectKey.h"
#include "CascadeNiagaraConversionTypes.generated.h"

class UCascadeConvScriptContext;
class UNiagaraClipboardFunction;
class UParticleEmitter;

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Enums for the converter's script-input model, prefixed so their UObject/UEnum names stay unique.
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

UENUM()
enum class ECascadeConvScriptExecutionCategory : uint8
{
	EmitterSpawn = 0,
	EmitterUpdate,
	ParticleSpawn,
	ParticleUpdate,
	ParticleEvent UMETA(Hidden),

	NONE
};

UENUM()
enum class ECascadeConvDistributionType : uint8
{
	Const = 0,
	ConstCurve,
	Uniform,
	UniformCurve,
	Parameter,

	NONE
};

UENUM()
enum class ECascadeConvDistributionValueType : uint8
{
	Float = 0,
	Vector,

	NONE
};

UENUM()
enum class ECascadeConvScriptInputType : uint8
{
	Int = 0,
	Float,
	Vec2,
	Vec3,
	Vec4,
	LinearColor,
	Matrix,
	Quaternion,
	Struct,
	Enum,
	DataInterface,
	Bool,
	Position,

	NONE
};

UENUM()
enum class ECascadeConvStackEntryAddActionMode : uint8
{
	Module = 0,
	SetParameter,

	NONE
};

UENUM()
enum class ECascadeConvEventHandlerAddMode : uint8
{
	AddEvent,
	AddEventAndEventGenerator,

	NONE
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Plain (non-reflected) message struct for deferred logging to the Niagara message log.
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
struct FCascadeConvMessage
{
	FCascadeConvMessage() = default;

	FCascadeConvMessage(FString InMessage, ENiagaraMessageSeverity InMessageSeverity, bool bInIsVerbose)
		: Message(MoveTemp(InMessage))
		, MessageSeverity(InMessageSeverity)
		, bIsVerbose(bInIsVerbose)
	{}

	FString Message;
	FString ShortDescription; // optional stack title shown when the message row is collapsed
	ENiagaraMessageSeverity MessageSeverity = ENiagaraMessageSeverity::Info;
	bool bIsVerbose = false;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Reflected helper structs.
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
USTRUCT()
struct FCascadeConvScriptVersion
{
	GENERATED_BODY()

	FCascadeConvScriptVersion() = default;

	FCascadeConvScriptVersion(const int32 InMajorVersion, const int32 InMinorVersion)
		: MajorVersion(InMajorVersion)
		, MinorVersion(InMinorVersion)
	{}

	UPROPERTY()
	int32 MajorVersion = 0;

	UPROPERTY()
	int32 MinorVersion = 0;
};

USTRUCT()
struct FCascadeConvCreateScriptContextArgs
{
	GENERATED_BODY()

	FCascadeConvCreateScriptContextArgs() = default;

	explicit FCascadeConvCreateScriptContextArgs(FAssetData InScriptAsset)
		: ScriptAsset(MoveTemp(InScriptAsset))
	{}

	FCascadeConvCreateScriptContextArgs(FAssetData InScriptAsset, FCascadeConvScriptVersion InScriptVersion)
		: ScriptAsset(MoveTemp(InScriptAsset))
		, bScriptVersionSet(true)
		, ScriptVersion(InScriptVersion)
	{}

	UPROPERTY()
	FAssetData ScriptAsset;

	UPROPERTY()
	bool bScriptVersionSet = false;

	UPROPERTY()
	FCascadeConvScriptVersion ScriptVersion;
};

USTRUCT()
struct FCascadeConvAddEventGeneratorOptions
{
	GENERATED_BODY()

	FCascadeConvAddEventGeneratorOptions() = default;

	/** Name used to look up the emitter which owns the event generator when SourceEmitter is unset. */
	UPROPERTY()
	FName SourceEmitterName;

	/** Cascade emitter which owns the event generator; unlike the name, unique when emitters share a name. */
	TObjectKey<UParticleEmitter> SourceEmitter;

	/** AssetData pointing to the UNiagaraScript that generates the event. */
	UPROPERTY()
	FAssetData EventGeneratorScriptAssetData;
};

USTRUCT()
struct FCascadeConvEventHandlerAddAction
{
	GENERATED_BODY()

	FCascadeConvEventHandlerAddAction() = default;

	UPROPERTY()
	ECascadeConvEventHandlerAddMode Mode = ECascadeConvEventHandlerAddMode::AddEvent;

	UPROPERTY()
	FCascadeConvAddEventGeneratorOptions AddEventGeneratorOptions;

	UPROPERTY()
	EScriptExecutionMode ExecutionMode = EScriptExecutionMode::EveryParticle;

	UPROPERTY()
	int32 SpawnNumber = 0;

	UPROPERTY()
	int32 MaxEventsPerFrame = 0;

	UPROPERTY()
	FGuid SourceEmitterID;

	UPROPERTY()
	FName SourceEventName;

	UPROPERTY()
	bool bRandomSpawnNumber = false;

	UPROPERTY()
	int32 MinSpawnNumber = 0;

	FNiagaraEventScriptProperties GetEventScriptProperties() const;
};

USTRUCT()
struct FCascadeConvStackEntryID
{
	GENERATED_BODY()

	FCascadeConvStackEntryID() = default;

	explicit FCascadeConvStackEntryID(ECascadeConvScriptExecutionCategory TargetExecutionCategory)
		: ScriptExecutionCategory(TargetExecutionCategory)
	{}

	explicit FCascadeConvStackEntryID(const FCascadeConvEventHandlerAddAction& TargetEventHandlerStackEntry)
		: ScriptExecutionCategory(ECascadeConvScriptExecutionCategory::ParticleEvent)
		, EventName(TargetEventHandlerStackEntry.SourceEventName)
	{}

	UPROPERTY()
	ECascadeConvScriptExecutionCategory ScriptExecutionCategory = ECascadeConvScriptExecutionCategory::EmitterSpawn;

	// When ScriptExecutionCategory is ParticleEvent, the key used to find the desired event stack group.
	UPROPERTY()
	FName EventName;
};

USTRUCT()
struct FCascadeConvStackEntryAddAction
{
	GENERATED_BODY()

	FCascadeConvStackEntryAddAction() = default;

	FCascadeConvStackEntryAddAction(UCascadeConvScriptContext* InScriptConversionContext, const FCascadeConvStackEntryID& InStackEntryID, const FName& InModuleName)
		: Mode(ECascadeConvStackEntryAddActionMode::Module)
		, ScriptConversionContext(InScriptConversionContext)
		, StackEntryID(InStackEntryID)
		, ModuleName(InModuleName)
	{}

	FCascadeConvStackEntryAddAction(UNiagaraClipboardFunction* InParameterSetClipboardFunction, const FCascadeConvStackEntryID& InStackEntryID)
		: Mode(ECascadeConvStackEntryAddActionMode::SetParameter)
		, ClipboardFunction(InParameterSetClipboardFunction)
		, StackEntryID(InStackEntryID)
	{}

	UPROPERTY()
	ECascadeConvStackEntryAddActionMode Mode = ECascadeConvStackEntryAddActionMode::Module;

	UPROPERTY()
	TObjectPtr<UCascadeConvScriptContext> ScriptConversionContext = nullptr;

	UPROPERTY()
	TObjectPtr<UNiagaraClipboardFunction> ClipboardFunction = nullptr;

	UPROPERTY()
	FCascadeConvStackEntryID StackEntryID;

	UPROPERTY()
	FName ModuleName;
};

USTRUCT()
struct FCascadeConvRichCurveKey : public FRichCurveKey
{
	GENERATED_BODY()

	FCascadeConvRichCurveKey() = default;

	FCascadeConvRichCurveKey(const FRichCurveKey& Other)
		: FRichCurveKey(Other)
	{}

	static TArray<FRichCurveKey> KeysToBase(const TArray<FCascadeConvRichCurveKey>& InKeyBPs);
};
