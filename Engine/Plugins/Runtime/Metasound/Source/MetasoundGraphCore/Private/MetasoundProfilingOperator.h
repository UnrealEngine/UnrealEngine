// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetasoundNodeInterface.h"
#include "MetasoundOperatorInterface.h"
#include "MetasoundOperatorSettings.h"
#include "MetasoundThreadLocalDebug.h"
#include "Templates/SharedPointer.h"

namespace Metasound
{
	class FGraphRenderCost;

	namespace Profiling
	{
		void Init();
		bool OperatorShouldBeProfiled(const FNodeClassMetadata& NodeMetadata);
		bool ProfileAllGraphs();
	}

	// This is a wrapper around any IOperator that causes its functions to be timed for Insights
	class FProfilingOperator : public IOperator
	{
	public:
		FProfilingOperator(
			TUniquePtr<IOperator>&& WrappedOperator, const INode* Node, const FOperatorSettings& InOperatorSettings)
				: Operator(MoveTemp(WrappedOperator))
				, ResetFunction(Operator->GetResetFunction())
				, ExecuteFunction(Operator->GetExecuteFunction())
				, PostExecuteFunction(Operator->GetPostExecuteFunction())
				, InsightsResetEventSpecId(0)
				, InsightsExecuteEventSpecId(0)
				, InsightsPostExecuteEventSpecId(0)
		{
			check(Operator);
			const FNodeClassMetadata& NodeMetadata = Node->GetMetadata();
			FName BaseEventName = NodeMetadata.ClassName.GetName();
			if (BaseEventName.IsNone())
			{
				BaseEventName = Node->GetInstanceName();
			}

			BaseEventName.AppendString(InsightsResetEventName);
			InsightsExecuteEventName = InsightsResetEventName;
			InsightsPostExecuteEventName = InsightsResetEventName;

			InsightsResetEventName.Append(TEXT("_RESET"));
			InsightsExecuteEventName.Append(TEXT("_EXECUTE"));
			InsightsPostExecuteEventName.Append(TEXT("_POSTEXECUTE"));

#if UE_METASOUND_DEBUG_ENABLED
			// Per-block audio duration — the node-utilization denominator (each Execute renders one block of
			// this many frames). Computed here so it doesn't depend on a Reset function being present.
			const float SampleRate = InOperatorSettings.GetSampleRate();
			BlockAudioSeconds = SampleRate > 0.f ? (double)InOperatorSettings.GetNumFramesPerBlock() / (double)SampleRate : 0.0;
#endif // #if UE_METASOUND_DEBUG_ENABLED
		}

#if UE_METASOUND_DEBUG_ENABLED
		void SetAssetMetaData(const ThreadLocalDebug::FAssetMetaData& InAssetMetaData);

		// Records the half-open [Start, End) range of FGraphRenderCost node indices this operator contributed
		// when it was built. The declared cost is read live each Execute (the wrapped operator sets it per
		// block) so it can be paired with the measured Execute time in the profiling log.
		void SetRenderCostRange(TWeakPtr<FGraphRenderCost> InGraphRenderCost, int32 InStartIndex, int32 InEndIndex);
#endif // #if UE_METASOUND_DEBUG_ENABLED

		virtual ~FProfilingOperator();

		virtual void BindInputs(FInputVertexInterfaceData& InVertexData) override
		{
			Operator->BindInputs(InVertexData);
		}

		virtual void BindOutputs(FOutputVertexInterfaceData& InVertexData) override
		{
			Operator->BindOutputs(InVertexData);
		}

		virtual FResetFunction GetResetFunction() override
		{
			// Always wrap Reset (even when the inner operator has none) so the render-cost flush runs at
			// end-of-use on the render thread for every profiled operator. Without this, a no-Reset operator
			// would only flush in its dtor — which runs on a background thread for pooled-then-evicted
			// operators, and would also blend successive pooled reuses into one summary. StaticReset calls
			// the inner Reset only when present.
			return &StaticReset;
		}
		virtual FExecuteFunction GetExecuteFunction() override
		{
			if (!ExecuteFunction)
			{
				return nullptr;
			}
			return &StaticExecute;
		}
		virtual FPostExecuteFunction GetPostExecuteFunction() override
		{
			if (!PostExecuteFunction)
			{
				return nullptr;
			}
			return &StaticPostExecute;
		}

		static void StaticReset(IOperator* InOperator, const IOperator::FResetParams& InParams);
		static void StaticExecute(IOperator* InOperator);
		static void StaticPostExecute(IOperator* InOperator);

	private:
#if UE_METASOUND_DEBUG_ENABLED
		// Emits the accumulated per-node summary (if any) and zeroes it. 
		void FlushRenderCostLog();

		ThreadLocalDebug::FAssetMetaData AssetMetaData;
		TWeakPtr<FGraphRenderCost>		 RenderCostGraph;
		int32							 RenderCostStartIndex = INDEX_NONE;
		int32							 RenderCostEndIndex = INDEX_NONE;

		// Raw lifetime accumulation for the per-node RRC summary, averaged in FlushRenderCostLog
		double							 AccumExecuteSeconds = 0.0;
		double							 AccumAudioSeconds = 0.0;
		double							 AccumRenderCost = 0.0;
		int64							 AccumBlocks = 0;
		double							 BlockAudioSeconds = 0.0;
#endif // #if UE_METASOUND_DEBUG_ENABLED
		
		TUniquePtr<IOperator>			 Operator;
		FResetFunction        			 ResetFunction;
		FExecuteFunction      			 ExecuteFunction;
		FPostExecuteFunction  			 PostExecuteFunction;
		FString               			 InsightsResetEventName;
		FString               			 InsightsExecuteEventName;
		FString               			 InsightsPostExecuteEventName;
		uint32                			 InsightsResetEventSpecId;
		uint32                			 InsightsExecuteEventSpecId;
		uint32                			 InsightsPostExecuteEventSpecId;
	};
}