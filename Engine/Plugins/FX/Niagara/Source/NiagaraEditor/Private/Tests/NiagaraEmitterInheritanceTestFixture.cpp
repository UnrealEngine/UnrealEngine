// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraEmitterInheritanceTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_Niagara.h"
#include "Misc/AutomationTest.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "UObject/Package.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"

namespace UE::Niagara::EmitterInheritanceTest
{
	namespace Private
	{
		const TCHAR* CurveInputNodeName = TEXT("InheritanceTestCurve");

		const ENiagaraScriptUsage EmitterSpawn = ENiagaraScriptUsage::EmitterSpawnScript;
		const ENiagaraScriptUsage EmitterUpdate = ENiagaraScriptUsage::EmitterUpdateScript;
		const ENiagaraScriptUsage ParticleSpawn = ENiagaraScriptUsage::ParticleSpawnScript;
		const ENiagaraScriptUsage ParticleUpdate = ENiagaraScriptUsage::ParticleUpdateScript;

		const ENiagaraScriptUsage AllUsages[] = { EmitterSpawn, EmitterUpdate, ParticleSpawn, ParticleUpdate };
	}

	FFixture::FFixture(FAutomationTestBase& InTest)
		: Test(InTest)
	{
	}

	FFixture::~FFixture()
	{
		for (TStrongObjectPtr<UNiagaraEmitter>& Emitter : Emitters)
		{
			if (Emitter.IsValid())
			{
				Emitter->MarkAsGarbage();
			}
		}
		Emitters.Empty();
	}

	void FFixture::Track(UNiagaraEmitter* Emitter)
	{
		if (Emitter != nullptr)
		{
			Emitters.Emplace(Emitter);
		}
	}

	FVersionedNiagaraEmitter FFixture::Versioned(UNiagaraEmitter* Emitter)
	{
		return FVersionedNiagaraEmitter(Emitter, Emitter->GetExposedVersion().VersionGuid);
	}

	void FFixture::Fail(const FString& Message)
	{
		Test.AddError(FString::Printf(TEXT("Inheritance fixture precondition failed: %s"), *Message));
		bValid = false;
	}

	UNiagaraScript* FFixture::GetScript(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage)
	{
		FVersionedNiagaraEmitterData* EmitterData = Emitter.GetLatestEmitterData();
		UNiagaraScript* Script = EmitterData != nullptr ? EmitterData->GetScript(Usage, FGuid()) : nullptr;
		if (Script == nullptr)
		{
			Fail(FString::Printf(TEXT("emitter %s has no script for usage %d"), *Emitter.GetName(), (int32)Usage));
		}
		return Script;
	}

	UNiagaraNodeOutput* FFixture::GetOutputNode(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage)
	{
		UNiagaraScript* Script = GetScript(Emitter, Usage);
		UNiagaraNodeOutput* OutputNode = Script != nullptr ? FNiagaraEditorUtilities::GetScriptOutputNode(*Script) : nullptr;
		if (Script != nullptr && OutputNode == nullptr)
		{
			Fail(FString::Printf(TEXT("script for usage %d has no output node"), (int32)Usage));
		}
		return OutputNode;
	}

	UNiagaraNodeFunctionCall* FFixture::FindModule(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, const FGuid& ModuleId)
	{
		if (UNiagaraNodeOutput* OutputNode = GetOutputNode(Emitter, Usage))
		{
			TArray<UNiagaraNodeFunctionCall*> ModuleNodes;
			FNiagaraStackGraphUtilities::GetOrderedModuleNodes(*OutputNode, ModuleNodes);
			for (UNiagaraNodeFunctionCall* ModuleNode : ModuleNodes)
			{
				if (ModuleNode->NodeGuid == ModuleId)
				{
					return ModuleNode;
				}
			}
		}
		Fail(FString::Printf(TEXT("module %s is not in the stack for usage %d"), *ModuleId.ToString(), (int32)Usage));
		return nullptr;
	}

	UNiagaraNodeFunctionCall* FFixture::AddModule(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, const TCHAR* ScriptPath, int32 Index)
	{
		UNiagaraScript* ModuleScript = LoadObject<UNiagaraScript>(nullptr, ScriptPath);
		UNiagaraNodeOutput* OutputNode = GetOutputNode(Emitter, Usage);
		if (ModuleScript == nullptr)
		{
			Fail(FString::Printf(TEXT("module script %s could not be loaded"), ScriptPath));
		}
		if (ModuleScript == nullptr || OutputNode == nullptr)
		{
			return nullptr;
		}
		UNiagaraNodeFunctionCall* ModuleNode = FNiagaraStackGraphUtilities::AddScriptModuleToStack(ModuleScript, *OutputNode, Index);
		if (ModuleNode == nullptr)
		{
			Fail(FString::Printf(TEXT("module script %s could not be added to the stack"), ScriptPath));
		}
		return ModuleNode;
	}

	UNiagaraNodeFunctionCall* FFixture::AddAssignment(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, const TArray<FString>& TargetNames, int32 Index)
	{
		UNiagaraNodeOutput* OutputNode = GetOutputNode(Emitter, Usage);
		if (OutputNode == nullptr)
		{
			return nullptr;
		}
		TArray<FNiagaraVariable> Targets;
		TArray<FString> DefaultValues;
		for (const FString& TargetName : TargetNames)
		{
			Targets.Emplace(FNiagaraTypeDefinition::GetFloatDef(), FName(*TargetName));
			DefaultValues.Add(TEXT("0.0"));
		}
		return FNiagaraStackGraphUtilities::AddParameterModuleToStack(Targets, *OutputNode, Index, DefaultValues);
	}

	void FFixture::MoveModuleBefore(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, const FGuid& ModuleId, const FGuid& BeforeModuleId)
	{
		UNiagaraNodeOutput* OutputNode = GetOutputNode(Emitter, Usage);
		UNiagaraNodeFunctionCall* Module = FindModule(Emitter, Usage, ModuleId);
		UNiagaraNodeFunctionCall* Before = FindModule(Emitter, Usage, BeforeModuleId);
		if (OutputNode == nullptr || Module == nullptr || Before == nullptr)
		{
			return;
		}

		// Moving within one stack keeps the module's nodes, so the module keeps its node id, as an in-place stack move does.
		TArray<FNiagaraStackGraphUtilities::FStackNodeGroup> Groups;
		FNiagaraStackGraphUtilities::GetStackNodeGroups(*OutputNode, Groups);
		const int32 ModuleGroupIndex = Groups.IndexOfByPredicate([Module](const FNiagaraStackGraphUtilities::FStackNodeGroup& Group) { return Group.EndNode == Module; });
		if (ModuleGroupIndex <= 0 || ModuleGroupIndex >= Groups.Num() - 1)
		{
			Fail(TEXT("module to move has no stack group"));
			return;
		}
		const FNiagaraStackGraphUtilities::FStackNodeGroup ModuleGroup = Groups[ModuleGroupIndex];
		FNiagaraStackGraphUtilities::DisconnectStackNodeGroup(ModuleGroup, Groups[ModuleGroupIndex - 1], Groups[ModuleGroupIndex + 1]);

		Groups.Reset();
		FNiagaraStackGraphUtilities::GetStackNodeGroups(*OutputNode, Groups);
		const int32 BeforeGroupIndex = Groups.IndexOfByPredicate([Before](const FNiagaraStackGraphUtilities::FStackNodeGroup& Group) { return Group.EndNode == Before; });
		if (BeforeGroupIndex <= 0)
		{
			Fail(TEXT("module to move before has no stack group"));
			return;
		}
		FNiagaraStackGraphUtilities::ConnectStackNodeGroup(ModuleGroup, Groups[BeforeGroupIndex - 1], Groups[BeforeGroupIndex]);
	}

	void FFixture::RemoveModule(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, const FGuid& ModuleId)
	{
		UNiagaraScript* Script = GetScript(Emitter, Usage);
		UNiagaraNodeFunctionCall* Module = FindModule(Emitter, Usage, ModuleId);
		if (Script != nullptr && Module != nullptr && FNiagaraStackGraphUtilities::RemoveModuleFromStack(*Script, *Module) == false)
		{
			Fail(TEXT("module could not be removed from its stack"));
		}
	}

	bool FFixture::FindInput(UNiagaraNodeFunctionCall& Function, const FString& InputName, FNiagaraVariable& OutInput)
	{
		TArray<FNiagaraVariable> Inputs;
		FNiagaraStackGraphUtilities::GetStackFunctionInputs(Function, Inputs, FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly);
		for (const FNiagaraVariable& Input : Inputs)
		{
			if (FNiagaraParameterHandle(Input.GetName()).GetName().ToString() == InputName)
			{
				OutInput = Input;
				return true;
			}
		}
		TArray<FString> InputNames;
		for (const FNiagaraVariable& Input : Inputs)
		{
			InputNames.Add(Input.GetName().ToString());
		}
		Fail(FString::Printf(TEXT("%s has no input named '%s' (inputs: %s)"), *Function.GetFunctionName(), *InputName, *FString::Join(InputNames, TEXT(", "))));
		return false;
	}

	void FFixture::SetLocalValue(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, UNiagaraNodeFunctionCall& Function, const FString& InputName, float Value)
	{
		// Float inputs keep local values as rapid iteration parameters on the stack's script, as the stack editor stores them.
		FNiagaraVariable Input;
		UNiagaraScript* Script = GetScript(Emitter, Usage);
		if (Script == nullptr || FindInput(Function, InputName, Input) == false)
		{
			return;
		}
		if (Input.GetType() != FNiagaraTypeDefinition::GetFloatDef())
		{
			Fail(FString::Printf(TEXT("%s.%s is not a float input"), *Function.GetFunctionName(), *InputName));
			return;
		}
		const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), &Function);
		const FNiagaraVariable RapidIterationParameter = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(Emitter.GetUniqueEmitterName(), Script->GetUsage(), AliasedHandle.GetParameterHandleString(), Input.GetType());
		Script->RapidIterationParameters.SetParameterValue(Value, RapidIterationParameter, true);
	}

	void FFixture::ResetLocalValue(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, UNiagaraNodeFunctionCall& Function, const FString& InputName)
	{
		FNiagaraVariable Input;
		UNiagaraScript* Script = GetScript(Emitter, Usage);
		if (Script == nullptr || FindInput(Function, InputName, Input) == false)
		{
			return;
		}
		const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), &Function);
		const FNiagaraVariable RapidIterationParameter = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(Emitter.GetUniqueEmitterName(), Script->GetUsage(), AliasedHandle.GetParameterHandleString(), Input.GetType());
		if (Script->RapidIterationParameters.RemoveParameter(RapidIterationParameter) == false)
		{
			Fail(FString::Printf(TEXT("%s.%s had no local value to reset"), *Function.GetFunctionName(), *InputName));
		}
	}

	void FFixture::ClearOverridePin(UNiagaraNodeFunctionCall& Function, const FString& InputName)
	{
		FNiagaraVariable Input;
		if (FindInput(Function, InputName, Input) == false)
		{
			return;
		}
		const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), &Function);
		UEdGraphPin* OverridePin = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(Function, AliasedHandle);
		if (OverridePin == nullptr)
		{
			Fail(FString::Printf(TEXT("%s.%s has no override to clear"), *Function.GetFunctionName(), *InputName));
			return;
		}
		FNiagaraStackGraphUtilities::RemoveNodesForStackFunctionInputOverridePin(*OverridePin);
		OverridePin->GetOwningNode()->RemovePin(OverridePin);
	}

	UNiagaraNodeFunctionCall* FFixture::SetDynamicInput(UNiagaraNodeFunctionCall& Function, const FString& InputName, const TCHAR* DynamicInputPath)
	{
		FNiagaraVariable Input;
		UNiagaraScript* DynamicInputScript = LoadObject<UNiagaraScript>(nullptr, DynamicInputPath);
		if (DynamicInputScript == nullptr)
		{
			Fail(FString::Printf(TEXT("dynamic input script %s could not be loaded"), DynamicInputPath));
			return nullptr;
		}
		if (FindInput(Function, InputName, Input) == false)
		{
			return nullptr;
		}
		const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), &Function);
		UEdGraphPin& OverridePin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(Function, AliasedHandle, Input.GetType(), FGuid(), FGuid());
		UNiagaraNodeFunctionCall* DynamicInputNode = nullptr;
		FNiagaraStackGraphUtilities::SetDynamicInputForFunctionInput(OverridePin, DynamicInputScript, DynamicInputNode);
		if (DynamicInputNode == nullptr)
		{
			Fail(FString::Printf(TEXT("%s could not be set on %s.%s"), DynamicInputPath, *Function.GetFunctionName(), *InputName));
		}
		return DynamicInputNode;
	}

	UNiagaraNodeFunctionCall* FFixture::SetUniformRangedFloat(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, UNiagaraNodeFunctionCall& Function, const FString& InputName, float Minimum, float Maximum)
	{
		UNiagaraNodeFunctionCall* DynamicInputNode = SetDynamicInput(Function, InputName, UniformRangedFloatPath);
		if (DynamicInputNode != nullptr)
		{
			SetLocalValue(Emitter, Usage, *DynamicInputNode, TEXT("Minimum"), Minimum);
			SetLocalValue(Emitter, Usage, *DynamicInputNode, TEXT("Maximum"), Maximum);
		}
		return DynamicInputNode;
	}

	void FFixture::SetLinkedValue(UNiagaraNodeFunctionCall& Function, const FString& InputName, FName LinkedParameterName)
	{
		FNiagaraVariable Input;
		if (FindInput(Function, InputName, Input) == false)
		{
			return;
		}
		const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), &Function);
		UEdGraphPin& OverridePin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(Function, AliasedHandle, Input.GetType(), FGuid(), FGuid());
		FNiagaraStackGraphUtilities::SetLinkedParameterValueForFunctionInput(OverridePin, FNiagaraVariableBase(Input.GetType(), LinkedParameterName), TSet<FNiagaraVariableBase>(), ENiagaraDefaultMode::FailIfPreviouslyNotSet);
	}

	UNiagaraNodeFunctionCall* FFixture::GetDynamicInput(UNiagaraNodeFunctionCall& Function, const FString& InputName)
	{
		FNiagaraVariable Input;
		if (FindInput(Function, InputName, Input) == false)
		{
			return nullptr;
		}
		const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), &Function);
		UEdGraphPin* OverridePin = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(Function, AliasedHandle);
		UNiagaraNodeFunctionCall* DynamicInputNode = OverridePin != nullptr && OverridePin->LinkedTo.Num() == 1 ? Cast<UNiagaraNodeFunctionCall>(OverridePin->LinkedTo[0]->GetOwningNode()) : nullptr;
		if (DynamicInputNode == nullptr)
		{
			Fail(FString::Printf(TEXT("%s.%s is not set to a dynamic input"), *Function.GetFunctionName(), *InputName));
		}
		return DynamicInputNode;
	}

	UNiagaraDataInterfaceCurve* FFixture::GetCurveValue(UNiagaraNodeFunctionCall& Function, const FString& InputName)
	{
		FNiagaraVariable Input;
		if (FindInput(Function, InputName, Input) == false)
		{
			return nullptr;
		}
		const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), &Function);
		UEdGraphPin* OverridePin = FNiagaraStackGraphUtilities::GetStackFunctionInputOverridePin(Function, AliasedHandle);
		UNiagaraNodeInput* InputNode = OverridePin != nullptr && OverridePin->LinkedTo.Num() == 1 ? Cast<UNiagaraNodeInput>(OverridePin->LinkedTo[0]->GetOwningNode()) : nullptr;
		UNiagaraDataInterfaceCurve* Curve = InputNode != nullptr ? Cast<UNiagaraDataInterfaceCurve>(InputNode->GetDataInterface()) : nullptr;
		if (Curve == nullptr)
		{
			Fail(FString::Printf(TEXT("%s.%s is not set to a curve data interface"), *Function.GetFunctionName(), *InputName));
		}
		return Curve;
	}

	UNiagaraEmitter* FFixture::CreateBase(bool bWithDuplicateDynamicInputs)
	{
		using namespace Private;

		UNiagaraEmitter* Emitter = FNiagaraEditorTestUtilities::CreateEmptyTestEmitter();
		Track(Emitter);
		// Cleanup uses exact script usage; the factory output is non-interpolated.
		Emitter->GetLatestEmitterData()->InterpolatedSpawnMode = ENiagaraInterpolatedSpawnMode::NoInterpolation;
		Emitter->GetLatestEmitterData()->SpawnScriptProps.Script->SetUsage(ENiagaraScriptUsage::ParticleSpawnScript);

		if (UNiagaraNodeFunctionCall* EmitterState = AddModule(*Emitter, EmitterUpdate, EmitterStatePath))
		{
			Ids.EmitterState = EmitterState->NodeGuid;
			SetLocalValue(*Emitter, EmitterUpdate, *EmitterState, TEXT("Loop Duration"), BaseLoopDuration);
		}
		if (UNiagaraNodeFunctionCall* SpawnRate = AddModule(*Emitter, EmitterUpdate, SpawnRatePath))
		{
			Ids.SpawnRate = SpawnRate->NodeGuid;
			SetUniformRangedFloat(*Emitter, EmitterUpdate, *SpawnRate, TEXT("SpawnRate"), 11.0f, 22.0f);
		}

		const TCHAR* SpawnNames[] = { TEXT("Particles.InheritanceSpawnA"), TEXT("Particles.InheritanceSpawnB"), TEXT("Particles.InheritanceSpawnC"), TEXT("Particles.InheritanceSpawnD"), TEXT("Particles.InheritanceSpawnE") };
		FGuid* SpawnIds[] = { &Ids.SpawnA, &Ids.SpawnB, &Ids.SpawnC, &Ids.SpawnD, &Ids.SpawnE };
		TArray<UNiagaraNodeFunctionCall*> SpawnModules;
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(SpawnNames); ++Index)
		{
			UNiagaraNodeFunctionCall* Module = AddAssignment(*Emitter, ParticleSpawn, { SpawnNames[Index] });
			*SpawnIds[Index] = Module != nullptr ? Module->NodeGuid : FGuid();
			SpawnModules.Add(Module);
		}
		if (SpawnModules.Contains(nullptr) == false)
		{
			SetLocalValue(*Emitter, ParticleSpawn, *SpawnModules[0], SpawnNames[0], 2.5f);
			SetUniformRangedFloat(*Emitter, ParticleSpawn, *SpawnModules[1], SpawnNames[1], 1.5f, 3.5f);
			SetUniformRangedFloat(*Emitter, ParticleSpawn, *SpawnModules[2], SpawnNames[2], 4.5f, 6.5f);
			SetLocalValue(*Emitter, ParticleSpawn, *SpawnModules[3], SpawnNames[3], 8.5f);
		}

		const TCHAR* UpdateNames[] = { TEXT("Particles.InheritanceUpdateA"), TEXT("Particles.InheritanceUpdateB"), TEXT("Particles.InheritanceUpdateC"), TEXT("Particles.InheritanceUpdateD"), TEXT("Particles.InheritanceUpdateE"), TEXT("Particles.InheritanceUpdateF") };
		FGuid* UpdateIds[] = { &Ids.UpdateA, &Ids.UpdateB, &Ids.UpdateC, &Ids.UpdateD, &Ids.UpdateE, &Ids.UpdateF };
		TArray<UNiagaraNodeFunctionCall*> UpdateModules;
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(UpdateNames); ++Index)
		{
			UNiagaraNodeFunctionCall* Module = AddAssignment(*Emitter, ParticleUpdate, { UpdateNames[Index] });
			*UpdateIds[Index] = Module != nullptr ? Module->NodeGuid : FGuid();
			UpdateModules.Add(Module);
		}
		if (UpdateModules.Contains(nullptr) == false)
		{
			SetLinkedValue(*UpdateModules[0], UpdateNames[0], FName("Emitter.InheritanceLinkA"));
			if (UNiagaraNodeFunctionCall* FloatFromCurve = SetDynamicInput(*UpdateModules[1], UpdateNames[1], FloatFromCurvePath))
			{
				FNiagaraVariable CurveInput;
				if (FindInput(*FloatFromCurve, TEXT("FloatCurve"), CurveInput))
				{
					if (CurveInput.GetType().GetClass() == UNiagaraDataInterfaceCurve::StaticClass())
					{
						const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(CurveInput.GetName()), FloatFromCurve);
						UEdGraphPin& OverridePin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*FloatFromCurve, AliasedHandle, CurveInput.GetType(), FGuid(), FGuid());
						UNiagaraDataInterface* DataInterface = nullptr;
						FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(OverridePin, UNiagaraDataInterfaceCurve::StaticClass(), CurveInputNodeName, DataInterface);
						if (UNiagaraDataInterfaceCurve* Curve = Cast<UNiagaraDataInterfaceCurve>(DataInterface))
						{
							Curve->Curve.AddKey(0.0f, 0.0f);
							Curve->Curve.AddKey(1.0f, 1.0f);
							// Keep the lookup table in step with the keys, as a curve edit does; curve equality compares it.
							Curve->UpdateLUT();
						}
						else
						{
							Fail(TEXT("the curve data interface could not be created"));
						}
					}
					else
					{
						Fail(TEXT("FloatFromCurve.FloatCurve is not a float curve data interface input"));
					}
				}
			}
		}

		if (bWithDuplicateDynamicInputs)
		{
			const FString DuplicateA = TEXT("Particles.InheritanceDuplicateA");
			const FString DuplicateB = TEXT("Particles.InheritanceDuplicateB");
			if (UNiagaraNodeFunctionCall* Module = AddAssignment(*Emitter, ParticleUpdate, { DuplicateA, DuplicateB }))
			{
				Ids.UpdateDuplicateDynamicInputs = Module->NodeGuid;
				SetUniformRangedFloat(*Emitter, ParticleUpdate, *Module, DuplicateA, BaseDuplicateMinimum, 9.0f);
				SetUniformRangedFloat(*Emitter, ParticleUpdate, *Module, DuplicateB, BaseDuplicateMinimum, 9.0f);
			}
		}
		return Emitter;
	}

	UNiagaraEmitter* FFixture::Duplicate(const UNiagaraEmitter& Source)
	{
		// A plain object duplicate keeps every node id, which is what lets the merge manager match modules across the variants.
		UNiagaraEmitter* Copy = CastChecked<UNiagaraEmitter>(StaticDuplicateObject(&Source, GetTransientPackage()));
		Track(Copy);
		return Copy;
	}

	void FFixture::ApplyAddedModules(UNiagaraEmitter& Emitter)
	{
		using namespace Private;
		AddAssignment(Emitter, EmitterSpawn, { TEXT("Emitter.InheritanceNew0") });
		AddAssignment(Emitter, EmitterUpdate, { TEXT("Emitter.InheritanceNew1") });
		AddAssignment(Emitter, EmitterUpdate, { TEXT("Emitter.InheritanceNew2") });
		AddAssignment(Emitter, ParticleSpawn, { TEXT("Particles.InheritanceNew3") });
		AddAssignment(Emitter, ParticleSpawn, { TEXT("Particles.InheritanceNew4") });
		AddAssignment(Emitter, ParticleSpawn, { TEXT("Particles.InheritanceNew5") });
		// Inserted before Update E (index 4), which shifts Update E and F down by one.
		AddAssignment(Emitter, ParticleUpdate, { TEXT("Particles.InheritanceNew6") }, 4);
		AddAssignment(Emitter, ParticleUpdate, { TEXT("Particles.InheritanceNew7") });
		AddAssignment(Emitter, ParticleUpdate, { TEXT("Particles.InheritanceNew8") });
		AddAssignment(Emitter, ParticleUpdate, { TEXT("Particles.InheritanceNew9") });
	}

	void FFixture::ApplyRemovedModules(UNiagaraEmitter& Emitter)
	{
		using namespace Private;
		// The last module of each stack is removed, so no remaining module changes its index.
		RemoveModule(Emitter, EmitterUpdate, Ids.SpawnRate);
		RemoveModule(Emitter, ParticleUpdate, Ids.UpdateE);
		RemoveModule(Emitter, ParticleUpdate, Ids.UpdateF);
		for (ENiagaraScriptUsage Usage : AllUsages)
		{
			if (UNiagaraScript* Script = GetScript(Emitter, Usage))
			{
				const FNiagaraVariable StaleParameter = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(Emitter.GetUniqueEmitterName(), Script->GetUsage(), TEXT("UnusedModule.RemovedInput"), FNiagaraTypeDefinition::GetFloatDef());
				Script->RapidIterationParameters.SetParameterValue(1.0f, StaleParameter, true);
				FNiagaraStackGraphUtilities::CleanUpStaleRapidIterationParameters(*Script, Versioned(&Emitter));
				if (Script->RapidIterationParameters.IndexOf(StaleParameter) != INDEX_NONE)
				{
					Fail(FString::Printf(TEXT("script usage %d retained an unused rapid-iteration parameter"), int32(Script->GetUsage())));
				}
			}
		}
	}

	void FFixture::ApplyMovedModules(UNiagaraEmitter& Emitter)
	{
		using namespace Private;
		// Emitter Update: EmitterState, SpawnRate -> SpawnRate, EmitterState.
		MoveModuleBefore(Emitter, EmitterUpdate, Ids.SpawnRate, Ids.EmitterState);
		// Particle Update: A B C D E F -> C A B D E F -> C B A D E F -> C B A F D E.
		MoveModuleBefore(Emitter, ParticleUpdate, Ids.UpdateC, Ids.UpdateA);
		MoveModuleBefore(Emitter, ParticleUpdate, Ids.UpdateA, Ids.UpdateD);
		MoveModuleBefore(Emitter, ParticleUpdate, Ids.UpdateF, Ids.UpdateD);
	}

	void FFixture::ApplyChangedInputs(UNiagaraEmitter& Emitter)
	{
		using namespace Private;
		if (UNiagaraNodeFunctionCall* EmitterState = FindModule(Emitter, EmitterUpdate, Ids.EmitterState))
		{
			ResetLocalValue(Emitter, EmitterUpdate, *EmitterState, TEXT("Loop Duration"));
			SetLocalValue(Emitter, EmitterUpdate, *EmitterState, TEXT("Loop Delay"), 0.75f);
		}

		if (UNiagaraNodeFunctionCall* SpawnA = FindModule(Emitter, ParticleSpawn, Ids.SpawnA))
		{
			SetLocalValue(Emitter, ParticleSpawn, *SpawnA, TEXT("Particles.InheritanceSpawnA"), 4.5f);
		}
		if (UNiagaraNodeFunctionCall* SpawnB = FindModule(Emitter, ParticleSpawn, Ids.SpawnB))
		{
			ClearOverridePin(*SpawnB, TEXT("Particles.InheritanceSpawnB"));
			SetDynamicInput(*SpawnB, TEXT("Particles.InheritanceSpawnB"), UniformAOrBFloatPath);
		}
		if (UNiagaraNodeFunctionCall* SpawnC = FindModule(Emitter, ParticleSpawn, Ids.SpawnC))
		{
			ClearOverridePin(*SpawnC, TEXT("Particles.InheritanceSpawnC"));
			SetLocalValue(Emitter, ParticleSpawn, *SpawnC, TEXT("Particles.InheritanceSpawnC"), 9.5f);
		}
		if (UNiagaraNodeFunctionCall* SpawnD = FindModule(Emitter, ParticleSpawn, Ids.SpawnD))
		{
			ResetLocalValue(Emitter, ParticleSpawn, *SpawnD, TEXT("Particles.InheritanceSpawnD"));
			SetUniformRangedFloat(Emitter, ParticleSpawn, *SpawnD, TEXT("Particles.InheritanceSpawnD"), 12.5f, 13.5f);
		}

		if (UNiagaraNodeFunctionCall* UpdateA = FindModule(Emitter, ParticleUpdate, Ids.UpdateA))
		{
			ClearOverridePin(*UpdateA, TEXT("Particles.InheritanceUpdateA"));
			SetLinkedValue(*UpdateA, TEXT("Particles.InheritanceUpdateA"), FName("Emitter.InheritanceLinkB"));
		}
		if (UNiagaraNodeFunctionCall* UpdateB = FindModule(Emitter, ParticleUpdate, Ids.UpdateB))
		{
			UNiagaraNodeFunctionCall* FloatFromCurve = GetDynamicInput(*UpdateB, TEXT("Particles.InheritanceUpdateB"));
			if (UNiagaraDataInterfaceCurve* Curve = FloatFromCurve != nullptr ? GetCurveValue(*FloatFromCurve, TEXT("FloatCurve")) : nullptr)
			{
				Curve->Curve.AddKey(0.5f, 2.0f);
				Curve->UpdateLUT();
			}
		}

		for (ENiagaraScriptUsage Usage : AllUsages)
		{
			if (UNiagaraScript* Script = GetScript(Emitter, Usage))
			{
				const FNiagaraVariable StaleParameter = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(Emitter.GetUniqueEmitterName(), Script->GetUsage(), TEXT("UnusedModule.RemovedInput"), FNiagaraTypeDefinition::GetFloatDef());
				Script->RapidIterationParameters.SetParameterValue(1.0f, StaleParameter, true);
				FNiagaraStackGraphUtilities::CleanUpStaleRapidIterationParameters(*Script, Versioned(&Emitter));
				if (Script->RapidIterationParameters.IndexOf(StaleParameter) != INDEX_NONE)
				{
					Fail(FString::Printf(TEXT("script usage %d retained an unused rapid-iteration parameter"), int32(Script->GetUsage())));
				}
			}
		}
	}

	void FFixture::ApplyNewSourceChanges(UNiagaraEmitter& Emitter)
	{
		using namespace Private;
		if (UNiagaraNodeFunctionCall* EmitterState = FindModule(Emitter, EmitterUpdate, Ids.EmitterState))
		{
			SetLocalValue(Emitter, EmitterUpdate, *EmitterState, TEXT("Loop Duration"), NewSourceLoopDuration);
		}
		if (UNiagaraNodeFunctionCall* SpawnB = FindModule(Emitter, ParticleSpawn, Ids.SpawnB))
		{
			if (UNiagaraNodeFunctionCall* UniformRangedFloat = GetDynamicInput(*SpawnB, TEXT("Particles.InheritanceSpawnB")))
			{
				SetLocalValue(Emitter, ParticleSpawn, *UniformRangedFloat, TEXT("Minimum"), 10.0f);
			}
		}
		RemoveModule(Emitter, ParticleSpawn, Ids.SpawnE);
		// Particle Spawn: A B C D -> A B New C D.
		AddAssignment(Emitter, ParticleSpawn, { TEXT("Particles.InheritanceNewSource") }, 2);
		for (ENiagaraScriptUsage Usage : AllUsages)
		{
			if (UNiagaraScript* Script = GetScript(Emitter, Usage))
			{
				const FNiagaraVariable StaleParameter = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(Emitter.GetUniqueEmitterName(), Script->GetUsage(), TEXT("UnusedModule.RemovedInput"), FNiagaraTypeDefinition::GetFloatDef());
				Script->RapidIterationParameters.SetParameterValue(1.0f, StaleParameter, true);
				FNiagaraStackGraphUtilities::CleanUpStaleRapidIterationParameters(*Script, Versioned(&Emitter));
				if (Script->RapidIterationParameters.IndexOf(StaleParameter) != INDEX_NONE)
				{
					Fail(FString::Printf(TEXT("script usage %d retained an unused rapid-iteration parameter"), int32(Script->GetUsage())));
				}
			}
		}
	}

	void FFixture::ApplyDuplicateDynamicInputChanges(UNiagaraEmitter& Emitter)
	{
		using namespace Private;
		if (UNiagaraNodeFunctionCall* Module = FindModule(Emitter, ParticleUpdate, Ids.UpdateDuplicateDynamicInputs))
		{
			if (UNiagaraNodeFunctionCall* DynamicInputA = GetDynamicInput(*Module, TEXT("Particles.InheritanceDuplicateA")))
			{
				SetLocalValue(Emitter, ParticleUpdate, *DynamicInputA, TEXT("Minimum"), InstanceDuplicateMinimumA);
			}
			if (UNiagaraNodeFunctionCall* DynamicInputB = GetDynamicInput(*Module, TEXT("Particles.InheritanceDuplicateB")))
			{
				SetLocalValue(Emitter, ParticleUpdate, *DynamicInputB, TEXT("Minimum"), InstanceDuplicateMinimumB);
			}
		}
	}

	TOptional<FFixture::FLocalValueStringOverride> FFixture::ApplyLocalValueStringOverride(UNiagaraEmitter& Emitter)
	{
		UNiagaraNodeFunctionCall* Module = FindModule(Emitter, ENiagaraScriptUsage::EmitterUpdateScript, Ids.EmitterState);
		if (Module == nullptr)
		{
			Fail(TEXT("EmitterState is not in the Emitter Update stack"));
			return TOptional<FLocalValueStringOverride>();
		}
		TArray<FNiagaraVariable> Inputs;
		FNiagaraStackGraphUtilities::GetStackFunctionInputs(*Module, Inputs, FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly);
		for (const FNiagaraVariable& Input : Inputs)
		{
			const FNiagaraTypeDefinition& Type = Input.GetType();
			const bool bIsBool = Type == FNiagaraTypeDefinition::GetBoolDef();
			if (Type.IsStatic() || FNiagaraStackGraphUtilities::IsRapidIterationType(Type) || (bIsBool == false && Type.IsEnum() == false))
			{
				continue;
			}

			// The value differs from the type's zero default, so a dropped or defaulted string cannot match it by chance.
			FNiagaraVariable Value(Input);
			Value.AllocateData();
			if (bIsBool)
			{
				Value.SetValue(FNiagaraBool(true));
			}
			else
			{
				const UEnum* Enum = Type.GetEnum();
				const int32 LastIndex = Enum->ContainsExistingMax() ? Enum->NumEnums() - 2 : Enum->NumEnums() - 1;
				Value.SetValue(int32(Enum->GetValueByIndex(FMath::Max(LastIndex, 0))));
			}

			const UEdGraphSchema_Niagara* Schema = GetDefault<UEdGraphSchema_Niagara>();
			FString ValueString;
			if (Schema->TryGetPinDefaultValueFromNiagaraVariable(Value, ValueString) == false || ValueString.IsEmpty())
			{
				Fail(FString::Printf(TEXT("no pin default string for %s"), *Input.GetName().ToString()));
				return TOptional<FLocalValueStringOverride>();
			}
			const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(Input.GetName()), Module);
			UEdGraphPin& OverridePin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*Module, AliasedHandle, Type, FGuid(), FGuid());
			Schema->TrySetDefaultValue(OverridePin, ValueString);
			if (OverridePin.DefaultValue != ValueString)
			{
				Fail(FString::Printf(TEXT("override pin of %s did not keep the value '%s'"), *Input.GetName().ToString(), *ValueString));
				return TOptional<FLocalValueStringOverride>();
			}
			return FLocalValueStringOverride{ FNiagaraParameterHandle(Input.GetName()).GetName().ToString(), ValueString };
		}
		Fail(TEXT("EmitterState has no non-static bool or enum input"));
		return TOptional<FLocalValueStringOverride>();
	}

	TOptional<float> FFixture::GetNestedLocalValue(UNiagaraEmitter& Emitter, ENiagaraScriptUsage Usage, const FGuid& ModuleId, const FString& InputName, const FString& NestedInputName)
	{
		UNiagaraScript* Script = GetScript(Emitter, Usage);
		UNiagaraNodeFunctionCall* Module = FindModule(Emitter, Usage, ModuleId);
		UNiagaraNodeFunctionCall* DynamicInput = Module != nullptr ? GetDynamicInput(*Module, InputName) : nullptr;
		FNiagaraVariable NestedInput;
		if (Script == nullptr || DynamicInput == nullptr || FindInput(*DynamicInput, NestedInputName, NestedInput) == false)
		{
			return TOptional<float>();
		}
		const FNiagaraParameterHandle AliasedHandle = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(NestedInput.GetName()), DynamicInput);
		const FNiagaraVariable RapidIterationParameter = FNiagaraStackGraphUtilities::CreateRapidIterationParameter(Emitter.GetUniqueEmitterName(), Script->GetUsage(), AliasedHandle.GetParameterHandleString(), NestedInput.GetType());
		const uint8* Data = Script->RapidIterationParameters.GetParameterData(RapidIterationParameter);
		if (Data == nullptr)
		{
			return TOptional<float>();
		}
		float Value = 0.0f;
		FMemory::Memcpy(&Value, Data, sizeof(float));
		return Value;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
