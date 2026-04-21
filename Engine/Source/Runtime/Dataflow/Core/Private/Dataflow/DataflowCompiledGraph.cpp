// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowCompiledGraph.h"

namespace UE::Dataflow
{
	FCompiledGraph::FCompiledGraph(TSharedRef<const FGraph> InSourceGraph)
		: SourceGraph(InSourceGraph)
	{}

	TSharedRef<const FGraph> FCompiledGraph::GetSourceGraph() const
	{
		return SourceGraph;
	}

	int32 FCompiledGraph::StartTask()
	{
		return Tasks.Emplace(FTask{ .CommandIndex = Commands.Num() });
	}

	void FCompiledGraph::AddNode(FGuid NodeId)
	{
		if (ensure(Tasks.Num() > 0))
		{
			const FNode* ExistingNode = Nodes.FindByPredicate([&NodeId](const FNode& Node) { return Node.NodeId == NodeId; });
			ensure(ExistingNode == nullptr);
			const int32 CurrentTaskIndex = Tasks.Num() - 1;
			Tasks[CurrentTaskIndex].NumCommands++;
			const int32 NodeIndex = Nodes.Emplace(FNode{ .NodeId = NodeId, .TaskIndex = CurrentTaskIndex });
			Commands.Emplace(FCommand{ .Type = ECommandType::AddNode, .Parameter = NodeIndex });
		}
	}
	void FCompiledGraph::AddDependency(int32 TaskId)
	{
		if (ensure(Tasks.Num() > 0) && ensure(Tasks.IsValidIndex(TaskId)))
		{
			const int32 CurrentTaskIndex = Tasks.Num() - 1;
			Tasks[CurrentTaskIndex].NumCommands++;
			Commands.Emplace(FCommand{ .Type = ECommandType::AddDependency, .Parameter = TaskId });
		}
	}

	void FCompiledGraph::EndTask()
	{
		const int32 CurrentTaskIndex = Tasks.Num() - 1;
		if (ensure(Tasks.IsValidIndex(CurrentTaskIndex)))
		{
			Tasks[CurrentTaskIndex].NumCommands++;
			Commands.Emplace(FCommand{ .Type = ECommandType::AddDependency, .Parameter = CurrentTaskIndex });
		}
	}

	int32 FCompiledGraph::GetNumNodes() const
	{
		return Nodes.Num();
	}

	FGuid FCompiledGraph::GetNextNodeId(int32 NodeIndex) const
	{
		if (NodeIndex >= INDEX_NONE)
		{
			const int32 NextNodeIndex = NodeIndex + 1;
			if (Nodes.IsValidIndex(NextNodeIndex))
			{
				return Nodes[NextNodeIndex].NodeId;
			}
		}
		return FGuid();
	}

	int32 FCompiledGraph::GetNumTasks() const
	{
		return Tasks.Num();
	}

	void FCompiledGraph::GetTasksNodesAndDependencies(int32 TaskId, TArray<FGuid>& OutNodeIds, TArray<int32>& OutParentTaskIds) const
	{
		OutNodeIds.Reset();
		OutParentTaskIds.Reset();
		if (Tasks.IsValidIndex(TaskId))
		{
			for (int32 Offset = 0; Offset < Tasks[TaskId].NumCommands; ++Offset)
			{
				const int32 CommandIndex = Tasks[TaskId].CommandIndex + Offset;
				if (Commands.IsValidIndex(CommandIndex))
				{
					if (Commands[CommandIndex].Type == ECommandType::AddNode)
					{
						const int32 NodeIndex = Commands[CommandIndex].Parameter;
						if (Nodes.IsValidIndex(NodeIndex))
						{
							OutNodeIds.Add(Nodes[NodeIndex].NodeId);
						}
					}
					if (Commands[CommandIndex].Type == ECommandType::AddDependency)
					{
						OutParentTaskIds.Add(Commands[CommandIndex].Parameter);
					}
				}
			}
		}
	}
}
