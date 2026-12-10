// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
