// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieRenderPipelineToolset.h"

#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphNode.h"
#include "Graph/MovieGraphPin.h"
#include "Kismet/KismetSystemLibrary.h"

FString UMovieRenderPipelineToolset::GetGraphTopology(const FString& InConfigPath)
{
	UMovieGraphConfig* Config = LoadObject<UMovieGraphConfig>(nullptr, *InConfigPath);
	if (!Config)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Could not load MovieGraphConfig at '%s'."), *InConfigPath));
		return FString();
	}

	TSet<const UMovieGraphNode*> NodesConnectedToOutput;
	TArray<const UMovieGraphNode*> NodesToVisit;
	if (const UMovieGraphNode* OutputNode = Config->GetOutputNode())
	{
		NodesToVisit.Add(OutputNode);
	}

	while (!NodesToVisit.IsEmpty())
	{
		const UMovieGraphNode* Node = NodesToVisit.Pop();
		if (!Node || NodesConnectedToOutput.Contains(Node))
		{
			continue;
		}

		NodesConnectedToOutput.Add(Node);
		for (const UMovieGraphPin* InputPin : Node->GetInputPins())
		{
			if (!InputPin)
			{
				continue;
			}

			for (const UMovieGraphNode* ConnectedNode : InputPin->GetConnectedNodes())
			{
				if (ConnectedNode)
				{
					NodesToVisit.Add(ConnectedNode);
				}
			}
		}
	}

	const auto FormatPinLabel = [](const UMovieGraphPin* Pin)
	{
		return Pin->Properties.Label.IsNone()
			? FString(TEXT("(default)"))
			: Pin->Properties.Label.ToString();
	};

	const auto FormatPin = [&FormatPinLabel](const UMovieGraphPin* Pin, const bool bIsInput)
	{
		const FString Label = FormatPinLabel(Pin);
		TArray<FString> Connections;
		for (const UMovieGraphPin* ConnectedPin : Pin->GetAllConnectedPins())
		{
			if (!ConnectedPin || !ConnectedPin->Node)
			{
				continue;
			}

			const UMovieGraphNode* ConnectedNode = ConnectedPin->Node.Get();
			Connections.Add(FString::Printf(
				TEXT("[%s] {%s}.%s"),
				*ConnectedNode->GetNodeTitle().ToString(),
				*ConnectedNode->GetName(),
				*FormatPinLabel(ConnectedPin)));
		}

		return FString::Printf(
			TEXT("    %s %s %s"),
			*Label,
			bIsInput ? TEXT("<-") : TEXT("->"),
			Connections.IsEmpty() ? TEXT("unconnected") : *FString::Join(Connections, TEXT(", ")));
	};

	TArray<UMovieGraphNode*> AllNodes;
	if (UMovieGraphNode* InputNode = Config->GetInputNode())
	{
		AllNodes.AddUnique(InputNode);
	}

	for (const TObjectPtr<UMovieGraphNode>& Node : Config->GetNodes())
	{
		if (Node)
		{
			AllNodes.AddUnique(Node.Get());
		}
	}

	if (UMovieGraphNode* OutputNode = Config->GetOutputNode())
	{
		AllNodes.AddUnique(OutputNode);
	}

	TArray<FString> BranchNames;
	for (const FName& BranchName : Config->GetBranchNames())
	{
		BranchNames.Add(BranchName.ToString());
	}

	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("Graph: %s"), *Config->GetPathName()));
	Lines.Add(FString::Printf(TEXT("Branches: %s"), *FString::Join(BranchNames, TEXT(", "))));
	Lines.Add(TEXT(""));

	for (const UMovieGraphNode* Node : AllNodes)
	{
		Lines.Add(FString::Printf(
			TEXT("[%s] {%s} (%s)%s"),
			*Node->GetNodeTitle().ToString(),
			*Node->GetName(),
			*Node->GetClass()->GetPathName(),
			NodesConnectedToOutput.Contains(Node) ? TEXT("") : TEXT(" [DISCONNECTED FROM OUTPUT]")));

		const TArray<UMovieGraphPin*>& InputPins = Node->GetInputPins();
		if (!InputPins.IsEmpty())
		{
			Lines.Add(TEXT("  Inputs:"));
			for (const UMovieGraphPin* Pin : InputPins)
			{
				if (Pin)
				{
					Lines.Add(FormatPin(Pin, /*bIsInput=*/ true));
				}
			}
		}

		const TArray<UMovieGraphPin*>& OutputPins = Node->GetOutputPins();
		if (!OutputPins.IsEmpty())
		{
			Lines.Add(TEXT("  Outputs:"));
			for (const UMovieGraphPin* Pin : OutputPins)
			{
				if (Pin)
				{
					Lines.Add(FormatPin(Pin, /*bIsInput=*/ false));
				}
			}
		}

		Lines.Add(TEXT(""));
	}

	return FString::Join(Lines, TEXT("\n"));
}
