// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

#define UE_API REMOTECONTROLCOMMON_API

class UClass;
class UFunction;
class UObject;
struct FRCAllowedRemoteFunctionCall;
struct FRCAllowedRemotePropertyAccess;

namespace UE::RemoteControl
{

struct FRCRemoteFunctionCallParams
{
	/** Required: Path to the object class containing the function prospect to call */
	const UClass* ObjectClass = nullptr;
	/** Required: Name of the function prospect to call */
	FString FunctionName;
};
/** Makes a remote function call with the given function and object. */
UE_API FRCRemoteFunctionCallParams MakeRemoteFunctionCallParams(const UObject* InObject, const UFunction* InFunction);

/** 
 * Checks whether the given parameters match the single allowed call.
 * @param InParams the call parameters (object class and function) to test
 * @param InAllowedCall the call to match
 * @return true if the remote call from the parameters is allowed
 */
UE_API bool IsRemoteFunctionCallAllowed(const FRCRemoteFunctionCallParams& InParams, const FRCAllowedRemoteFunctionCall& InAllowedCall);

/**
 * Returns true if the given remote call satisfy at least one of the given filters
 * @param InParams the call parameters (object class and function) to test
 * @param InAllowedCalls allowlist of calls
 * @return true if the remote call from the parameters is allowed
 */
UE_API bool IsRemoteFunctionCallAllowed(const FRCRemoteFunctionCallParams& InParams, TConstArrayView<FRCAllowedRemoteFunctionCall> InAllowedCalls);

struct FRCRemotePropertyAccessParams
{
	/** Required: Class of the object whose property is accessed */
	const UClass* ObjectClass = nullptr;
	/** Name of the top-level property accessed. Empty when the whole object is accessed. */
	FString PropertyName;
	/** Whether the access modifies the object. */
	bool bWriteAccess = true;
};

/**
 * Returns true if raw remote property access (the /remote/object/property family of routes) on this object is restricted by default.
 * Restricted objects are class default objects, archetypes/templates (and their subobjects) and UDeveloperSettings objects, since
 * their values are shared by every instance, are persisted to config and are consumed by editor tools.
 */
UE_API bool IsRemotePropertyAccessRestricted(const UObject* InObject);

/**
 * Checks whether the given parameters match the single allowed property access rule.
 * @param InParams the access parameters (object class and property) to test
 * @param InAllowedAccess the rule to match
 * @return true if the remote property access from the parameters is allowed
 */
UE_API bool IsRemotePropertyAccessAllowed(const FRCRemotePropertyAccessParams& InParams, const FRCAllowedRemotePropertyAccess& InAllowedAccess);

/**
 * Returns true if the given remote property access satisfies at least one of the given rules
 * @param InParams the access parameters (object class and property) to test
 * @param InAllowedAccesses allowlist of property accesses
 * @return true if the remote property access from the parameters is allowed
 */
UE_API bool IsRemotePropertyAccessAllowed(const FRCRemotePropertyAccessParams& InParams, TConstArrayView<FRCAllowedRemotePropertyAccess> InAllowedAccesses);

} // UE::RemoteControl

#undef UE_API
