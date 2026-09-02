// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/UAFAnimTree_EditorData.h"

#include "AnimNextAssetWorkspaceAssetUserData.h"
#include "AnimNode/UAFAnimTreeEdGraph.h"
#include "AnimNode/UAFAnimTreeEdGraphSchema.h"
#include "AnimNode/UAFAnimTreeGraphUtils.h"
#include "AnimNode/UAFAnimTreeWorkspaceAssetUserData.h"
#include "Interfaces/Interface_AssetUserData.h"
#include "Kismet2/CompilerResultsLog.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAFCompilationScope.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFAnimTree_EditorData)

#define LOCTEXT_NAMESPACE "UAFAnimTree_EditorData"

DEFINE_LOG_CATEGORY_STATIC(LogUAFAnimTreeGraph, Log, All);

UUAFAnimTree_EditorData::UUAFAnimTree_EditorData()
{
}

void UUAFAnimTree_EditorData::CreateNewGraph()
{
	Graph = NewObject<UUAFAnimTreeEdGraph>(this, TEXT("AnimTreeGraph"), RF_Transactional);
	Graph->Schema = UUAFAnimTreeEdGraphSchema::StaticClass();
	Graph->GetSchema()->CreateDefaultNodesForGraph(*Graph);
}
	

UUAFAnimTreeEdGraph* UUAFAnimTree_EditorData::GetOrCreateGraph()
{
	// if we don't have a graph, it's an old asset that needs one created from the Desc
	if (Graph == nullptr)
	{
		CreateNewGraph();

		const UE::UAF::UUAFAnimTree* Asset = GetTypedOuter<UE::UAF::UUAFAnimTree>();
		if (Asset != nullptr && Asset->NodeDesc.IsValid())
		{
			UE::UAF::UncookedOnly::AnimTreeGraph::InitializeGraphFromNodeDesc(*Graph, *Asset);
		}
	}

	return Graph;
}

void UUAFAnimTree_EditorData::NotifyAnimTreeGraphModified()
{
	RequestAutoVMRecompilation();
}

void UUAFAnimTree_EditorData::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
	Super::PreSave(ObjectSaveContext);

	// A cook must ship whatever was already baked; a procedural save must not change the asset's contents.
	if (ObjectSaveContext.IsCooking() || ObjectSaveContext.IsProceduralSave())
	{
		return;
	}

	// Saving without compiling would otherwise leave the runtime reading a NodeDesc that no longer matches the graph.
	// This log is local so the bake does not leave stray messages in the compiler results tab.
	FCompilerResultsLog Log;
	Log.SetSilentMode(true);
	BakeGraphToNodeDesc(Log);

	if (Log.NumErrors > 0)
	{
		UE_LOGF(LogUAFAnimTreeGraph, Warning,
			"Anim tree graph for '%ls' has %d error(s); the saved tree is incomplete. Compile the asset to see them.",
			*GetOutermost()->GetName(), Log.NumErrors);
	}
}

void UUAFAnimTree_EditorData::OnPreCompileAsset(FRigVMCompileSettings& InSettings)
{
	Super::OnPreCompileAsset(InSettings);

	const UE::UAF::UUAFAnimTree* Asset = GetTypedOuter<UE::UAF::UUAFAnimTree>();
	if (Asset == nullptr)
	{
		return;
	}

	BakeGraphToNodeDesc(UE::UAF::UncookedOnly::FCompilationScope::GetLogForObject(Asset));
}

TSubclassOf<UAssetUserData> UUAFAnimTree_EditorData::GetAssetUserDataClass() const
{
	return UUAFAnimTreeWorkspaceAssetUserData::StaticClass();
}

void UUAFAnimTree_EditorData::InitializeAssetUserData()
{
	// remove any old UAnimNextAssetWorkspaceAssetUserData for old assets
	if (IInterface_AssetUserData* OuterUserData = Cast<IInterface_AssetUserData>(GetOuter()))
	{
		if (!OuterUserData->HasAssetUserDataOfClass(GetAssetUserDataClass()))
		{
			OuterUserData->RemoveUserDataOfClass(UAnimNextAssetWorkspaceAssetUserData::StaticClass());
		}
	}

	Super::InitializeAssetUserData();
}

void UUAFAnimTree_EditorData::BakeGraphToNodeDesc(FCompilerResultsLog& Log)
{
	// An asset predating the graph editor has no graph until it is migrated
	if (Graph)
	{
		if (Graph->bModifiedSinceCompile)
		{
			UE::UAF::UUAFAnimTree* Asset = GetTypedOuter<UE::UAF::UUAFAnimTree>();
			if (ensure(Asset))
			{
				const int32 WarningsBefore = Log.NumWarnings;
				const bool bCompiled = UE::UAF::UncookedOnly::AnimTreeGraph::CompileGraphToNodeDesc(*Graph, *Asset, Log);

				bErrorsDuringCompilation |= !bCompiled;
				bWarningsDuringCompilation |= Log.NumWarnings > WarningsBefore;
	
				Asset->IncrementCompileCounter();
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
