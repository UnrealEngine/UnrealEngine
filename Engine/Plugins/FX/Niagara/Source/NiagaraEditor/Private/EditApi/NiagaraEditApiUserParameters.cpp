// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditApi/NiagaraEditApiUserParameters.h"

#include "AssetOperations/NiagaraSystemAssetOperations.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "NiagaraDataInterface.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraSystem.h"
#include "NiagaraUserRedirectionParameterStore.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiUserParameters)

namespace NiagaraEditApiUserParametersPrivate
{
	using UE::Niagara::EditApi::RaiseError;

	bool ValidateName(FName Name)
	{
		if (!UE::Niagara::AssetOperations::IsValidUserParameterName(Name))
		{
			RaiseError<void>(TEXT("A User parameter needs a fully qualified name such as 'User.Intensity'."));
			return false;
		}
		return true;
	}

	bool Resolve(UNiagaraSystem* System, const FNiagaraApiVariableDescriptor& Descriptor, FNiagaraVariableBase& OutVariable, bool bMustExist = true)
	{
		if (System == nullptr)
		{
			RaiseError<void>(TEXT("No Niagara system was given."));
			return false;
		}
		if (!ValidateName(Descriptor.Name))
		{
			return false;
		}
		FString Error;
		if (!Descriptor.ToVariable(OutVariable, Error))
		{
			RaiseError<void>(Error);
			return false;
		}
		if (bMustExist)
		{
			const FNiagaraVariableWithOffset* Stored = System->GetExposedParameters().FindParameterVariable(OutVariable);
			if (Stored == nullptr || Stored->GetName() != Descriptor.Name || Stored->GetType() != OutVariable.GetType())
			{
				RaiseError<void>(FString::Printf(TEXT("'%s' does not resolve to that exact User parameter on '%s'."), *Descriptor.ToDisplayString(), *System->GetName()));
				return false;
			}
		}
		return true;
	}

	bool ResolveValue(const FNiagaraApiLiteral& Literal, const FNiagaraVariableBase& Variable, FNiagaraVariant& OutValue)
	{
		FNiagaraTypeDefinition Type;
		FString Error;
		if (!Literal.ToNative(Type, OutValue, Error))
		{
			RaiseError<void>(Error);
			return false;
		}
		if (Type != Variable.GetType())
		{
			RaiseError<void>(TEXT("The literal must have exactly the parameter's Niagara type."));
			return false;
		}
		return true;
	}

}

TArray<FNiagaraApiVariableDescriptor> UNiagaraEditApiUserParameters::GetUserParameters(UNiagaraSystem* System) const
{
	using namespace NiagaraEditApiUserParametersPrivate;
	if (System == nullptr)
	{
		return RaiseError<TArray<FNiagaraApiVariableDescriptor>>(TEXT("No Niagara system was given."));
	}
	TArray<FNiagaraVariable> Parameters;
	System->GetExposedParameters().GetParameters(Parameters);
	TArray<FNiagaraApiVariableDescriptor> Result;
	for (const FNiagaraVariable& Parameter : Parameters)
	{
		if (FNiagaraUserRedirectionParameterStore::IsUserParameter(Parameter))
		{
			Result.Add(FNiagaraApiVariableDescriptor::FromVariable(Parameter));
		}
	}
	return Result;
}

FNiagaraApiLiteral UNiagaraEditApiUserParameters::GetUserParameter(UNiagaraSystem* System, const FNiagaraApiVariableDescriptor& Variable) const
{
	using namespace NiagaraEditApiUserParametersPrivate;
	FNiagaraVariableBase NativeVariable;
	if (!Resolve(System, Variable, NativeVariable))
	{
		return FNiagaraApiLiteral();
	}
	FNiagaraVariant Value;
	if (!UE::Niagara::AssetOperations::GetUserParameterDefaultValue(*System, NativeVariable, Value))
	{
		return RaiseError<FNiagaraApiLiteral>(TEXT("The parameter does not have a supported literal value."));
	}
	if (NativeVariable.IsDataInterface())
	{
		UNiagaraDataInterface* Detached = DuplicateObject<UNiagaraDataInterface>(Value.GetDataInterface(), GetTransientPackage());
		Value = FNiagaraVariant(Detached);
	}
	return FNiagaraApiLiteral(NativeVariable.GetType(), Value);
}

void UNiagaraEditApiUserParameters::SetUserParameter(UNiagaraSystem* System, const FNiagaraApiVariableDescriptor& Variable, const FNiagaraApiLiteral& Value, bool bShouldTransact)
{
	using namespace NiagaraEditApiUserParametersPrivate;
	FNiagaraVariableBase NativeVariable;
	FNiagaraVariant NativeValue;
	if (!Resolve(System, Variable, NativeVariable) || !ResolveValue(Value, NativeVariable, NativeValue))
	{
		return;
	}
	if (!UE::Niagara::AssetOperations::SetUserParameterDefaultValue(*System, NativeVariable, NativeValue, bShouldTransact))
	{
		RaiseError<void>(TEXT("The parameter default could not be updated."));
	}
}

void UNiagaraEditApiUserParameters::CreateUserParameter(UNiagaraSystem* System, const FNiagaraApiVariableDescriptor& Variable, const FNiagaraApiLiteral& InitialValue, bool bShouldTransact)
{
	using namespace NiagaraEditApiUserParametersPrivate;
	FNiagaraVariableBase NativeVariable;
	FNiagaraVariant NativeValue;
	if (!Resolve(System, Variable, NativeVariable, false) || !ResolveValue(InitialValue, NativeVariable, NativeValue))
	{
		return;
	}
	if (!UE::Niagara::AssetOperations::CreateUserParameter(*System, NativeVariable, NativeValue, bShouldTransact))
	{
		RaiseError<void>(TEXT("The User parameter could not be created with that initial value."));
	}
}

FNiagaraApiVariableDescriptor UNiagaraEditApiUserParameters::RenameUserParameter(UNiagaraSystem* System, const FNiagaraApiVariableDescriptor& Variable, FName NewName, bool bShouldTransact)
{
	using namespace NiagaraEditApiUserParametersPrivate;
	FNiagaraVariableBase NativeVariable;
	if (!Resolve(System, Variable, NativeVariable) || !ValidateName(NewName))
	{
		return FNiagaraApiVariableDescriptor();
	}
	if (Variable.Name == NewName)
	{
		return Variable;
	}
	const FNiagaraVariableBase Renamed(NativeVariable.GetType(), NewName);
	if (!UE::Niagara::AssetOperations::IsUserParameterNameAvailable(*System, Renamed))
	{
		return RaiseError<FNiagaraApiVariableDescriptor>(TEXT("The requested name conflicts with a stored User parameter or its short name."));
	}
	// The shared editor path also repairs graph inputs, metadata and renderer bindings.
	if (!FNiagaraEditorUtilities::UserParameters::RenameUserParameterForSystem(*System, NativeVariable, Renamed, bShouldTransact))
	{
		return RaiseError<FNiagaraApiVariableDescriptor>(TEXT("The editor could not rename the User parameter."));
	}
	return FNiagaraApiVariableDescriptor::FromVariable(Renamed);
}

void UNiagaraEditApiUserParameters::RemoveUserParameter(UNiagaraSystem* System, const FNiagaraApiVariableDescriptor& Variable, bool bShouldTransact)
{
	using namespace NiagaraEditApiUserParametersPrivate;
	FNiagaraVariableBase NativeVariable;
	if (!Resolve(System, Variable, NativeVariable))
	{
		return;
	}
	// Deletion resets linked stack inputs before removing their source default.
	if (!FNiagaraEditorUtilities::UserParameters::RemoveUserParameterFromSystem(*System, NativeVariable, bShouldTransact))
	{
		RaiseError<void>(TEXT("The editor could not remove the User parameter."));
	}
}
