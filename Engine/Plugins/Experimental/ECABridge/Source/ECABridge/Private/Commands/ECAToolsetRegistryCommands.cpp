// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commands/ECACommand.h"
#include "Misc/CoreDelegates.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonReader.h"

#if WITH_TOOLSET_REGISTRY
#include "ECABridgeToolset.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/Toolset.h"
#endif

//------------------------------------------------------------------------------
// ECABridge <-> ToolsetRegistry Integration
//
// This file provides two-way integration between ECABridge and the
// ToolsetRegistry plugin:
//
// 1. ECABridge commands exposed TO the ToolsetRegistry:
//    - Registers all ECABridge commands as a FToolset so other consumers
//      (Copilot, Blueprint agents, etc.) can discover and call them.
//
// 2. ToolsetRegistry tools accessible FROM ECABridge:
//    - MCP commands that let the AI list and execute tools from any
//      registered toolset (actor, asset, blueprint, material, etc.)
//------------------------------------------------------------------------------

#if WITH_TOOLSET_REGISTRY

// FECABridgeToolset is declared in ECABridgeToolset.h and defined in ECABridgeToolset.cpp

// Singleton for the ECABridge toolset instance
static TSharedPtr<FECABridgeToolset> GECABridgeToolset;

// Registration/unregistration helpers
static void RegisterECABridgeWithToolsetRegistry()
{
	auto Result = UToolsetRegistrySubsystem::Get(TEXT("ECABridge toolset registration"));
	if (Result.HasError())
	{
		UE_LOG(LogTemp, Log, TEXT("[ECABridge] ToolsetRegistry subsystem not available yet, will retry later"));
		return;
	}

	UToolsetRegistrySubsystem* Subsystem = Result.GetValue();
	if (!Subsystem)
	{
		return;
	}

	if (!GECABridgeToolset.IsValid())
	{
		GECABridgeToolset = MakeShared<FECABridgeToolset>();
	}

	if (Subsystem->ToolsetRegistry.RegisterToolset(GECABridgeToolset))
	{
		UE_LOG(LogTemp, Log, TEXT("[ECABridge] Registered %d commands with ToolsetRegistry as 'ECABridge' toolset"),
			FECACommandRegistry::Get().GetAllCommands().Num());
	}
}

static void UnregisterECABridgeFromToolsetRegistry()
{
	if (!GECABridgeToolset.IsValid())
	{
		return;
	}

	auto Result = UToolsetRegistrySubsystem::Get();
	if (!Result.HasError())
	{
		UToolsetRegistrySubsystem* Subsystem = Result.GetValue();
		if (Subsystem)
		{
			Subsystem->ToolsetRegistry.UnregisterToolset(GECABridgeToolset);
		}
	}

	GECABridgeToolset.Reset();
}

#endif // WITH_TOOLSET_REGISTRY

//------------------------------------------------------------------------------
// MCP Commands for ToolsetRegistry access
//------------------------------------------------------------------------------

//------------------------------------------------------------------------------
// toolset_list - List all registered toolsets and their tools
//------------------------------------------------------------------------------

class FECACommand_ToolsetList : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("toolset_list"); }
	virtual FString GetDescription() const override
	{
		return TEXT("List all registered toolsets in the ToolsetRegistry. Returns toolset names, versions, and their tool schemas. Use this to discover available tools from all registered toolsets (actor, asset, blueprint, material, etc.).");
	}
	virtual FString GetCategory() const override { return TEXT("ToolsetRegistry"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("toolset_name"), TEXT("string"), TEXT("If specified, only return the schema for this toolset"), false }
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override
	{
#if WITH_TOOLSET_REGISTRY
		auto SubsystemResult = UToolsetRegistrySubsystem::Get(TEXT("toolset_list"));
		if (SubsystemResult.HasError())
		{
			return FECACommandResult::Error(FString::Printf(TEXT("ToolsetRegistry not available: %s"), *SubsystemResult.GetError()));
		}

		UToolsetRegistrySubsystem* Subsystem = SubsystemResult.GetValue();

		FString ToolsetName;
		GetStringParam(Params, TEXT("toolset_name"), ToolsetName, false);

		TSharedPtr<FJsonObject> Result = MakeResult();

		if (!ToolsetName.IsEmpty())
		{
			// Find a specific toolset
			FString ErrorMsg;
			TSharedPtr<UE::ToolsetRegistry::FToolset> Toolset = Subsystem->ToolsetRegistry.Find(ToolsetName, true, &ErrorMsg);
			if (!Toolset.IsValid())
			{
				return FECACommandResult::Error(FString::Printf(TEXT("Toolset '%s' not found: %s"), *ToolsetName, *ErrorMsg));
			}

			Result->SetStringField(TEXT("schema"), Toolset->GetToolsetJsonSchema());
			Result->SetStringField(TEXT("toolset_name"), Toolset->GetToolsetName());
			Result->SetStringField(TEXT("toolset_version"), Toolset->GetToolsetVersion());
		}
		else
		{
			// Return all toolset schemas
			Result->SetStringField(TEXT("schemas"), Subsystem->ToolsetRegistry.GetToolsetJsonSchemas());
		}

		return FECACommandResult::Success(Result);
#else
		return FECACommandResult::Error(TEXT("ToolsetRegistry plugin not available. Compile with WITH_TOOLSET_REGISTRY=1."));
#endif
	}
};

//------------------------------------------------------------------------------
// toolset_call - Execute a tool from a registered toolset
//------------------------------------------------------------------------------

class FECACommand_ToolsetCall : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("toolset_call"); }
	virtual FString GetDescription() const override
	{
		return TEXT("Execute a tool from a registered toolset. Format: 'toolset_name.tool_name' or just 'tool_name' if unambiguous. Arguments are passed as JSON.");
	}
	virtual FString GetCategory() const override { return TEXT("ToolsetRegistry"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("tool"), TEXT("string"), TEXT("Tool identifier: 'toolset.tool_name' or just 'tool_name'"), true },
			{ TEXT("arguments"), TEXT("string"), TEXT("JSON arguments for the tool"), false, TEXT("{}") }
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override
	{
#if WITH_TOOLSET_REGISTRY
		FString ToolIdentifier;
		if (!GetStringParam(Params, TEXT("tool"), ToolIdentifier))
		{
			return FECACommandResult::Error(TEXT("Missing required parameter: tool"));
		}

		FString Arguments = TEXT("{}");
		GetStringParam(Params, TEXT("arguments"), Arguments, false);

		// Also accept arguments as an object (not just string)
		const TSharedPtr<FJsonObject>* ArgsObjPtr;
		if (Params->TryGetObjectField(TEXT("arguments"), ArgsObjPtr))
		{
			FString ArgsJson;
			TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&ArgsJson);
			FJsonSerializer::Serialize((*ArgsObjPtr).ToSharedRef(), Writer);
			Arguments = ArgsJson;
		}

		auto SubsystemResult = UToolsetRegistrySubsystem::Get(TEXT("toolset_call"));
		if (SubsystemResult.HasError())
		{
			return FECACommandResult::Error(FString::Printf(TEXT("ToolsetRegistry not available: %s"), *SubsystemResult.GetError()));
		}

		UToolsetRegistrySubsystem* Subsystem = SubsystemResult.GetValue();

		// Parse tool descriptor (handles "toolset.tool" format)
		auto DescriptorResult = UE::ToolsetRegistry::FToolDescriptor::FromString(ToolIdentifier, true);
		if (DescriptorResult.HasError())
		{
			return FECACommandResult::Error(FString::Printf(TEXT("Invalid tool identifier '%s': %s"), *ToolIdentifier, *DescriptorResult.GetError()));
		}

		// Execute the tool - this returns a future, we need to wait for it
		TFuture<TValueOrError<FString, FString>> Future =
			Subsystem->ToolsetRegistry.ExecuteTool(DescriptorResult.GetValue(), Arguments);

		// Block and wait for the result (MCP is synchronous request/response)
		Future.Wait();
		TValueOrError<FString, FString> ToolResult = Future.Get();

		if (ToolResult.HasError())
		{
			return FECACommandResult::Error(ToolResult.GetError());
		}

		// Parse the result JSON string back into an object
		FString ResultJson = ToolResult.GetValue();
		TSharedPtr<FJsonObject> ResultObj;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResultJson);
		if (FJsonSerializer::Deserialize(Reader, ResultObj) && ResultObj.IsValid())
		{
			return FECACommandResult::Success(ResultObj);
		}

		// If not parseable as JSON object, wrap as string
		TSharedPtr<FJsonObject> Result = MakeResult();
		Result->SetStringField(TEXT("result"), ResultJson);
		return FECACommandResult::Success(Result);
#else
		return FECACommandResult::Error(TEXT("ToolsetRegistry plugin not available. Compile with WITH_TOOLSET_REGISTRY=1."));
#endif
	}
};

//------------------------------------------------------------------------------
// Register commands and auto-register with ToolsetRegistry
//------------------------------------------------------------------------------

REGISTER_ECA_COMMAND(FECACommand_ToolsetList)
REGISTER_ECA_COMMAND(FECACommand_ToolsetCall)

// Auto-register ECABridge as a toolset when the engine initializes
#if WITH_TOOLSET_REGISTRY
struct FECAToolsetRegistryAutoRegister
{
	FECAToolsetRegistryAutoRegister()
	{
		// Defer registration until the editor is fully initialized
		// (ToolsetRegistrySubsystem may not exist yet at static init time)
		FCoreDelegates::GetOnPostEngineInit().AddLambda([]()
		{
			RegisterECABridgeWithToolsetRegistry();
		});
	}

	~FECAToolsetRegistryAutoRegister()
	{
		UnregisterECABridgeFromToolsetRegistry();
	}
};

static FECAToolsetRegistryAutoRegister GToolsetRegistryAutoRegister;
#endif