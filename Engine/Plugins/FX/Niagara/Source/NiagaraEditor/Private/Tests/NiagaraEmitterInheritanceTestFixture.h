// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "NiagaraCommon.h"
#include "NiagaraTypes.h"
#include "UObject/StrongObjectPtr.h"

class FAutomationTestBase;
class UNiagaraDataInterfaceCurve;
class UNiagaraEmitter;
class UNiagaraNodeFunctionCall;
class UNiagaraNodeOutput;
class UNiagaraScript;
struct FVersionedNiagaraEmitter;

namespace UE::Niagara::EmitterInheritanceTest
{
	/**
	 * Node ids of the modules in the base emitter. Every variant is a duplicate of the base, so these ids name the same module in
	 * any variant and in any expected result.
	 */
	struct FBaseModuleIds
	{
		FGuid EmitterState;
		FGuid SpawnRate;
		FGuid SpawnA;
		FGuid SpawnB;
		FGuid SpawnC;
		FGuid SpawnD;
		FGuid SpawnE;
		FGuid UpdateA;
		FGuid UpdateB;
		FGuid UpdateC;
		FGuid UpdateD;
		FGuid UpdateE;
		FGuid UpdateF;
		FGuid UpdateDuplicateDynamicInputs;
	};

	/**
	 * The base emitter's stacks, which the expected counts in the tests are derived from:
	 * - Emitter Spawn: empty.
	 * - Emitter Update: EmitterState (local "Loop Duration"), SpawnRate ("SpawnRate" set to UniformRangedFloat with local Minimum and Maximum).
	 * - Particle Spawn: five float assignment modules A-E. A: local value. B, C: UniformRangedFloat with local Minimum and Maximum.
	 *   D: local value. E: no override.
	 * - Particle Update: six float assignment modules A-F. A: linked to Emitter.InheritanceLinkA. B: FloatFromCurve whose curve is a
	 *   data interface value. C-F: no override.
	 * - Optionally, a seventh Particle Update module assigning two floats, both set to UniformRangedFloat.
	 */
	inline constexpr int32 BaseEmitterSpawnModuleCount = 0;
	inline constexpr int32 BaseEmitterUpdateModuleCount = 2;
	inline constexpr int32 BaseParticleSpawnModuleCount = 5;
	inline constexpr int32 BaseParticleUpdateModuleCount = 6;

	inline constexpr float BaseLoopDuration = 7.25f;
	inline constexpr float NewSourceLoopDuration = 3.0f;
	inline constexpr float BaseDuplicateMinimum = 1.25f;
	inline constexpr float InstanceDuplicateMinimumA = 2.5f;
	inline constexpr float InstanceDuplicateMinimumB = 5.5f;

	inline const TCHAR* UniformRangedFloatPath = TEXT("/Niagara/DynamicInputs/UniformRange/UniformRangedFloat.UniformRangedFloat");
	inline const TCHAR* EmitterStatePath = TEXT("/Niagara/Modules/Emitter/EmitterState.EmitterState");
	inline const TCHAR* SpawnRatePath = TEXT("/Niagara/Modules/Emitter/SpawnRate.SpawnRate");
	inline const TCHAR* FloatFromCurvePath = TEXT("/Niagara/DynamicInputs/ValueFromCurve/FloatFromCurve.FloatFromCurve");
	inline const TCHAR* UniformAOrBFloatPath = TEXT("/Niagara/DynamicInputs/UniformRange/UniformAOrBFloat.UniformAOrBFloat");

	/**
	 * Builds transient emitters for the inheritance tests from /Niagara module scripts and assignment modules, and applies the authored
	 * edits that make each variant. Any precondition failure, such as a module script or input that no longer exists, is reported as a
	 * test error and clears IsValid. Every emitter it creates is released when the fixture is destroyed.
	 */
	class FFixture
	{
	public:
		explicit FFixture(FAutomationTestBase& InTest);
		~FFixture();

		bool IsValid() const { return bValid; }
		const FBaseModuleIds& GetIds() const { return Ids; }

		UNiagaraEmitter* CreateBase(bool bWithDuplicateDynamicInputs = false);
		UNiagaraEmitter* Duplicate(const UNiagaraEmitter& Source);

		/** Adds the instance's modules: 1 in Emitter Spawn, 2 in Emitter Update, 3 in Particle Spawn, 4 in Particle Update (one inserted before Update E). */
		void ApplyAddedModules(UNiagaraEmitter& Emitter);
		/** Removes SpawnRate from Emitter Update and Update E and F from Particle Update. */
		void ApplyRemovedModules(UNiagaraEmitter& Emitter);
		/** Moves SpawnRate before EmitterState; in Particle Update moves C before A, A before D, then F before D. */
		void ApplyMovedModules(UNiagaraEmitter& Emitter);
		/**
		 * Emitter Update: resets "Loop Duration" and overrides "Loop Delay". Particle Spawn: changes A's local value, switches B to
		 * UniformAOrBFloat, replaces C's dynamic input with a local value, and replaces D's local value with a dynamic input. Particle
		 * Update: links A to a different parameter and adds a key to B's curve.
		 */
		void ApplyChangedInputs(UNiagaraEmitter& Emitter);
		/** The parent's later edits: changes "Loop Duration", changes B's nested Minimum, removes Spawn E, inserts a module at Particle Spawn index 2. */
		void ApplyNewSourceChanges(UNiagaraEmitter& Emitter);
		/** Sets a different nested Minimum on each of the two inputs of the duplicate dynamic input module. */
		void ApplyDuplicateDynamicInputChanges(UNiagaraEmitter& Emitter);

		/** A module input whose local value is held as its override pin's default string, and the string the fixture wrote. */
		struct FLocalValueStringOverride
		{
			FString InputName;
			FString Value;
		};

		/**
		 * Gives EmitterState's first non-static bool or enum input a local value. Those types are not rapid iteration parameters, so the
		 * stack keeps their local values as the default string of the input's override pin. Unset, with a test error, if there is no such input.
		 */
		TOptional<FLocalValueStringOverride> ApplyLocalValueStringOverride(UNiagaraEmitter& Emitter);

		/** Reads a local value of a dynamic input nested under a module input, or unset if it has none. */
		TOptional<float> GetNestedLocalValue(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, const FGuid& ModuleId, const FString& InputName, const FString& NestedInputName);

		/** Adopts an emitter created elsewhere, such as a merge result, so the fixture releases it. */
		void Track(UNiagaraEmitter* Emitter);

		static FVersionedNiagaraEmitter Versioned(UNiagaraEmitter* Emitter);

	private:
		UNiagaraScript* GetScript(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage);
		UNiagaraNodeOutput* GetOutputNode(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage);
		UNiagaraNodeFunctionCall* FindModule(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, const FGuid& ModuleId);
		UNiagaraNodeFunctionCall* AddModule(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, const TCHAR* ScriptPath, int32 Index = INDEX_NONE);
		UNiagaraNodeFunctionCall* AddAssignment(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, const TArray<FString>& TargetNames, int32 Index = INDEX_NONE);
		void MoveModuleBefore(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, const FGuid& ModuleId, const FGuid& BeforeModuleId);
		void RemoveModule(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, const FGuid& ModuleId);

		bool FindInput(UNiagaraNodeFunctionCall& Function, const FString& InputName, FNiagaraVariable& OutInput);
		void SetLocalValue(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, UNiagaraNodeFunctionCall& Function, const FString& InputName, float Value);
		void ResetLocalValue(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, UNiagaraNodeFunctionCall& Function, const FString& InputName);
		void ClearOverridePin(UNiagaraNodeFunctionCall& Function, const FString& InputName);
		UNiagaraNodeFunctionCall* SetDynamicInput(UNiagaraNodeFunctionCall& Function, const FString& InputName, const TCHAR* DynamicInputPath);
		UNiagaraNodeFunctionCall* SetUniformRangedFloat(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, UNiagaraNodeFunctionCall& Function, const FString& InputName, float Minimum, float Maximum);
		void SetLinkedValue(UNiagaraNodeFunctionCall& Function, const FString& InputName, FName LinkedParameterName);
		UNiagaraNodeFunctionCall* GetDynamicInput(UNiagaraNodeFunctionCall& Function, const FString& InputName);
		UNiagaraDataInterfaceCurve* GetCurveValue(UNiagaraNodeFunctionCall& Function, const FString& InputName);

		void Fail(const FString& Message);

		FAutomationTestBase& Test;
		TArray<TStrongObjectPtr<UNiagaraEmitter>> Emitters;
		FBaseModuleIds Ids;
		bool bValid = true;
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
