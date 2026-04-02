// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraAIAssistantTools_Info.h"
#include "NiagaraExternalSystemEditorUtilities.h"
#include "NiagaraAIAssistantToolsSettings.h"

#include "JsonSchema/JsonSchemaGenerator.h"
#include "JsonObjectConverter.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonWriter.h"

#include "NiagaraDataInterfaceSkeletalMesh.h"

#include "NiagaraAIAssistantTools_System.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraAIAssistantTools_Info)

#define LOCTEXT_NAMESPACE "UNiagaraAIAssistantToolset_Info"

//Assistant was getting super confused about enum values so needed to give it some help.
//TODO: Investigate why this doesn't just work in core functionality.
FString UNiagaraAIAssistantToolset_Info::UEnum_Info(UEnum* Enum)
{
	if (Enum)
	{
		TSharedPtr<FJsonObject> JsonObj = MakeShared<FJsonObject>();
		JsonObj->SetStringField(TEXT("Name"), Enum->GetName());

		TArray<TSharedPtr<FJsonValue>> EnumValuesArray;
		for (int32 i = 0; i < Enum->NumEnums(); ++i)
		{
			TSharedPtr<FJsonObject> EnumValueObj = MakeShared<FJsonObject>();
			EnumValueObj->SetStringField(TEXT("Name"), Enum->GetNameStringByIndex(i));
			EnumValueObj->SetNumberField(TEXT("Value"), Enum->GetValueByIndex(i));
			EnumValueObj->SetStringField(TEXT("DisplayName"), Enum->GetDisplayNameTextByIndex(i).ToString());
			EnumValueObj->SetStringField(TEXT("Description"), Enum->GetToolTipTextByIndex(i).ToString());
			EnumValuesArray.Add(MakeShared<FJsonValueObject>(EnumValueObj));
		}

		JsonObj->SetArrayField(TEXT("Values"), EnumValuesArray);

		FString EnumJsonStr;
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&EnumJsonStr);
		FJsonSerializer::Serialize(JsonObj.ToSharedRef(), Writer);
		return EnumJsonStr;
	}

	return TEXT("{}");
}


TArray<FNiagaraAIAssistantAssetDiscoveryGroup> UNiagaraAIAssistantToolset_Info::GetAssetDiscoveryInfo()
{
	TArray<FNiagaraAIAssistantAssetDiscoveryGroup> Groups;
	
	const UNiagaraAIAssistantToolsSettings* Settings = GetDefault<UNiagaraAIAssistantToolsSettings>();
	if(Settings)
	{
		return Settings->AssetDiscoveryGroups;
	}

	return TArray<FNiagaraAIAssistantAssetDiscoveryGroup>();
}


//////////////////////////////////////////////////////////////////////////
//

static FString NiagaraOverview = TEXT(R"(
The following is an overview of Niagara. 
This doesn't need to be directly relayed to users unless specifically requested.
Niagara Overview:
	Niagara is Unreal Engine's VFX system.
	Below are a few common assets, classes and concepts.

	Niagara System: 
		The primary asset defining a Niagara effect. Contains one or more Niagara Emitters and exposes some User Variables to external users.

	Niagara Emitter:
		Niagara Systems are made up of one or more emitters.
		Emitters own and control the behavior of particles within a Niagara System.

	Niagara Script/ScriptStack/Module Stack:
		Niagara Particles, Emitter and Systems are controlled by execution of various "scripts".
		These are defined as stacks of Niagara Modules which each add some piece of logic to that script.
		These scripts operate on 3 levels; System->Emitter->Particle. Scripts can only write data for their own level. They can read data from any higher level.
		Each of these levels have a Spawn script to define the initial state and an Update script that runs every frame to control the evolution of data at that level.
		An example of this would be the Particle Spawn Script can set it's initial color to red and the Particle Update Script might gradually transition this to blue.

	UNiagaraScript:
		An asset that defines some piece of logic that is incorporated into the above mentioned System/Emitter/Particle Scripts of a Niagara System.
		These come in 3 varieties.
			1. Module Script: 
				Defines a Module in a Niagara Script Stack. They have a set of Inputs and Outputs 
			2. Dynamic Input: 
				A special type of module that provides only a single output and can be connected inline as an input to another module to provide that data type in some more complex way.
				An example of this is the FloatFromCurve Dynamic Input module that can read a Float Curve Data Interface and output the result as a single float that can be fed into any float stack/module input.
			3. Function Script:
				A reuseable set of logic that can be called from within Modules and Dynamic Inputs. Similar to a C++ function call.

	Stack Inputs / Module Inputs:
		Modules and Dynamic Inputs in a Script Stack expose Inputs to drive their logic.
		Each Input has a specific name and type.
		These can be one of the following types:
			1. Local: 
				An inline local constant value. 
			2. Linked
				Linked to another accessible variable of the same type.
			3. HLSL Expression
				Defined by a single rvalue hlsl expression of the correct type. e.g. \"float4(1.0,0.0,0.0,1.0)\"
			4. Data Interface
				The input is a Niagara Data Interface object.
			5. Dynamic Input
				An inline Dynamic Input module that outputs the correct type. Dynamic Inputs can themselves have inputs and can be chained leading to complex behaviors that all eventually result in the single data value for this input type.


	Niagara has it's own type system that utilizes references to UScriptStructs, UEnums or UClass objects to define the type.
	Some intrinsic types use custom Niagara UScriptStruct objects.
	float = /Script/Niagara/NiagaraFloat
	int32 = /Script/Niagara/NiagaraInt32
	bool = /Script/Niagara/NiagaraBool

	Other types use common engine structs such as FVector FQuat etc.


			)");

FString UAgentSkill_NiagaraBase::GeneratePrompt_Implementation(const FString& InitialInstructions) const
{
	TStringBuilder<16384> PromptBuilder;

	PromptBuilder << NiagaraOverview;

	for(const TSoftClassPtr<UToolsetDefinition>& SoftToolset : Toolsets)
	{
		if(UClass* ToolsetClass = SoftToolset.Get())
		{		
			if (UFunction* PromptFunction = ToolsetClass->FindFunctionByName(TEXT("GetToolsetPrompt")))
			{
				struct FFunctionParams
				{
					FString ReturnValue;
				} Params;
				ToolsetClass->ProcessEvent(PromptFunction, &Params);
				if(!Params.ReturnValue.IsEmpty())
				{
					PromptBuilder << Params.ReturnValue << TEXT("\n\n");
				}
			}
		}
	}
	
	PromptBuilder << InitialInstructions;

	//Expose asset information.
	if(AssetDiscoveryGroups.Num() > 0)
	{		
		PromptBuilder << TEXT("\nBelow is information describing groups of assets and their locations.\n");
		
		for(const FNiagaraAIAssistantAssetDiscoveryGroup& Group : AssetDiscoveryGroups)
		{
			TStringBuilder<1024> Paths;
			for(auto& Path : Group.Paths)
			{
				Paths << Path << TEXT("\n");
			}
			PromptBuilder << FString::Printf(TEXT("Description:\n%s\nPaths:\n%s"), *Group.Description, Paths.ToString());
		}
	}

	return PromptBuilder.ToString();
}

#undef LOCTEXT_NAMESPACE
