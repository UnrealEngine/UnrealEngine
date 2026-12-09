// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "NiagaraCommon.h"
#include "NiagaraCompilationTasks.h"
#include "NiagaraCompiler.h"
#include "NiagaraHlslTranslator.h"
#include "NiagaraTypes.h"
#include "Tasks/Task.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraGpuScriptCompileKeepsBakedParametersTest, "System.Plugins.Niagara.Compilation.GpuScriptMetaData.CompileForGpuKeepsBakedRapidIterationParameters", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraGpuScriptCompileKeepsBakedParametersTest::RunTest(const FString& Parameters)
{
	using FCompileTaskInfo = FNiagaraSystemCompilationTask::FCompileTaskInfo;

	FNiagaraVariable BakedParameter(FNiagaraTypeDefinition::GetFloatDef(), FName("Constants.Emitter.Module.SpawnRate"));
	BakedParameter.SetValue(42.0f);

	// The TranslateForGpu path: the script metadata comes from the translation.
	FCompileTaskInfo TranslateTask;
	TranslateTask.BakedRapidIterationParameters.Add(BakedParameter);
	TranslateTask.RetrieveTranslateResult();

	// The CompileForGpu path: the script metadata comes from the shader map compiler. No shader platforms are added, so no shader is compiled.
	FCompileTaskInfo CompileTask;
	CompileTask.BakedRapidIterationParameters.Add(BakedParameter);
	CompileTask.CompileResultsReadyEvent = MakeUnique<UE::Tasks::FTaskEvent>(UE_SOURCE_LOCATION);
	CompileTask.ShaderMapCompiler = MakeUnique<FNiagaraShaderMapCompiler>(nullptr, nullptr);
	CompileTask.ShaderMapCompiler->CompileScript(
		FNiagaraVMExecutableDataId(),
		TEXT("GpuScriptMetaDataTest"),
		TEXT("GpuScriptMetaDataTest"),
		CompileTask.CompileOptions,
		CompileTask.TranslateResults,
		CompileTask.TranslateOutput,
		FString(),
		{});
	const bool bCompileFinished = CompileTask.RetrieveShaderMap(false);
	CompileTask.CompileResultsReadyEvent->Trigger();

	if (!TestTrue(TEXT("The shader map compile without platforms finished"), bCompileFinished)
		|| !TestTrue(TEXT("Both paths produced script metadata"), TranslateTask.ExeData.IsValid() && CompileTask.ExeData.IsValid()))
	{
		return true;
	}

	TestEqual(TEXT("The TranslateForGpu path keeps the baked rapid iteration parameters"), TranslateTask.ExeData->BakedRapidIterationParameters.Num(), 1);
	TestEqual(TEXT("The CompileForGpu path keeps the same baked rapid iteration parameters"), CompileTask.ExeData->BakedRapidIterationParameters.Num(), TranslateTask.ExeData->BakedRapidIterationParameters.Num());
	if (CompileTask.ExeData->BakedRapidIterationParameters.Num() == 1)
	{
		TestTrue(TEXT("The CompileForGpu path keeps the baked value"), CompileTask.ExeData->BakedRapidIterationParameters[0].HoldsSameData(BakedParameter));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
