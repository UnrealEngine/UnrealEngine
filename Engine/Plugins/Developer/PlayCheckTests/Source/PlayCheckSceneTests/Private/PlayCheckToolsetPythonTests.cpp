// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckToolsetPythonTests.h"
#include "ModularTestSuite.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayCheckToolsetPythonTests)

void UPlayCheckToolsetTest_PythonCanLeaveOutOptionalArguments::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_METADATA && PLATFORM_WINDOWS
	struct FToolset
	{
		const TCHAR* Module;
		const TCHAR* Class;
	};
	const FToolset Toolsets[] = {
		{ TEXT("PlayCheckSceneToolset"), TEXT("/Script/PlayCheckSceneToolset.SceneQueryToolset") },
		{ TEXT("PlayCheckToolset"), TEXT("/Script/PlayCheckToolset.PlayCheckCameraToolset") },
		{ TEXT("PlayCheckToolset"), TEXT("/Script/PlayCheckToolset.PlayCheckCaptureToolset") },
		{ TEXT("PlayCheckToolset"), TEXT("/Script/PlayCheckToolset.PlayCheckDriveToolset") },
		{ TEXT("PlayCheckToolset"), TEXT("/Script/PlayCheckToolset.PlayCheckSessionToolset") },
	};

	int32 OptionalParameters = 0;
	TArray<FString> Required;
	for (const FToolset& Toolset : Toolsets)
	{
		FModuleManager::Get().LoadModule(Toolset.Module);
		const UClass* const Class = FindObject<UClass>(nullptr, Toolset.Class);
		TEST_REQUIRE_TRUE(*FString::Printf(TEXT("%s is loaded"), Toolset.Class), Class != nullptr);

		for (TFieldIterator<UFunction> FunctionIt(Class, EFieldIterationFlags::None); FunctionIt; ++FunctionIt)
		{
			const UFunction* const Function = *FunctionIt;
			if (!Function->HasMetaData(TEXT("PythonCallable")))
			{
				continue;
			}

			// As PyGenUtil's ExtractFunctionParams reads them: a default is CPP_Default_<Param> metadata, and only a
			// trailing run of defaulted input parameters keeps its defaults.
			TArray<const FProperty*> Inputs;
			for (TFieldIterator<FProperty> ParamIt(Function); ParamIt && ParamIt->HasAnyPropertyFlags(CPF_Parm); ++ParamIt)
			{
				const bool bOutput = ParamIt->HasAnyPropertyFlags(CPF_ReturnParm) || (ParamIt->HasAnyPropertyFlags(CPF_OutParm) && !ParamIt->HasAnyPropertyFlags(CPF_ReferenceParm));
				if (!bOutput)
				{
					Inputs.Add(*ParamIt);
				}
			}
			int32 FirstOfTrailingDefaults = Inputs.Num();
			while (FirstOfTrailingDefaults > 0 && Function->HasMetaData(*FString::Printf(TEXT("CPP_Default_%s"), *Inputs[FirstOfTrailingDefaults - 1]->GetName())))
			{
				--FirstOfTrailingDefaults;
			}
			for (int32 Index = 0; Index < Inputs.Num(); ++Index)
			{
				if (Inputs[Index]->IsA<FOptionalProperty>())
				{
					++OptionalParameters;
					if (Index < FirstOfTrailingDefaults)
					{
						Required.Add(FString::Printf(TEXT("%s.%s(%s)"), *Class->GetName(), *Function->GetName(), *Inputs[Index]->GetName()));
					}
				}
			}
		}
	}

	TEST_ASSERT_TRUE(TEXT("the toolsets have optional arguments to check"), OptionalParameters > 0);
	TEST_ASSERT_EQUAL_STRING(TEXT("optional arguments Python requires"), FString::Join(Required, TEXT(", ")), TEXT(""));
#endif
}
