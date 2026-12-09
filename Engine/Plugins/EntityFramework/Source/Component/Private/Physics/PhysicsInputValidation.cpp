// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Physics/PhysicsInputValidation.h"

#include "EngineLogs.h"
#include "UObject/Object.h"

namespace verse::PhysicsInputValidation
{
	void ReportRejectedInput(const UObject* Owner, const TCHAR* FunctionName, const FString& Reason)
	{
		UE_LOGF(LogPhysics, Warning, "%ls on '%ls' rejected the input: %ls. The call has no effect.",
			FunctionName, *GetNameSafe(Owner), *Reason);

		// Note that ideally we would provide an option to flag this up as an error that requires
		// immediate attention - e.g. through a verse debugger. This would allow developers to play
		// their game and debug problems if they arise, rather than have to monitor log output etc.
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
