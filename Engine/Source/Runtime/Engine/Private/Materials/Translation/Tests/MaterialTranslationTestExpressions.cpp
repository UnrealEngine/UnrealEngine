// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/Translation/Tests/MaterialTranslationTestExpressions.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialTranslationTestExpressions)

#if WITH_EDITOR

void UMaterialExpressionTranslationTestOutput::Build(FMaterialEmitter& Emitter)
{
	if (BuildFunction)
	{
		BuildFunction(Emitter);
	}
}

#endif // WITH_EDITOR
