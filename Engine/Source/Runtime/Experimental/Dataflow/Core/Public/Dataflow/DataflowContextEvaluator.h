// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/TaskGraphInterfaces.h"
#include "Containers/Array.h"
#include "Misc/Guid.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Containers/Ticker.h"
#include "Tasks/Task.h"

struct FDataflowNode;
struct FDataflowOutput;

namespace UE::Dataflow
{
	struct FCompiledGraph;
	class FGraph;

	class FContext;

	using FOnPostEvaluationFunction = TFunction<void(FContext&)>;

	/*
	* Asynchronously evaluate a dataflow nodes
	* This may be slower than executing the graph in one go synchronously but this offers the following advantage:
	* - this can be cancelled at anytime ( only the in progress node will have finish evaluating while all the pending ones will be discarded )
	* - nodes that need to run on the game thread will do so ( see FDataflowNode EvaluateOnGameThreadOnly method )
	*/
	struct FContextEvaluator
	{
	public:
		using FNodeId = FGuid;

		struct FEvaluationEntry
		{
			FNodeId Id;
			TWeakPtr<const FDataflowNode> WeakNode;
			FOnPostEvaluationFunction OnPostEvaluation;

			bool operator == (const FEvaluationEntry& Other) const
			{
				return Id == Other.Id;
			}
			bool operator == (const FNodeId& Other) const
			{
				return (Id == Other);
			}

			FString ToString() const;
		};

		FContextEvaluator(FContext& InOwningContext)
			: OwningContext(InOwningContext)
		{
		}

		void ScheduleNodeEvaluation(const FDataflowNode& Node, FOnPostEvaluationFunction OnPostEvaluation);
		void ScheduleOutputEvaluation(const FDataflowOutput& Output, FOnPostEvaluationFunction OnPostEvaluation);

		void Process();
		void Cancel();
		void GetStats(int32& OutNumPendingTasks, int32& OutNumRunningTasks, int32& OutNumCompletedTasks) const;

		int32 GetNumPendingTasks() const { return PendingEvaluationEntries.Num(); }
		int32 GetNumRunningTasks() const { return RunningTasks.Num(); }
		int32 GetNumCompletedTasks() const { return CompletedTasks.Num(); }

	private:
		bool IsScheduledOrRunning(const FNodeId& Id) const;

		void FindInvalidUpstreamNodes(const FDataflowNode& Node, TArray<const FDataflowNode*>& OutInvalidUpstreamNodes);
		bool ShouldRunOnGameThread(const FDataflowNode& Node);
		void ScheduleEvaluation(const FEvaluationEntry& Entry);

		bool TryScheduleTask(const FEvaluationEntry& Entry);
		void ScheduleTask(const FEvaluationEntry& Entry);
		void ClearCompletedTasks();

		FContext& OwningContext;
		TMap<FNodeId, FEvaluationEntry> PendingEvaluationEntries;
		TMap<FNodeId, FGraphEventRef> RunningTasks;
		TSet<FNodeId> CompletedTasks;
	};

	struct IDataflowEvaluator
	{
		virtual ~IDataflowEvaluator() = default;
		virtual void Start(TSharedRef<const FGraph> InDataflowGraph, TSharedRef<const FCompiledGraph> InCompiledGraph, const FGuid& InNodeId, FOnPostEvaluationFunction OnPostEvaluation) = 0;
		virtual void Cancel() = 0;

		virtual bool IsRunning() const = 0;
		virtual float GetProgress() const = 0;
		virtual FText GetProgressMessage() const = 0;
	};


	/**
	* Evaluator progress tracking
	* Easy drop-in structure to set and get progress in a thread safe way 
	*/
	struct FThreadSafeProgressTracker
	{
	public:
		float GetProgress() const;
		FText GetProgressMessage() const;

		void SetProgress(float InCurrent, float InTotal, FName InNodeName);
		void SetProgress(float InProgress, FName InNodeName);
	
	private:
		mutable FCriticalSection ProgressLock;
		FName NodeName;
		float Progress = 0.f;
	};

	/**
	* This evaluator will evaluate the graph in one go when Start is called
	* This is useful for running simulation graph for example that needs to execute in exactly one frame
	* it is required to run from a worker thread and will assert if a node requires gamethread evaluation
	* Note that it is safe to cancel or query if its running or its progress from another thread 
	*/
	struct FDataflowDirectEvaluator : public IDataflowEvaluator
	{
	public:
		DATAFLOWCORE_API FDataflowDirectEvaluator(FContext& InOwningContext);
		virtual ~FDataflowDirectEvaluator() = default;

		//~ Begin IDataflowEvaluator interface
		virtual void Start(TSharedRef<const FGraph> InDataflowGraph, TSharedRef<const FCompiledGraph> InCompiledGraph, const FGuid& InNodeId, FOnPostEvaluationFunction OnPostEvaluation) override;
		virtual void Cancel() override;
		virtual bool IsRunning() const override;
		virtual float GetProgress() const override;
		virtual FText GetProgressMessage() const override;
		//~ End IDataflowEvaluator interface

	private:
		FContext& OwningContext;

		std::atomic<bool> bIsCanceled = false;
		std::atomic<bool> bIsRunning = false;

		FThreadSafeProgressTracker ProgressTracker;
	};

	/**
	* This evaluator will try evaluate the graph on the game thread tick 
	* It will run as many nodes it can based on a time budget 
	* Note that a node may take more than the budget and create hitches
	*/
	struct FDataflowTickEvaluator: public IDataflowEvaluator
	{
		DATAFLOWCORE_API FDataflowTickEvaluator(FContext& InOwningContext);
		DATAFLOWCORE_API virtual ~FDataflowTickEvaluator();

		//~ Begin IDataflowEvaluator interface
		virtual void Start(TSharedRef<const FGraph> InDataflowGraph, TSharedRef<const FCompiledGraph> InCompiledGraph, const FGuid& InNodeId, FOnPostEvaluationFunction OnPostEvaluation) override;
		virtual void Cancel() override;
		virtual bool IsRunning() const override;
		virtual float GetProgress() const override;
		virtual FText GetProgressMessage() const override;
		//~ End IDataflowEvaluator interface

	private:
		void Reset();
		bool Tick(float DeltaTime);
		void OnEvaluationCompleted();
		void OnEvaluationCanceled();

		FContext& OwningContext;
		TSharedPtr<const FCompiledGraph> CompiledGraph;
		TSharedPtr<const FGraph> DataflowGraph;
		FOnPostEvaluationFunction PostEvaluationFunction;
		FGuid NodeId;

		FTSTicker::FDelegateHandle TickDelegateHandle;

		int32 LastNodeIndex = INDEX_NONE;

		std::atomic<bool> bIsCanceled = false;
		std::atomic<bool> bIsRunning = false;

		FThreadSafeProgressTracker ProgressTracker;
	};

	/**
	* This evaluator will evaluate the graph in one go when Start is called
	* This is useful for running simulation graph for example that needs to execute in exactly one frame
	* it is required to run from a worker thread and will assert if a node requires gamethread evaluation
	* Note that it is safe to cancel or query if its running or its progress from another thread
	*/
	struct FDataflowTaskGraphEvaluator : public IDataflowEvaluator
	{
	public:
		DATAFLOWCORE_API FDataflowTaskGraphEvaluator(FContext& InOwningContext);
		virtual ~FDataflowTaskGraphEvaluator() = default;

		//~ Begin IDataflowEvaluator interface
		virtual void Start(TSharedRef<const FGraph> InDataflowGraph, TSharedRef<const FCompiledGraph> InCompiledGraph, const FGuid& InNodeId, FOnPostEvaluationFunction OnPostEvaluation) override;
		virtual void Cancel() override;
		virtual bool IsRunning() const override;
		virtual float GetProgress() const override;
		virtual FText GetProgressMessage() const override;
		//~ End IDataflowEvaluator interface

	private:
		FContext& OwningContext;

		UE::Tasks::FTask CompletionTask;
		TSharedRef<UE::Tasks::FCancellationToken> CancellationToken;

		FThreadSafeProgressTracker ProgressTracker;
	};
}


