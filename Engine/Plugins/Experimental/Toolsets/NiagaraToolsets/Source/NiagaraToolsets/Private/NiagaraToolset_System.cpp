// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraToolset_System.h"
#include "NiagaraToolsetsSettings.h"

#include "NiagaraExternalSystemEditorUtilities.h"

#include "Engine/Engine.h"
#include "Engine/EngineTypes.h"

#include "ScopedTransaction.h"

#include "Kismet/KismetSystemLibrary.h"

#include "JsonSchema/JsonSchemaGenerator.h"
#include "JsonObjectConverter.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonWriter.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraToolset_System)

#define LOCTEXT_NAMESPACE "UNiagaraToolset_System"


static FString SystemToolPrompt = TEXT(R"(
Tool Structure:
	Tool Access to Niagara Systems is split into 3 layers.
	1. Schema 
		Schema/metadata information for various objects inside Niagara Systems that can be viewed and/or edited. Changes very infrequently and need not be called often.
	2. Topology
		Topology data showing how emitters, scripts and modules inside a Niagara System are arranged. Changes moderately frequently when a structural change such as adding a module occurs.
	3. Data
		The actual data values held inside visible class properties and Niagara Stack Inputs.

	When dealing with Niagara Systems you should first gather full Topology, Schema and Data using GetSystemInfo().
	From there most operations will need only the Data layer but if required new/updated schema and topology data can be accessed individually.
	Typically most operations will be SetStackInputData and GetStackInputData to inspect and set the values of an input in the module stack.

	General Info For Modifying Systems
	* Default for all unset values is 0.
	* Hlsl expressions are available but prefer using Dynamic Inputs to transform/manipulate data. These are more readable and usable for humans.
	* Some Values are hidden or not editable based on other edit condition bools or mode enums.
	* Check module script descriptions to see their utility for the current task before using.
	* Don't assume something is auto configured if it is empty unless explicitly told that it is.
	* 3D Locations in space should always use Niagara Position types (/Script/Niagara/NiagaraPosition) to interact properly with LWC.
	* Most emitters have a Solve Forces and Velocity module. This should go after any modules that affect force or velocity etc.

	Modules:
	* When looking at module assets, check their properties too.
	* Do not use modules that have Hidden Library Visibility unless told to.

	Renderers Info:
	* When asked for a specific look, always consider if setting a new material might work better.
	* Most renderers support binding Materials to User Parameters. If there is a User Parameter binding, it is used over any directly set material.
	* Many materials use flipbook textures. Be sure to setup SubUV modules and properties correctly if using such a material.

	HLSL:
	A powerful feature is adding hlsl expressions into Niagara function inputs.
	These must be single rvalue hlsl expressions of the correct type for that input.
	A single rvalue hlsl expression cannot define variables or return etc.
	The Niagara CPU VM isn't fully hlsl compliant so do not use functions like smoothstep etc. Only simple math ops. Sin/Cos/Rcp etc are ok.
	HLSL expressions can reference variables in the current context and above.
	e.g. a particle script can access Particles.NormalizedAge and Emitter.Age where as Emitter scripts cannot access Particle.NormalizedAge

	Notes:
	* Do not use Stateless / Lightweight emitters as they are currently not supported.
)");

FString UNiagaraToolset_System::GetToolsetPrompt()const
{
	return SystemToolPrompt;
}

TArray<UNiagaraScript*> UNiagaraToolset_System::GetAvailableDynamicInputs(const FNiagaraTypeDefinition& Type)
{
	TArray<UNiagaraScript*> Ret;
	FNiagaraExternalEditContext Context;
	UNiagaraExternalEditUtilities::GetAvailableDynamicInputs(Type, Ret, Context);
	Error(Context.Errors);
	return Ret;
}

UNiagaraSystem* UNiagaraToolset_System::CreateNiagaraSystem(FString AssetName, FString AssetPath, UNiagaraSystem* TemplateSystem)
{
	const FString PackageName = (AssetPath / AssetName);
	if (!FPackageName::IsValidLongPackageName(PackageName))
	{
		Error(TEXT("Asset Path and Asset Name do not form a valid package name."));
		return nullptr;
	}

	FNiagaraExternalEditContext Context;
	UNiagaraSystem* NewSystem = UNiagaraExternalEditUtilities::CreateNiagaraSystem(AssetName, AssetPath, TemplateSystem, Context);

	Error(Context.Errors);

	return NewSystem;
}


FNiagaraExt_SystemInfo UNiagaraToolset_System::GetSystemInfo(UNiagaraSystem* System)
{
	FNiagaraExt_SystemInfo SystemInfo;
	FNiagaraExternalEditContext Context(System);
	UNiagaraExternalEditUtilities::GetSystemInfoComplete(System, SystemInfo, Context);
	Error(Context.Errors);
	return SystemInfo;
}


FNiagaraExt_SystemSchema UNiagaraToolset_System::GetSystemSchema()
{
	FNiagaraExt_SystemSchema Schema;
	UNiagaraExternalEditUtilities::GetSystemSchema(Schema);
	return Schema;
}

FNiagaraExt_EmitterSchema UNiagaraToolset_System::GetEmitterSchema()
{
	FNiagaraExt_EmitterSchema Schema;
	UNiagaraExternalEditUtilities::GetEmitterSchema(Schema);
	return Schema;
}

FNiagaraExt_RendererSchema UNiagaraToolset_System::GetRendererSchema(TSubclassOf<UNiagaraRendererProperties> RendererClass)
{
	FNiagaraExt_RendererSchema Schema;
	UNiagaraExternalEditUtilities::GetRendererSchema(RendererClass, Schema);
	return Schema;
}

FNiagaraExt_DataInterfaceSchema UNiagaraToolset_System::GetDataInterfaceSchema(TSubclassOf<UNiagaraDataInterface> DataInterfaceClass)
{
	FNiagaraExt_DataInterfaceSchema Schema;
	UNiagaraExternalEditUtilities::GetDataInterfaceSchema(DataInterfaceClass, Schema);
	return Schema;
}

FNiagaraExt_StackInputSchema UNiagaraToolset_System::GetStackInputSchema(const FNiagaraExt_StackItemReference& InputReference)
{
	FNiagaraExternalEditContext Context(InputReference);
	FNiagaraExt_StackInputSchema Schema;
	UNiagaraExternalEditUtilities::GetStackInputSchema(InputReference, Schema, Context);
	Error(Context.Errors);
	return Schema;
}

FNiagaraExt_ModuleSchema UNiagaraToolset_System::GetModuleSchema(const FNiagaraExt_StackItemReference& ModuleReference)
{
	FNiagaraExternalEditContext Context(ModuleReference);
	FNiagaraExt_ModuleSchema Schema;
	UNiagaraExternalEditUtilities::GetModuleSchema(ModuleReference, Schema, Context);
	Error(Context.Errors);
	return Schema;
}

FNiagaraExt_DynamicInputSchema UNiagaraToolset_System::GetDynamicInputSchema(const FNiagaraExt_StackItemReference& DynamicInputReference)
{
	FNiagaraExternalEditContext Context(DynamicInputReference);
	FNiagaraExt_DynamicInputSchema Schema;
	UNiagaraExternalEditUtilities::GetDynamicInputSchema(DynamicInputReference, Schema, Context);
	Error(Context.Errors);
	return Schema;
}

FNiagaraExt_ModuleSchema UNiagaraToolset_System::GetModuleSchemaFromAsset(const UNiagaraScript* ModuleAsset)
{
	FNiagaraExternalEditContext Context;
	FNiagaraExt_ModuleSchema Schema;
	UNiagaraExternalEditUtilities::GetModuleSchema(ModuleAsset, Schema, Context);
	Error(Context.Errors);
	return Schema;
}

FNiagaraExt_DynamicInputSchema UNiagaraToolset_System::GetDynamicInputSchemaFromAsset(const UNiagaraScript* DynamicInputAsset)
{
	FNiagaraExternalEditContext Context;
	FNiagaraExt_DynamicInputSchema Schema;
	UNiagaraExternalEditUtilities::GetDynamicInputSchema(DynamicInputAsset, Schema, Context);
	Error(Context.Errors);
	return Schema;
}

//////////////////////////////////////////////////////////////////////////
//Topology Layer

FNiagaraExt_SystemTopology UNiagaraToolset_System::GetSystemTopology(UNiagaraSystem* System)
{
	FNiagaraExternalEditContext Context(System);
	FNiagaraExt_SystemTopology Topology;
	UNiagaraExternalEditUtilities::GetSystemTopology(System, Topology, Context);
	Error(Context.Errors);
	return Topology;
}

FNiagaraExt_ScriptStackTopology UNiagaraToolset_System::GetScriptStackTopology(const FNiagaraExt_StackItemReference& ScriptRef)
{
	FNiagaraExternalEditContext Context(ScriptRef);
	FNiagaraExt_ScriptStackTopology Topology;
	UNiagaraExternalEditUtilities::GetScriptStackTopology(ScriptRef, Topology, Context);
	Error(Context.Errors);
	return Topology;
}

FNiagaraExt_EmitterTopology UNiagaraToolset_System::GetEmitterTopology(const FNiagaraExt_StackItemReference& EmitterRef)
{
	FNiagaraExternalEditContext Context(EmitterRef);
	FNiagaraExt_EmitterTopology Topology;
	UNiagaraExternalEditUtilities::GetEmitterTopology(EmitterRef, Topology, Context);
	Error(Context.Errors);
	return Topology;
}

FNiagaraExt_ModuleTopology UNiagaraToolset_System::GetModuleTopology(const FNiagaraExt_StackItemReference& ModuleRef)
{
	FNiagaraExternalEditContext Context(ModuleRef);
	FNiagaraExt_ModuleTopology Topology;
	UNiagaraExternalEditUtilities::GetModuleTopology(ModuleRef, Topology, Context);
	Error(Context.Errors);
	return Topology;
}

FNiagaraExt_StackInputTopology UNiagaraToolset_System::GetStackInputTopology(const FNiagaraExt_StackItemReference& StackInputRef)
{
	FNiagaraExternalEditContext Context(StackInputRef);
	FNiagaraExt_StackInputTopology Topology;
	UNiagaraExternalEditUtilities::GetStackInputTopology(StackInputRef, Topology, Context);
	Error(Context.Errors);
	return Topology;
}

//////////////////////////////////////////////////////////////////////////
//Data layer

FNiagaraExt_UserVariables UNiagaraToolset_System::GetUserVariables(UNiagaraSystem* System)
{
	FNiagaraExternalEditContext Context(System);
	FNiagaraExt_UserVariables Variables;
	UNiagaraExternalEditUtilities::GetUserVariables(System, Variables, Context);
	Error(Context.Errors);
	return Variables;
}

FNiagaraExt_SystemData UNiagaraToolset_System::GetSystemData(UNiagaraSystem* System)
{
	FNiagaraExternalEditContext Context(System);
	FNiagaraExt_SystemData Data;
	UNiagaraExternalEditUtilities::GetSystemData(System, Data, Context);
	Error(Context.Errors);
	return Data;
}

FNiagaraExt_EmitterData UNiagaraToolset_System::GetEmitterData(const FNiagaraExt_StackItemReference& EmitterRef)
{
	FNiagaraExternalEditContext Context(EmitterRef);
	FNiagaraExt_EmitterData Data;
	UNiagaraExternalEditUtilities::GetEmitterData(EmitterRef, Data, Context);
	Error(Context.Errors);
	return Data;
}

FNiagaraExt_RendererData UNiagaraToolset_System::GetRendererData(const FNiagaraExt_StackItemReference& RendererRef)
{
	FNiagaraExternalEditContext Context(RendererRef);
	FNiagaraExt_RendererData Data;
	UNiagaraExternalEditUtilities::GetRendererData(RendererRef, Data, Context);
	Error(Context.Errors);
	return Data;
}

FNiagaraExt_StackInputValue UNiagaraToolset_System::GetStackInputData(const FNiagaraExt_StackItemReference& StackInputRef)
{
	FNiagaraExternalEditContext Context(StackInputRef);	
	FNiagaraExt_StackInputValue Data;
	UNiagaraExternalEditUtilities::GetStackInputData(StackInputRef, Data, Context);
	Error(Context.Errors);
	return Data;
}

//////////////////////////////////////////////////////////////////////////

void UNiagaraToolset_System::SetSystemData(UNiagaraSystem* System, const FNiagaraExt_SystemData& SystemData)
{
	FNiagaraExternalEditContext Context(System);
	UNiagaraExternalEditUtilities::SetSystemData(System, SystemData, Context);
	Error(Context.Errors);
}

void UNiagaraToolset_System::SetEmitterData(const FNiagaraExt_StackItemReference& Emitter, const FNiagaraExt_EmitterData& EmitterData)
{
	FNiagaraExternalEditContext Context(Emitter);
	UNiagaraExternalEditUtilities::SetEmitterData(Emitter, EmitterData, Context);
	Error(Context.Errors);
}

void UNiagaraToolset_System::SetRendererData(const FNiagaraExt_StackItemReference& Renderer, const FNiagaraExt_RendererData& RendererData)
{
	FNiagaraExternalEditContext Context(Renderer);
	UNiagaraExternalEditUtilities::SetRendererData(Renderer, RendererData, Context);
	Error(Context.Errors);
}

FNiagaraExt_EmitterTopology UNiagaraToolset_System::AddEmitter(UNiagaraSystem* System, UNiagaraEmitter* TemplateEmitter, FName EmitterName)
{
	FNiagaraExternalEditContext Context(System);
	FNiagaraExt_EmitterTopology Topology;
	UNiagaraExternalEditUtilities::AddEmitter(TemplateEmitter, EmitterName, Topology, Context);
	Error(Context.Errors);
	return Topology;
}
	
void UNiagaraToolset_System::RemoveEmitter(const FNiagaraExt_StackItemReference& EmitterToRemove)
{
	FNiagaraExternalEditContext Context(EmitterToRemove);
	UNiagaraExternalEditUtilities::RemoveEmitter(EmitterToRemove, Context);
	Error(Context.Errors);
}

void UNiagaraToolset_System::AddRenderer(const FNiagaraExt_StackItemReference& NewRendererLocation, const TSubclassOf<UNiagaraRendererProperties> RendererClass)
{
	FNiagaraExternalEditContext Context(NewRendererLocation);
	UNiagaraExternalEditUtilities::AddRenderer(NewRendererLocation, RendererClass, Context);
	Error(Context.Errors);
}
	
void UNiagaraToolset_System::RemoveRenderer(const FNiagaraExt_StackItemReference& RendererToRemove)
{
	FNiagaraExternalEditContext Context(RendererToRemove);
	UNiagaraExternalEditUtilities::RemoveRenderer(RendererToRemove, Context);
	Error(Context.Errors);
}

FNiagaraExt_ModuleTopology UNiagaraToolset_System::AddModule(const FNiagaraExt_StackItemReference& ModuleLocationRef, const UNiagaraScript* ModuleAsset)
{
	FNiagaraExternalEditContext Context(ModuleLocationRef);
	FNiagaraExt_ModuleTopology Topology;
	UNiagaraExternalEditUtilities::AddModule(ModuleLocationRef, ModuleAsset, Topology, Context);
	Error(Context.Errors);
	return Topology;
}
	
void UNiagaraToolset_System::RemoveModule(const FNiagaraExt_StackItemReference& ModuleToRemove)
{
	FNiagaraExternalEditContext Context(ModuleToRemove);
	UNiagaraExternalEditUtilities::RemoveModule(ModuleToRemove, Context);
	Error(Context.Errors);
}

void UNiagaraToolset_System::SetModuleEnabled(const FNiagaraExt_StackItemReference& ModuleRef, bool bEnabled)
{
	FNiagaraExternalEditContext Context(ModuleRef);
	UNiagaraExternalEditUtilities::SetModuleEnabled(ModuleRef, bEnabled, Context);
	Error(Context.Errors);
}

FNiagaraExt_ModuleTopology UNiagaraToolset_System::AddSetParametersModule(const FNiagaraExt_StackItemReference& ModuleLocationRef, const TArray<FNiagaraExt_SetParameterEntry>& Parameters)
{
	FNiagaraExternalEditContext Context(ModuleLocationRef);
	FNiagaraExt_ModuleTopology Topology;
	UNiagaraExternalEditUtilities::AddSetParametersModule(ModuleLocationRef, Parameters, Topology, Context);
	Error(Context.Errors);
	return Topology;
}

FNiagaraExt_ModuleTopology UNiagaraToolset_System::AddSetParameterEntry(const FNiagaraExt_StackItemReference& ModuleRef, const FNiagaraExt_SetParameterEntry& Entry)
{
	FNiagaraExternalEditContext Context(ModuleRef);
	FNiagaraExt_ModuleTopology Topology;
	UNiagaraExternalEditUtilities::AddSetParameterEntry(ModuleRef, Entry, Topology, Context);
	Error(Context.Errors);
	return Topology;
}

void UNiagaraToolset_System::RemoveSetParameterEntry(const FNiagaraExt_StackItemReference& ModuleRef, FName ParameterName)
{
	FNiagaraExternalEditContext Context(ModuleRef);
	UNiagaraExternalEditUtilities::RemoveSetParameterEntry(ModuleRef, ParameterName, Context);
	Error(Context.Errors);
}

void UNiagaraToolset_System::AddUserVariables(UNiagaraSystem* System, const TArray<FNiagaraExt_UserVariable>& VariablesToAdd)
{
	FNiagaraExternalEditContext Context(System);
	for (const FNiagaraExt_UserVariable& VarToAdd : VariablesToAdd)
	{
		if (!VarToAdd.DefaultValue.IsValid())
		{
			const int32 TypeSize = VarToAdd.Type.GetSize();
			if (TypeSize > 0)
			{
				FNiagaraExt_UserVariable VarWithDefault = VarToAdd;
				TArray<uint8> ZeroBytes;
				ZeroBytes.SetNumZeroed(TypeSize);
				FNiagaraVariant ZeroVariant;
				ZeroVariant.SetBytes(ZeroBytes.GetData(), TypeSize);
				VarWithDefault.DefaultValue.Set(VarToAdd.Type, ZeroVariant);
				UNiagaraExternalEditUtilities::AddUserVariable(System, VarWithDefault, Context);
			}
			else
			{
				Context.Error(FText::Format(
					LOCTEXT("AddUserVariables_ZeroSizeType", "Cannot add user variable '{0}': type '{1}' has no fixed size (object or interface type) and no default value was provided. Specify an explicit default value."),
					FText::FromName(VarToAdd.Name),
					FText::FromString(VarToAdd.Type.GetName())));
			}
		}
		else
		{
			UNiagaraExternalEditUtilities::AddUserVariable(System, VarToAdd, Context);
		}
	}
	Error(Context.Errors);
}

void UNiagaraToolset_System::RemoveUserVariables(UNiagaraSystem* System, const TArray<FNiagaraExt_Variable>& VariablesToRemove)
{
	FNiagaraExternalEditContext Context(System);
	for(auto& VarToRemove : VariablesToRemove)
	{
		UNiagaraExternalEditUtilities::RemoveUserVariable(System, VarToRemove, Context);
	}
	Error(Context.Errors);
}

void UNiagaraToolset_System::SetStackInputData(const FNiagaraExt_StackItemReference& InputItemRef, const FNiagaraExt_StackInputValue& InputData)
{
	FNiagaraExternalEditContext Context(InputItemRef);
	UNiagaraExternalEditUtilities::SetStackInputData(InputItemRef, InputData, Context);
	Error(Context.Errors);
}

#undef LOCTEXT_NAMESPACE


