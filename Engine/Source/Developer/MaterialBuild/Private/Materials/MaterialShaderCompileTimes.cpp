// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialShaderCompileTimes.h"

#if WITH_EDITOR

#include "Containers/Map.h"
#include "CoreGlobals.h"
#include "MaterialShaderCompileTimesPrivate.h"
#include "Misc/AssertionMacros.h"
#include "ShaderCompilerJobTypes.h"

namespace UE::MaterialShaderCompileTimes
{
	namespace Private
	{
		struct FRecording
		{
			TArray<FMaterialShaderCompileTime> Times;
			/** Several requests can share one compiling shader map, each recording it until it stops. */
			int32 NumRecorders = 0;
		};

		// Usually empty: only compiles a script asked for the times of are recorded.
		TMap<uint32, FRecording>& GetRecordings()
		{
			static TMap<uint32, FRecording> Recordings;
			return Recordings;
		}
	}

	void StartRecording(uint32 CompilingId)
	{
		check(IsInGameThread());
		if (CompilingId != 0u)
		{
			++Private::GetRecordings().FindOrAdd(CompilingId).NumRecorders;
		}
	}

	TArray<FMaterialShaderCompileTime> StopRecording(uint32 CompilingId)
	{
		check(IsInGameThread());
		Private::FRecording* Recording = Private::GetRecordings().Find(CompilingId);
		if (Recording == nullptr)
		{
			return {};
		}

		if (--Recording->NumRecorders > 0)
		{
			return Recording->Times;
		}
		TArray<FMaterialShaderCompileTime> Times = MoveTemp(Recording->Times);
		Private::GetRecordings().Remove(CompilingId);
		return Times;
	}

	void RecordJob(uint32 CompilingId, const FShaderCompileJob& Job, const FShaderPipelineType* PipelineType)
	{
		check(IsInGameThread());
		if (Private::FRecording* Recording = Private::GetRecordings().Find(CompilingId))
		{
			FMaterialShaderCompileTime& Time = Recording->Times.AddDefaulted_GetRef();
			Time.ShaderType = Job.Key.ShaderType;
			Time.VertexFactoryType = Job.Key.VFType;
			Time.PipelineType = PipelineType;
			Time.PermutationId = Job.Key.PermutationId;
			Time.CompileSeconds = Job.Output.CompileTime;
			Time.PreprocessSeconds = Job.Output.PreprocessTime;
		}
	}
}

#endif // WITH_EDITOR
