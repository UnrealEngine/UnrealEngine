// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RCAllowedRemoteFunctionCallUtilities.h"
#include "Containers/ArrayView.h"
#include "RCAllowedRemoteFunctionCall.h"
#include "Engine/DeveloperSettings.h"
#include "UObject/Class.h"
#include "UObject/Object.h"

namespace UE::RemoteControl
{

namespace Private
{
	/** Shared class matching rule for the remote function call and remote property access allowlists. */
	bool IsClassRuleSatisfied(const UClass* InObjectClass, const FSoftClassPath& InAllowedClassPath, bool bInAllowChildClasses)
	{
		// No need to load the class here. Parent classes of a child should've already been loaded. 
		// Unresolved classes here mean that it wasn't the class itself or a parent in the first place.
		const UClass* const AllowedClass = InAllowedClassPath.ResolveClass();
		if (!AllowedClass || !InObjectClass)
		{
			return false;
		}

		return InObjectClass == AllowedClass || (bInAllowChildClasses && InObjectClass->IsChildOf(AllowedClass));
	}
}

FRCRemoteFunctionCallParams MakeRemoteFunctionCallParams(const UObject* InObject, const UFunction* InFunction)
{
	FRCRemoteFunctionCallParams CallParameters;
	CallParameters.ObjectClass = InObject ? InObject->GetClass() : nullptr;
	CallParameters.FunctionName = InFunction ? InFunction->GetName() : FString();
	return CallParameters;
}

bool IsRemoteFunctionCallAllowed(const FRCRemoteFunctionCallParams& InParams, const FRCAllowedRemoteFunctionCall& InAllowedCall)
{
	if (!InParams.ObjectClass || InParams.FunctionName.IsEmpty())
	{
		return false;
	}

	const bool bClassRuleSatisfied = Private::IsClassRuleSatisfied(InParams.ObjectClass, InAllowedCall.ClassPath, InAllowedCall.bAllowChildClasses);

	// Ignore case for consistency with how FNames are not case-sensitive (e.g. see FindFunctionByName)
	const bool bFunctionRuleSatisfied = !InAllowedCall.FunctionName.IsSet() || InParams.FunctionName.Equals(*InAllowedCall.FunctionName, ESearchCase::IgnoreCase);

	return bClassRuleSatisfied && bFunctionRuleSatisfied;
}

bool IsRemoteFunctionCallAllowed(const FRCRemoteFunctionCallParams& InParams, TConstArrayView<FRCAllowedRemoteFunctionCall> InAllowedCalls)
{
	if (!InParams.ObjectClass || InParams.FunctionName.IsEmpty())
	{
		return false;
	}

	for (const FRCAllowedRemoteFunctionCall& AllowedCall : InAllowedCalls)
	{
		if (IsRemoteFunctionCallAllowed(InParams, AllowedCall))
		{
			return true;
		}
	}
	return false;
}

bool IsRemotePropertyAccessRestricted(const UObject* InObject)
{
	if (!InObject)
	{
		return true;
	}

	// IsTemplate covers class default objects, archetypes and any subobject outered to them.
	return InObject->IsTemplate() || InObject->IsA<UDeveloperSettings>();
}

bool IsRemotePropertyAccessAllowed(const FRCRemotePropertyAccessParams& InParams, const FRCAllowedRemotePropertyAccess& InAllowedAccess)
{
	if (!InParams.ObjectClass)
	{
		return false;
	}

	const bool bClassRuleSatisfied = Private::IsClassRuleSatisfied(InParams.ObjectClass, InAllowedAccess.ClassPath, InAllowedAccess.bAllowChildClasses);

	// A property-specific rule never allows whole-object access. Ignore case for consistency with FName comparisons.
	const bool bPropertyRuleSatisfied = !InAllowedAccess.PropertyName.IsSet()
		|| (!InParams.PropertyName.IsEmpty() && InParams.PropertyName.Equals(*InAllowedAccess.PropertyName, ESearchCase::IgnoreCase));

	const bool bAccessRuleSatisfied = !InParams.bWriteAccess || !InAllowedAccess.bReadOnly;

	return bClassRuleSatisfied && bPropertyRuleSatisfied && bAccessRuleSatisfied;
}

bool IsRemotePropertyAccessAllowed(const FRCRemotePropertyAccessParams& InParams, TConstArrayView<FRCAllowedRemotePropertyAccess> InAllowedAccesses)
{
	if (!InParams.ObjectClass)
	{
		return false;
	}

	for (const FRCAllowedRemotePropertyAccess& AllowedAccess : InAllowedAccesses)
	{
		if (IsRemotePropertyAccessAllowed(InParams, AllowedAccess))
		{
			return true;
		}
	}
	return false;
}

} // UE::RemoteControl
