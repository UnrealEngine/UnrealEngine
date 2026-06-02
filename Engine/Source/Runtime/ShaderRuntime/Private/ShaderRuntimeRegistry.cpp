// Copyright Epic Games, Inc. All Rights Reserved.

#include "ShaderRuntimeRegistry.h"
#include "IShaderRuntimeModule.h"
#include "HAL/IConsoleManager.h"
#include "ShaderRuntimeCommon.h"
#include "IShaderRuntime.h"
#include "IShaderRuntimeMaterializer.h"
#include "RHIStrings.h"

static FAutoConsoleCommand CVarShaderRuntimeDump(
	TEXT("r.ShaderRuntime.Dump"),
	TEXT(""),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		FShaderRuntimeRegistry& Registry = FShaderRuntimeRegistry::Get();
		Registry.Dump(!Args.IsEmpty() && Args[0] == "detailed");
	})
);

FShaderRuntimeRegistry& FShaderRuntimeRegistry::Get()
{
	// TODO: ...
	IShaderRuntimeModule::Get();
	
	static FShaderRuntimeRegistry Instance;
	return Instance;
}

void FShaderRuntimeRegistry::Dump(bool bDetailed)
{
	for (auto&& [Key, Runtime] : Runtimes)
	{
		UE_LOG(LogShaderRuntime, Display, TEXT("%s"), *ShaderPlatformToPlatformName(Key).ToString());
		
		if (IShaderRuntimeMaterializer* Materializer = Runtime->GetMaterializer())
		{
			Materializer->Dump(bDetailed);
		}
	}
}