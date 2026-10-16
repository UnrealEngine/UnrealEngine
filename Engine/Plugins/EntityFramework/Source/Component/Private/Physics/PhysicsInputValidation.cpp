// Copyright Epic Games, Inc. All Rights Reserved.

#include "Physics/PhysicsInputValidation.h"

#include "EngineLogs.h"
#include "HAL/IConsoleManager.h"
#include "UObject/Object.h"
#include "VerseVM/VVMRuntimeError.h"

namespace verse::PhysicsInputValidation
{
	static TAutoConsoleVariable<bool> CVarRejectedInputIsRuntimeError(
		TEXT("SceneGraph.Physics.RejectedInputIsRuntimeError"),
		false,
		TEXT("If true, a mesh part physics function that rejects a call causes a Verse runtime error. ")
		TEXT("A function rejects a call if an input value is invalid (for example NaN or Inf), or if the state of the ")
		TEXT("physics bodies does not allow the call. Otherwise the function logs a warning and makes no change."),
		ECVF_Default);

	void ReportRejectedInput(const UObject* Owner, const TCHAR* FunctionName, const FString& Reason)
	{
		UE_LOGF(LogPhysics, Warning, "%ls on '%ls' rejected the input: %ls. The call has no effect.",
			FunctionName, *GetNameSafe(Owner), *Reason);
		if (CVarRejectedInputIsRuntimeError.GetValueOnAnyThread())
		{
			RAISE_VERSE_RUNTIME_ERROR_FORMAT(
				::Verse::ERuntimeDiagnostic::ErrRuntime_NativeInternal,
				TEXT("%s on '%s' rejected the input: %s"),
				FunctionName, *GetNameSafe(Owner), *Reason);
		}
	}

	bool ValidateFinite(const UObject* Owner, const TCHAR* FunctionName, const TCHAR* ParameterName, double Value)
	{
		if (FMath::IsFinite(Value))
		{
			return true;
		}

		ReportRejectedInput(Owner, FunctionName,
			FString::Printf(TEXT("%s (%f) is NaN or infinite"), ParameterName, Value));
		return false;
	}

	bool ValidateFinite(
		const UObject* Owner, const TCHAR* FunctionName, const TCHAR* ParameterName, const FVVector3& Value)
	{
		if (FMath::IsFinite(Value.Left) && FMath::IsFinite(Value.Up) && FMath::IsFinite(Value.Forward))
		{
			return true;
		}

		ReportRejectedInput(Owner, FunctionName,
			FString::Printf(TEXT("%s (Left=%f, Up=%f, Forward=%f) contains NaN or infinite components"),
				ParameterName, Value.Left, Value.Up, Value.Forward));
		return false;
	}

	bool ValidateCalculatedFinite(const UObject* Owner, const TCHAR* FunctionName, const FVector& Value)
	{
		if (FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z))
		{
			return true;
		}

		ReportRejectedInput(Owner, FunctionName, TEXT("the values calculated for the physics bodies are not finite"));
		return false;
	}
}
