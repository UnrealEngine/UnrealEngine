// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowContextEvaluator.h"
#include "Dataflow/DataflowGraph.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowCompiledGraph.h"

#define LOCTEXT_NAMESPACE "DataflowEvaluator"

DEFINE_LOG_CATEGORY_STATIC(LogDataflowEvaluator, Log, All);

namespace UE::Dataflow
{
	void FContextEvaluator::ScheduleNodeEvaluation(const FDataflowNode& Node, FOnPostEvaluationFunction OnPostEvaluation)
	{
		FEvaluationEntry Entry
		{
			.Id = FNodeId{ Node.GetGuid() },
			.WeakNode = Node.AsWeak(),
			.OnPostEvaluation = OnPostEvaluation,
		};
		ScheduleEvaluation(Entry);
		Process();
	}

	void FContextEvaluator::ScheduleOutputEvaluation(const FDataflowOutput& Output, FOnPostEvaluationFunction OnPostEvaluation)
	{
		if (const FDataflowNode* Node = Output.GetOwningNode())
		{
			ScheduleNodeEvaluation(*Node, OnPostEvaluation);
		}
	}

	void FContextEvaluator::ScheduleEvaluation(const FEvaluationEntry& Entry)
	{
		if (IsScheduledOrRunning(Entry.Id))
		{
			UE_LOG(LogDataflowEvaluator, Verbose, TEXT("FContextEvaluator::ScheduleEvaluation : skipped [%s]"), *Entry.ToString());
			return;
		}
		UE_LOG(LogDataflowEvaluator, Verbose, TEXT("FContextEvaluator::ScheduleEvaluation : [%s]"), *Entry.ToString());
		PendingEvaluationEntries.Add(Entry.Id, Entry);

		// add upstream nodes
		if (TSharedPtr<const FDataflowNode> Node = Entry.WeakNode.Pin())
		{
			TArray<const FDataflowNode*> InvalidUpstreamNodes;
			FindInvalidUpstreamNodes(*Node, InvalidUpstreamNodes);
			for (const FDataflowNode* UpstreamNode: InvalidUpstreamNodes)
			{
				UE_LOG(LogDataflowEvaluator, Verbose, TEXT("FContextEvaluator::ScheduleEvaluation :  [%s] -- Invalid Upstream Node [%s]"), *Entry.ToString(), *UpstreamNode->GetName().ToString());
			}
			for (const FDataflowNode* UpstreamNode : InvalidUpstreamNodes)
			{
				FEvaluationEntry UpstreamEntry
				{
					.Id = FNodeId{ UpstreamNode->GetGuid() },
					.WeakNode = UpstreamNode->AsWeak(),
					.OnPostEvaluation = {},
				};
				ScheduleEvaluation(UpstreamEntry);
			}
		}
	}

	bool FContextEvaluator::IsScheduledOrRunning(const FNodeId& Id) const
	{
		return (RunningTasks.Contains(Id) || PendingEvaluationEntries.Contains(Id));
	}

	void FContextEvaluator::Cancel()
	{
		PendingEvaluationEntries.Reset();
		CompletedTasks.Reset();
	}

	void FContextEvaluator::FindInvalidUpstreamNodes(const FDataflowNode& Node, TArray<const FDataflowNode*>& OutInvalidUpstreamNodes)
	{
		for (const FDataflowInput* Input : Node.GetInputs())
		{
			if (Input)
			{
				if (const FDataflowOutput* UpstreamOutput = Input->GetConnection())
				{
					UE_LOG(LogDataflowEvaluator, Verbose, TEXT("FContextEvaluator::FindInvalidUpstreamOutputs :  [%s] input[%s] -> output [%s]"),
						*Node.GetName().ToString(),
						*Input->GetName().ToString(),
						*UpstreamOutput->GetName().ToString()
					);

					if (!UpstreamOutput->HasValidData(OwningContext))
					{
						if (const FDataflowNode* UpstreamNode = UpstreamOutput->GetOwningNode())
						{
							OutInvalidUpstreamNodes.AddUnique(UpstreamNode);
						}
					}
				}
			}
		}
	}

	bool FContextEvaluator::ShouldRunOnGameThread(const FDataflowNode& Node)
	{
		for (const FDataflowInput* Input : Node.GetInputs())
		{
			if (Input)
			{
				const FString InputTypeName = Input->GetType().ToString();
				// skeletal mesh and static mesh do support asynchronous loading and do not allow for accessing 
				// their property from elsewhere than the gamethread
				if (InputTypeName.Contains("UStaticMesh") || InputTypeName.Contains("USkeletalMesh"))
				{
					return true;
				}
			}
		}
		return Node.EvaluateOnGameThreadOnly();
	}

	bool FContextEvaluator::TryScheduleTask(const FEvaluationEntry& Entry)
	{
		if (TSharedPtr<const FDataflowNode> Node = Entry.WeakNode.Pin())
		{
			// todo(ccaillaud) : can optimize by findingthe first one
			TArray<const FDataflowNode*> InvalidUpstreamNodes;
			FindInvalidUpstreamNodes(*Node, InvalidUpstreamNodes);
			if (InvalidUpstreamNodes.IsEmpty())
			{
				ScheduleTask(Entry);
				return true;
			}
		}
		return false;
	}

	void FContextEvaluator::GetStats(int32& OutNumPendingTasks, int32& OutNumRunningTasks, int32& OutNumCompletedTasks) const
	{
		// ugly but we need to make sure the stats are up to date 
		const_cast<FContextEvaluator*>(this)->ClearCompletedTasks();

		OutNumPendingTasks = PendingEvaluationEntries.Num();
		OutNumRunningTasks = RunningTasks.Num();
		OutNumCompletedTasks = CompletedTasks.Num();
	}

	void FContextEvaluator::Process()
	{
		int32 NumScheduleTasks = 0;
		for (auto Iter = PendingEvaluationEntries.CreateIterator(); Iter; ++Iter)
		{
			if (TryScheduleTask(Iter->Value))
			{
				NumScheduleTasks++;
				Iter.RemoveCurrent();
			}
		}

		if (NumScheduleTasks == 0)
		{
			UE_LOG(LogDataflowEvaluator, Verbose, TEXT("FContextEvaluator::Process : No Task Scheduled NumPendingTasks=[%d]"), PendingEvaluationEntries.Num());
			for (const TPair<FNodeId, FEvaluationEntry>& Entry : PendingEvaluationEntries)
			{
				UE_LOG(LogDataflowEvaluator, Verbose, TEXT("FContextEvaluator::Process : \t -[%s]"), *Entry.Value.ToString());
			}
		}

		ClearCompletedTasks();
	}

	void FContextEvaluator::ClearCompletedTasks()
	{
		for (auto Iter = RunningTasks.CreateIterator(); Iter; ++Iter)
		{
			const FGraphEventRef& Task = (*Iter).Value;
			const FNodeId TaskId = (*Iter).Key;
			if (Task->IsCompleted())
			{
				CompletedTasks.Add(TaskId);
				Iter.RemoveCurrent();
			}
		}
	}

	void FContextEvaluator::ScheduleTask(const FEvaluationEntry& Entry)
	{
		if (TSharedPtr<const FDataflowNode> Node = Entry.WeakNode.Pin())
		{
			FGraphEventArray ExistingTasks;
			if (FGraphEventRef* ExistingTask = RunningTasks.Find(Entry.Id))
			{ 
				ExistingTasks.Add(*ExistingTask);
			}

			const bool bUseGameThread = ShouldRunOnGameThread(*Node);

			UE_LOG(LogDataflowEvaluator, Verbose, TEXT("FContextEvaluator::ScheduleTask : [%s] GameThread=[%d] previousTasks=[%d]"),
				*Entry.ToString(),
				(int32)bUseGameThread,
				(int32)ExistingTasks.Num()
			);

			FContext* ContextPtr = &OwningContext;
			FGraphEventRef NewTask = FFunctionGraphTask::CreateAndDispatchWhenReady(
				[ContextPtr, Entry]
				{
					if (ContextPtr)
					{
						if (TSharedPtr<const FDataflowNode> Node = Entry.WeakNode.Pin())
						{
							Node->SetAsyncEvaluating(true);
							Node->EvaluateNode(*ContextPtr);
							Node->SetAsyncEvaluating(false);
							UE_LOG(LogDataflowEvaluator, Verbose, TEXT("FContextEvaluator::EndTask : [%s]"), *Entry.ToString());
						}
					}
				},
				TStatId(),
				&ExistingTasks, /* prerequisites - make sure we wait on the previous one if any */
				bUseGameThread ? ENamedThreads::GameThread : ENamedThreads::AnyThread
			);

			auto OnFinishEvaluating = 
				[Evaluator = this, ContextPtr, OnPostEvaluation = Entry.OnPostEvaluation]()
				{
					Evaluator->Process();
					if (OnPostEvaluation.IsSet() && ContextPtr)
					{
						OnPostEvaluation(*ContextPtr);
					}
				};

			// handle post evaluation and run it on the game thread 
			NewTask = FFunctionGraphTask::CreateAndDispatchWhenReady(
				OnFinishEvaluating,
				TStatId(),
				NewTask, /* prerequisites */
				ENamedThreads::GameThread
			);

			RunningTasks.Add(Entry.Id, NewTask);
		}
	}

	FString FContextEvaluator::FEvaluationEntry::ToString() const
	{
		static FName UnknownName("-Unknown-");
		FName NodeName = UnknownName;
		if (TSharedPtr<const FDataflowNode> Node = WeakNode.Pin())
		{
			NodeName = Node->GetName();
		}
		return NodeName.ToString();
	}

	////////////////////////////////////////////////////////////////////////////////////////////////

	float FThreadSafeProgressTracker::GetProgress() const
	{
		FScopeLock Lock(&ProgressLock);
		return Progress;
	}

	FText FThreadSafeProgressTracker::GetProgressMessage() const
	{
		FScopeLock Lock(&ProgressLock);
		return FText::Format(LOCTEXT("DirectEvaluator_ProgressMsg_Format", "Evaluating {0}"), FText::FromName(NodeName));
	}

	void FThreadSafeProgressTracker::SetProgress(float InCurrent, float InTotal, FName InNodeName)
	{
		FScopeLock Lock(&ProgressLock);
		Progress = (InTotal > 0)
			? FMath::Clamp(InCurrent / InTotal, 0.0f, 1.0f)
			: 0.0f;
		NodeName = InNodeName;
	}

	void FThreadSafeProgressTracker::SetProgress(float InProgress, FName InNodeName)
	{
		FScopeLock Lock(&ProgressLock);
		Progress = InProgress;
		NodeName = InNodeName;
	}

	////////////////////////////////////////////////////////////////////////////////////////////////

	FDataflowDirectEvaluator::FDataflowDirectEvaluator(FContext& InOwningContext)
		: OwningContext(InOwningContext)
	{
	}

	void FDataflowDirectEvaluator::Start(TSharedRef<const FGraph> InDataflowGraph, TSharedRef<const FCompiledGraph> InCompiledGraph, const FGuid& InNodeId, FOnPostEvaluationFunction OnPostEvaluation)
	{
		bIsCanceled = false;
		bIsRunning = true;

		int32 LastNodeIndex = INDEX_NONE;
		FGuid NodeId;
		do
		{
			NodeId = InCompiledGraph->GetNextNodeId(LastNodeIndex++);
			if (NodeId.IsValid())
			{
				if (TSharedPtr<const FDataflowNode> Node = InDataflowGraph->FindBaseNode(NodeId))
				{
					ProgressTracker.SetProgress((float)LastNodeIndex, (float)InCompiledGraph->GetNumNodes(), Node->GetName());

					if (ensure(!Node->EvaluateOnGameThreadOnly()))
					{
						Node->EvaluateNode(OwningContext);
					}
				}
			}
		} while (NodeId.IsValid() && !bIsCanceled);

		bIsRunning = false;

		// No more nodes to process
		if (!bIsCanceled && OnPostEvaluation.IsSet())
		{
			OnPostEvaluation(OwningContext);
		}
	}

	void FDataflowDirectEvaluator::Cancel()
	{
		bIsCanceled = true;
	}

	bool FDataflowDirectEvaluator::IsRunning() const
	{
		return bIsRunning;
	}

	float FDataflowDirectEvaluator::GetProgress() const
	{
		return ProgressTracker.GetProgress();
	}

	FText FDataflowDirectEvaluator::GetProgressMessage() const
	{
		return ProgressTracker.GetProgressMessage();
	}

	////////////////////////////////////////////////////////////////////////////////////////////////

	FDataflowTickEvaluator::FDataflowTickEvaluator(FContext& InOwningContext)
		: OwningContext(InOwningContext)
	{
	}

	FDataflowTickEvaluator::~FDataflowTickEvaluator()
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickDelegateHandle);
		TickDelegateHandle.Reset();
	}

	void FDataflowTickEvaluator::Reset()
	{
		check(IsInGameThread());

		CompiledGraph.Reset();
		DataflowGraph.Reset();
		LastNodeIndex = INDEX_NONE;
		NodeId = FGuid();
		PostEvaluationFunction.Reset();
		bIsRunning = false;

		FTSTicker::GetCoreTicker().RemoveTicker(TickDelegateHandle);
		TickDelegateHandle.Reset();
	}

	void FDataflowTickEvaluator::Start(TSharedRef<const FGraph> InDataflowGraph, TSharedRef<const FCompiledGraph> InCompiledGraph, const FGuid& InNodeId, FOnPostEvaluationFunction OnPostEvaluation)
	{
		Reset();

		DataflowGraph = InDataflowGraph;
		CompiledGraph = InCompiledGraph;
		NodeId = InNodeId;
		PostEvaluationFunction = OnPostEvaluation;
		LastNodeIndex = INDEX_NONE;

		TickDelegateHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FDataflowTickEvaluator::Tick));

		bIsCanceled = false;
		bIsRunning = true;
	}

	void FDataflowTickEvaluator::Cancel()
	{
		bIsCanceled = true;
	}

	bool FDataflowTickEvaluator::IsRunning() const
	{
		return bIsRunning;
	}

	float FDataflowTickEvaluator::GetProgress() const
	{
		return ProgressTracker.GetProgress();
	}

	FText FDataflowTickEvaluator::GetProgressMessage() const
	{
		return ProgressTracker.GetProgressMessage();
	}

	void FDataflowTickEvaluator::OnEvaluationCompleted()
	{
		// Save the function because reset reset it 
		// and we need to call reset first before calling the call to the post evaluation function 
		FOnPostEvaluationFunction FunctionToCall = PostEvaluationFunction;
		Reset();
		if (FunctionToCall.IsSet())
		{
			FunctionToCall(OwningContext);
		}		
	}

	void FDataflowTickEvaluator::OnEvaluationCanceled()
	{
		Reset();
	}

	bool FDataflowTickEvaluator::Tick(float DeltaTime)
	{
		constexpr double TickTimeBudget = 5.0;

		UE_LOG(LogDataflowEvaluator, Verbose, TEXT("FDataflowTickEvaluator::Tick -- START"));

		const double StartTimeMs = FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64());
		double CurrentTimeMs = StartTimeMs;

		while (!bIsCanceled && CompiledGraph && DataflowGraph)
		{
			const FGuid NextNodeId = CompiledGraph->GetNextNodeId(LastNodeIndex);
			if (!NextNodeId.IsValid())
			{
				OnEvaluationCompleted();
				break;
			}

			if (TSharedPtr<const FDataflowNode> Node = DataflowGraph->FindBaseNode(NextNodeId))
			{
				ProgressTracker.SetProgress((float)LastNodeIndex, (float)CompiledGraph->GetNumNodes(), Node->GetName());

				const double StartEvalTimeMs = FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64());

				Node->EvaluateNode(OwningContext);

				const double EndEvalTimeMs = FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64());

				UE_LOG(LogDataflowEvaluator, Verbose, TEXT("FDataflowTickEvaluator::Tick --     Node [%s] : [%.3f ms]"), *Node->GetName().ToString(), (float)(EndEvalTimeMs - StartEvalTimeMs));
			}
			LastNodeIndex++;

			// timeout check
			CurrentTimeMs = FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64());
			if ((CurrentTimeMs - StartTimeMs) > TickTimeBudget)
			{
				break;
			}
		}

		UE_LOG(LogDataflowEvaluator, Verbose, TEXT("FDataflowTickEvaluator::Tick -- END : [%.3f ms]"), (float)(CurrentTimeMs - StartTimeMs));

		if (bIsCanceled)
		{
			OnEvaluationCanceled();
			return false;
		}

		return true;
	}

	////////////////////////////////////////////////////////////////////////////////////////////////

	FDataflowTaskGraphEvaluator::FDataflowTaskGraphEvaluator(FContext& InOwningContext)
		: OwningContext(InOwningContext)
		, CancellationToken(MakeShared<UE::Tasks::FCancellationToken>())
	{
	}

	void FDataflowTaskGraphEvaluator::Start(TSharedRef<const FGraph> InDataflowGraph, TSharedRef<const FCompiledGraph> InCompiledGraph, const FGuid& InNodeId, FOnPostEvaluationFunction OnPostEvaluation)
	{
		check(!IsInGameThread());

		// build the taskgraph from the compiled graph
		const int32 NumTasks = InCompiledGraph->GetNumTasks();

		CancellationToken = MakeShared<UE::Tasks::FCancellationToken>();
		TArray<UE::Tasks::FTask> AllTasks;
		AllTasks.SetNum(NumTasks);

		TArray<FGuid> NodeIds;
		TArray<int32> ParentTaskIds;
		TArray<TWeakPtr<const FDataflowNode>> NodeWeakPtrs;
		TArray<UE::Tasks::FTask> PreRequisites;

		for (int32 TaskIndex = 0; TaskIndex < NumTasks; ++TaskIndex)
		{
			InCompiledGraph->GetTasksNodesAndDependencies(TaskIndex, NodeIds, ParentTaskIds);

			NodeWeakPtrs.Reset();
			for (const FGuid& NodeId : NodeIds)
			{
				if (TSharedPtr<const FDataflowNode> Node = InDataflowGraph->FindBaseNode(NodeId))
				{
					NodeWeakPtrs.Add(Node);
				}
			}

			PreRequisites.Reset();
			for (const int32& ParentTaskId : ParentTaskIds)
			{
				if (AllTasks.IsValidIndex(ParentTaskId) && AllTasks[ParentTaskId].IsValid())
				{
					PreRequisites.Add(AllTasks[ParentTaskId]);
				}
			}
			// TODO : maybe we shaould have the context as a shared Ptr
			auto TaskBody = [NodeWeakPtrs = MoveTemp(NodeWeakPtrs), CancellationToken = CancellationToken, &OwningContext = OwningContext]()
				{
					if (!CancellationToken->IsCanceled())
					{
						for (TWeakPtr<const FDataflowNode> NodeWeakPtr : NodeWeakPtrs)
						{
							if (TSharedPtr<const FDataflowNode> NodePtr = NodeWeakPtr.Pin())
							{
								NodePtr->EvaluateNode(OwningContext);
							}
							if (CancellationToken->IsCanceled())
							{
								break;
							}
						}
					}
				};
			AllTasks[TaskIndex] = UE::Tasks::Launch(TEXT("DataflowEvaluationTask"), MoveTemp(TaskBody), PreRequisites);
		}

		auto CompletionTaskBody = [OnPostEvaluation, &OwningContext = OwningContext]()
			{
				if (OnPostEvaluation.IsSet())
				{
					OnPostEvaluation(OwningContext);
				}
			};
		CompletionTask = UE::Tasks::Launch(TEXT("DataflowCompletionTask"), MoveTemp(CompletionTaskBody), AllTasks);
	}

	void FDataflowTaskGraphEvaluator::Cancel()
	{
		CancellationToken->Cancel();
	}

	bool FDataflowTaskGraphEvaluator::IsRunning() const
	{
		return !CompletionTask.IsCompleted();
	}

	float FDataflowTaskGraphEvaluator::GetProgress() const
	{
		return ProgressTracker.GetProgress();
	}

	FText FDataflowTaskGraphEvaluator::GetProgressMessage() const
	{
		return ProgressTracker.GetProgressMessage();
	}
};

#undef LOCTEXT_NAMESPACE
