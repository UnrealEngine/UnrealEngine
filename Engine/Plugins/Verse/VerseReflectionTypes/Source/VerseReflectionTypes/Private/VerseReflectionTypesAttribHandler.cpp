// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseReflectionTypesAttribHandler.h"

#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
#include "UObject/Class.h"
#include "UObject/Script.h"
#include "UObject/UnrealType.h"

namespace VerseReflectionTypesAttribHandlerInternal
{
	struct FRpcAttribute
	{
		const TCHAR* Name;
		EFunctionFlags Flags;
	};

	// One entry per `@rpc_*` attribute class declared in VerseReflectionTypes.native.verse.
	static const FRpcAttribute RpcAttributes[] =
	{
		{ TEXT("rpc_server_reliable"),      FUNC_Net | FUNC_NetServer    | FUNC_NetReliable },
		{ TEXT("rpc_server_unreliable"),    FUNC_Net | FUNC_NetServer                       },
		{ TEXT("rpc_client_reliable"),      FUNC_Net | FUNC_NetClient    | FUNC_NetReliable },
		{ TEXT("rpc_client_unreliable"),    FUNC_Net | FUNC_NetClient                       },
		{ TEXT("rpc_multicast_reliable"),   FUNC_Net | FUNC_NetMulticast | FUNC_NetReliable },
		{ TEXT("rpc_multicast_unreliable"), FUNC_Net | FUNC_NetMulticast                    },
	};

	static const FRpcAttribute* FindRpcAttribute(const FString& Name)
	{
		for (const FRpcAttribute& Attribute : RpcAttributes)
		{
			if (Name == Attribute.Name)
			{
				return &Attribute;
			}
		}
		return nullptr;
	}
}

void FVerseReflectionTypesAttribHandler::RegisterHandlerForAttributes()
{
	for (const VerseReflectionTypesAttribHandlerInternal::FRpcAttribute& Attribute : VerseReflectionTypesAttribHandlerInternal::RpcAttributes)
	{
		Verse::ICustomAttributeHandler::AttributeHandlers.Add(FName(Attribute.Name), this);
	}
}

bool FVerseReflectionTypesAttribHandler::ProcessAttribute(const Verse::CAttributeValue& Payload, const FFunctionDefinition& Definition, TArray<FString>& OutErrorMessages)
{
	using namespace Verse;
	using namespace VerseReflectionTypesAttribHandlerInternal;

	// The `@rpc_*` attributes have no fields and are applied bare, so they arrive as a type payload naming the attribute class.
	if (Payload.Type != EAttributeValueType::Type)
	{
		OutErrorMessages.Add(TEXT("Unhandled attribute type"));
		return false;
	}

	const CAttributeTypeValue& TypePayload = static_cast<const CAttributeTypeValue&>(Payload);
	const FRpcAttribute* RpcAttribute = FindRpcAttribute(TypePayload.TypeName);
	if (!RpcAttribute)
	{
		OutErrorMessages.Add(TEXT("Unhandled attribute type"));
		return false;
	}
	const FString AttributeName = FString::Printf(TEXT("`@%s`"), RpcAttribute->Name);

	UFunction* UeFunction = Definition.UeFunction;
	if (!UeFunction)
	{
		OutErrorMessages.Add(FString::Printf(TEXT("%s: attribute is not attached to a function."), *AttributeName));
		return false;
	}

	bool bOk = true;
	const FString FunctionName = UeFunction->GetName();

	// Backstop for the frontend check: a second rpc attribute on the same function would combine two directions.
	if (UeFunction->HasAnyFunctionFlags(FUNC_Net))
	{
		OutErrorMessages.Add(FString::Printf(TEXT("%s: function '%s' has more than one rpc attribute; exactly one `@rpc_*` attribute may be applied."), *AttributeName, *FunctionName));
		bOk = false;
	}

	if (UeFunction->HasAnyFunctionFlags(FUNC_Static))
	{
		OutErrorMessages.Add(FString::Printf(TEXT("%s: function '%s' is static; RPCs must be instance methods."), *AttributeName, *FunctionName));
		bOk = false;
	}

	// A Verse `:void` function without `<decides>` has no return property. `<decides>` adds an optional RetVal, so this
	// rejects it as well as any value-returning function. (A `<suspends>` RPC arrives here as its entry stub, a plain `:void`
	// function; the task-init function with its task RetVal is behind it.)
	if (UeFunction->GetReturnProperty() != nullptr || UeFunction->HasAnyFunctionFlags(FUNC_HasOutParms))
	{
		OutErrorMessages.Add(FString::Printf(TEXT("%s: function '%s' returns a value or has out parameters; RPCs must be `:void` and not `<decides>`."), *AttributeName, *FunctionName));
		bOk = false;
	}

	UClass* OwnerClass = UeFunction->GetOwnerClass();
	if (!OwnerClass || !(OwnerClass->IsChildOf(AActor::StaticClass()) || OwnerClass->IsChildOf(UActorComponent::StaticClass())))
	{
		OutErrorMessages.Add(FString::Printf(TEXT("%s: function '%s' is not a member of an actor or actor component class; RPCs are only supported on classes deriving from AActor or UActorComponent."), *AttributeName, *FunctionName));
		bOk = false;
	}
	else if (OwnerClass->HasAnyClassFlags(CLASS_ReplicationDataIsSetUp))
	{
		OutErrorMessages.Add(TEXT("Attributes are modifying replication data after it has already been setup"));
		bOk = false;
	}

	if (!bOk)
	{
		return false;
	}

	UeFunction->FunctionFlags |= RpcAttribute->Flags;
	return true;
}
