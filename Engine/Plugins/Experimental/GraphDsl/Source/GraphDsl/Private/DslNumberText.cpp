// Copyright Epic Games, Inc. All Rights Reserved.

#include "GraphDsl/DslNumberText.h"

namespace UE::GraphDsl
{
	FString CanonicalFloatText(float Value)
	{
		if (!FMath::IsFinite(Value))
		{
			// Non-finite spellings are emitted for completeness; comment color tags reject them.
			return FString::Printf(TEXT("%g"), Value);
		}
		for (int32 Precision = 1; Precision <= 9; ++Precision)
		{
			const FString Candidate = FString::Printf(TEXT("%.*g"), Precision, Value);
			if (FCString::Atof(*Candidate) == Value)
			{
				return Candidate;
			}
		}
		return FString::Printf(TEXT("%.9g"), Value);
	}

	double CanonicalFloat(float Value)
	{
		if (!FMath::IsFinite(Value))
		{
			return static_cast<double>(Value);
		}
		return FCString::Atod(*CanonicalFloatText(Value));
	}

	FString CanonicalDoubleText(double Value)
	{
		if (FMath::IsNaN(Value))
		{
			return TEXT("nan");
		}
		if (!FMath::IsFinite(Value))
		{
			return Value < 0.0 ? TEXT("-inf") : TEXT("inf");
		}

		FString Best;
		for (int32 Precision = 1; Precision <= 17; ++Precision)
		{
			const FString Candidate = FString::Printf(TEXT("%.*g"), Precision, Value);
			if (FCString::Atod(*Candidate) == Value)
			{
				Best = Candidate;
				break;
			}
		}
		if (Best.IsEmpty())
		{
			Best = FString::Printf(TEXT("%.17g"), Value);
		}

		// Ensure a Float literal stays a Float on reparse (integer-valued doubles like 1.0).
		if (!Best.Contains(TEXT(".")) && !Best.Contains(TEXT("e")) && !Best.Contains(TEXT("E"))
			&& !Best.Contains(TEXT("n")) && !Best.Contains(TEXT("i")))
		{
			Best += TEXT(".0");
		}
		return Best;
	}
}
