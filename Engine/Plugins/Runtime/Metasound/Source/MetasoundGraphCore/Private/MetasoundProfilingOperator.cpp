// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundProfilingOperator.h"

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "MetasoundRenderCost.h"
#include "MetasoundTrace.h"
#include "ProfilingDebugging/AssetMetadataTrace.h"

DEFINE_LOG_CATEGORY_STATIC(LogMetasoundProfiling, Log, All);

namespace Metasound
{
	namespace Profiling
	{
		int32 ProfileAllEnabled = 0;
		FAutoConsoleVariableRef CVarMetaSoundProfileAllEnabled(
			TEXT("au.MetaSound.ProfileAllGraphs"),
			ProfileAllEnabled,
			TEXT("Enable profiling of all MetaSound graphs. NOTE: If the node filter is set it will still apply (see au.Metasound.AddProfileNode)\n")
			TEXT("0: Disabled (default), !0: Enabled"),
			ECVF_Default);

#if UE_METASOUND_DEBUG_ENABLED
		int32 RelativeRenderCostEnabled = 0;
		FAutoConsoleVariableRef CVarMetaSoundProfilingRelativeRenderCost(
			TEXT("au.Metasound.Profiling.RelativeRenderCost"),
			RelativeRenderCostEnabled,
			TEXT("Log each profiled node's declared relative render cost, measured Execute time, and the ")
			TEXT("ms-per-render-cost-unit ratio (at Display, so no log-verbosity change is needed).\n")
			TEXT("Requires au.MetaSound.ProfileAllGraphs (and honors the node filter) to create the wrapper.\n")
			TEXT("0: Disabled (default), !0: Enabled"),
			ECVF_Default);
#endif // UE_METASOUND_DEBUG_ENABLED

		TArray<FString> ProfilingNodeFilter;

		void Init()
		{
			IConsoleManager::Get().RegisterConsoleCommand(
				TEXT("au.Metasound.Profiling.AddNodes"),
				TEXT("Adds the specified node class name(s) to the list of metasound nodes that will be profiled and visible in Insights."),
				FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
					{
						for (const FString& NodeName : Args)
						{
							ProfilingNodeFilter.AddUnique(NodeName);
						}
					}),
				ECVF_Default
			);
			IConsoleManager::Get().RegisterConsoleCommand(
				TEXT("au.Metasound.Profiling.ListNodes"),
				TEXT("Lists the node class names that will be profiled and visible in Insights."),
				FConsoleCommandDelegate::CreateLambda([]()
					{
						UE_LOGF(LogMetasoundProfiling, Display, "Metasound profiling limited to nodes with these names:");
						for (const FString& NodeName : ProfilingNodeFilter)
						{
							UE_LOGF(LogMetasoundProfiling, Display, "    %ls", *NodeName);
						}
					}),
				ECVF_Default
			);
			IConsoleManager::Get().RegisterConsoleCommand(
				TEXT("au.Metasound.Profiling.RemoveNodes"),
				TEXT("Removes the specified node class name(s) (or ALL if no names are provided) from the list of node types that will be profiled and visible in Insights."),
				FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
					{
						if (Args.Num() == 0)
						{
							ProfilingNodeFilter.Empty();
						}
						else
						{
							for (const FString& NodeName : Args)
							{
								ProfilingNodeFilter.Remove(NodeName);
							}
						}
					}),
				ECVF_Default
			);

		}

		bool OperatorShouldBeProfiled(const FNodeClassMetadata& NodeMetadata)
		{
			return ProfilingNodeFilter.IsEmpty() || ProfilingNodeFilter.Contains(NodeMetadata.ClassName.GetName().ToString());
		}

		bool ProfileAllGraphs()
		{
			return ProfileAllEnabled != 0;
		}
		
		
	}

#if UE_METASOUND_DEBUG_ENABLED
	void FProfilingOperator::SetAssetMetaData(const ThreadLocalDebug::FAssetMetaData& InAssetMetaData)
	{
		AssetMetaData = InAssetMetaData;
	}

	void FProfilingOperator::SetRenderCostRange(TWeakPtr<FGraphRenderCost> InGraphRenderCost, int32 InStartIndex, int32 InEndIndex)
	{
		RenderCostGraph = MoveTemp(InGraphRenderCost);
		RenderCostStartIndex = InStartIndex;
		RenderCostEndIndex = InEndIndex;
	}

	void FProfilingOperator::FlushRenderCostLog()
	{
		// Emit-if-nonzero: nothing accumulated since the last flush just returns.
		if (AccumBlocks <= 0)
		{
			return;
		}

		const double AvgUtil = AccumAudioSeconds > 0.0 ? AccumExecuteSeconds / AccumAudioSeconds : 0.0;
		const double AvgDeclared = AccumRenderCost / (double)AccumBlocks;
		if (AvgDeclared > UE_SMALL_NUMBER)
		{
			UE_LOGF(LogMetasoundProfiling, Display, "Function=%ls AvgUtil=%.6f AvgDeclared=%.4f UtilPerRRCUnit=%.6f Blocks=%lld",
				*InsightsExecuteEventName, AvgUtil, AvgDeclared, AvgUtil / AvgDeclared, AccumBlocks);
		}
		else
		{
			UE_LOGF(LogMetasoundProfiling, Display, "Function=%ls AvgUtil=%.6f AvgDeclared=%.4f UtilPerRRCUnit=undefined Blocks=%lld",
				*InsightsExecuteEventName, AvgUtil, AvgDeclared, AccumBlocks);
		}

		AccumExecuteSeconds = 0.0;
		AccumAudioSeconds = 0.0;
		AccumRenderCost = 0.0;
		AccumBlocks = 0;
	}
#endif // #if UE_METASOUND_DEBUG_ENABLED

	FProfilingOperator::~FProfilingOperator()
	{
#if UE_METASOUND_DEBUG_ENABLED
		FlushRenderCostLog();
#endif // #if UE_METASOUND_DEBUG_ENABLED
	}

	void FProfilingOperator::StaticReset(IOperator* InOperator, const IOperator::FResetParams& InParams)
	{
		FProfilingOperator* DerivedOperator = static_cast<FProfilingOperator*>(InOperator);
		check(nullptr != DerivedOperator);
		METASOUND_TRACE_CPUPROFILER_EVENT_SCOPE_FAST(DerivedOperator->InsightsResetEventSpecId, *DerivedOperator->InsightsResetEventName);

#if UE_METASOUND_DEBUG_ENABLED
		// The operator cache calls Reset at both the start and end of a use; flush the just-finished use
		// (no-op at start-of-use). 
		DerivedOperator->FlushRenderCostLog();
#endif // #if UE_METASOUND_DEBUG_ENABLED

		// The inner operator may have no Reset function (GetResetFunction wraps unconditionally now).
		if (DerivedOperator->ResetFunction)
		{
			DerivedOperator->ResetFunction(DerivedOperator->Operator.Get(), InParams);
		}
	}

	void FProfilingOperator::StaticExecute(IOperator* InOperator)
	{
		METASOUND_TRACE_CPUPROFILER_EVENT_SCOPE(Metasound::FProfilingOperator::Execute);
		FProfilingOperator* DerivedOperator = static_cast<FProfilingOperator*>(InOperator);
		check(nullptr != DerivedOperator && DerivedOperator->ExecuteFunction); 
		METASOUND_TRACE_CPUPROFILER_EVENT_SCOPE_FAST(DerivedOperator->InsightsExecuteEventSpecId, *DerivedOperator->InsightsExecuteEventName);

#if UE_METASOUND_DEBUG_ENABLED
		const ThreadLocalDebug::FAssetMetaData& AssetMetaData = DerivedOperator->AssetMetaData;
		UE_TRACE_METADATA_SCOPE_ASSET_FNAME(AssetMetaData.AssetName, AssetMetaData.ClassName, AssetMetaData.AssetPath);

		// When au.Metasound.Profiling.RelativeRenderCost is set, accumulate this node's Execute time and its
		// per-block declared cost over the operator's lifetime; the summary is emitted once at end-of-life
		// (StaticReset / dtor).
		if (Profiling::RelativeRenderCostEnabled != 0)
		{
			double ExecuteSeconds = 0.0;
			{
				const uint64 StartCycles = FPlatformTime::Cycles64();
				DerivedOperator->ExecuteFunction(DerivedOperator->Operator.Get());
				ExecuteSeconds = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartCycles);
			}

			float DeclaredCost = 0.f;
			if (const TSharedPtr<FGraphRenderCost> PinnedRenderCostGraph = DerivedOperator->RenderCostGraph.Pin())
			{
				DeclaredCost = PinnedRenderCostGraph->ComputeRenderCostForRange(DerivedOperator->RenderCostStartIndex, DerivedOperator->RenderCostEndIndex);
			}

			DerivedOperator->AccumExecuteSeconds += ExecuteSeconds;
			DerivedOperator->AccumAudioSeconds += DerivedOperator->BlockAudioSeconds;
			DerivedOperator->AccumRenderCost += DeclaredCost;
			++DerivedOperator->AccumBlocks;
			return;
		}
#endif // #if UE_METASOUND_DEBUG_ENABLED

		DerivedOperator->ExecuteFunction(DerivedOperator->Operator.Get());
	}

	void FProfilingOperator::StaticPostExecute(IOperator* InOperator)
	{
		FProfilingOperator* DerivedOperator = static_cast<FProfilingOperator*>(InOperator);
		check(nullptr != DerivedOperator && DerivedOperator->PostExecuteFunction);
		METASOUND_TRACE_CPUPROFILER_EVENT_SCOPE_FAST(DerivedOperator->InsightsPostExecuteEventSpecId, *DerivedOperator->InsightsPostExecuteEventName);
		DerivedOperator->PostExecuteFunction(DerivedOperator->Operator.Get());
	}

}
