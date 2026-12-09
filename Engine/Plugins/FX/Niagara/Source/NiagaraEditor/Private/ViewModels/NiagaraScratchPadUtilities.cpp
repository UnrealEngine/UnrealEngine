// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraScratchPadUtilities.h"
#include "NiagaraSystem.h"
#include "NiagaraEmitter.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraEditorUtilities.h"

void FNiagaraScratchPadUtilities::FixFunctionInputsFromFunctionScriptRename(UNiagaraNodeFunctionCall& FunctionCallNode, FName NewScriptName)
{
	FString OldFunctionName = FunctionCallNode.GetFunctionName();
	if (OldFunctionName == NewScriptName.ToString())
	{
		return;
	}

	FunctionCallNode.Modify();
	FunctionCallNode.SuggestName(FString());
	const FString NewFunctionName = FunctionCallNode.GetFunctionName();
	UNiagaraSystem* System = FunctionCallNode.GetTypedOuter<UNiagaraSystem>();
	FVersionedNiagaraEmitter Emitter = FunctionCallNode.GetNiagaraGraph()->GetOwningEmitter();
	FNiagaraStackGraphUtilities::RenameReferencingParameters(System, Emitter, FunctionCallNode, OldFunctionName, NewFunctionName);
}

void FNiagaraScratchPadUtilities::FixExternalScratchPadScriptsForEmitter(UNiagaraSystem& SourceSystem, const FVersionedNiagaraEmitter& TargetEmitter)
{
	if ( TargetEmitter.Emitter == nullptr )
	{
		return;
	}

	UNiagaraSystem* TargetSystem = TargetEmitter.Emitter->GetTypedOuter<UNiagaraSystem>();
	FVersionedNiagaraEmitterData* EmitterData = TargetEmitter.GetEmitterData();
	if (EmitterData && TargetSystem != &SourceSystem)
	{
		UNiagaraScriptSource* EmitterScriptSource = Cast<UNiagaraScriptSource>(EmitterData->GraphSource);
		if (ensureMsgf(EmitterScriptSource != nullptr, TEXT("Emitter script source was null. Target Emitter: %s"), *TargetEmitter.Emitter->GetPathName()))
		{
			// Find function call nodes which reference external scratch pad scripts.
			TArray<UNiagaraNodeFunctionCall*> AllFunctionCallNodes;
			EmitterScriptSource->NodeGraph->GetNodesOfClass<UNiagaraNodeFunctionCall>(AllFunctionCallNodes);

			auto IsExternalScratchPadCall =
				[&SourceSystem](const UNiagaraNodeFunctionCall& FunctionCallNode)
				{
					return FunctionCallNode.IsA<UNiagaraNodeAssignment>() == false &&
						FunctionCallNode.FunctionScript != nullptr &&
						FunctionCallNode.FunctionScript->IsAsset() == false &&
						FunctionCallNode.FunctionScript->GetTypedOuter<UNiagaraSystem>() == &SourceSystem;
				};
			TArray<UNiagaraNodeFunctionCall*> ExternalScratchFunctionCallNodes = AllFunctionCallNodes.FilterByPredicate([&IsExternalScratchPadCall](const UNiagaraNodeFunctionCall* FunctionCallNode) { return IsExternalScratchPadCall(*FunctionCallNode); });

			// Determine the destination for the copies of the external scratch pad scripts.
			UObject* TargetScratchPadScriptOuter = nullptr;
			using ScriptArrayType = decltype(EmitterData->ScratchPads->Scripts);
			ScriptArrayType* TargetScratchPadScriptArray = nullptr;
			if (TargetSystem != nullptr)
			{
				TargetScratchPadScriptOuter = TargetSystem;
				TargetScratchPadScriptArray = &TargetSystem->ScratchPadScripts;
			}
			else
			{
				// The container is the outer of its scripts, so a unique name is checked against them.
				TargetScratchPadScriptOuter = EmitterData->ScratchPads;
				TargetScratchPadScriptArray = EmitterData->ScratchPads ? &EmitterData->ScratchPads->Scripts : nullptr;
			}

			// Fix up the external scratch scripts.
			if (ensureMsgf(TargetScratchPadScriptOuter != nullptr && TargetScratchPadScriptArray != nullptr,
				TEXT("Failed to find target outer and array for fixing up  external scratch pad scripts.  Target Emitter: %s"), *TargetEmitter.Emitter->GetPathName()))
			{
				// Collate the function call nodes by the scratch script they call.
				TMap<UNiagaraScript*, TArray<UNiagaraNodeFunctionCall*>> ExternalScratchPadScriptToFunctionCallNodes;
				for (UNiagaraNodeFunctionCall* ExternalScratchFunctionCallNode : ExternalScratchFunctionCallNodes)
				{
					TArray<UNiagaraNodeFunctionCall*>& FunctionCallNodesForScript = ExternalScratchPadScriptToFunctionCallNodes.FindOrAdd(ExternalScratchFunctionCallNode->FunctionScript);
					FunctionCallNodesForScript.Add(ExternalScratchFunctionCallNode);
				}

				auto CopyScratchPadScript =
					[TargetScratchPadScriptOuter, TargetScratchPadScriptArray](UNiagaraScript& ExternalScratchPadScript)
					{
						FName UniqueTargetName = FNiagaraEditorUtilities::GetUniqueObjectName(TargetScratchPadScriptOuter, UObject::StaticClass(), ExternalScratchPadScript.GetName());
						UNiagaraScript* TargetScratchPadScriptCopy = CastChecked<UNiagaraScript>(StaticDuplicateObject(&ExternalScratchPadScript, TargetScratchPadScriptOuter, UniqueTargetName));
						TargetScratchPadScriptArray->Add(TargetScratchPadScriptCopy);
						return TargetScratchPadScriptCopy;
					};

				// Copy the scripts, rename them, and fix up the function calls.
				TMap<UNiagaraScript*, UNiagaraScript*> ExternalScratchPadScriptToCopy;
				TArray<UNiagaraScript*> ScratchPadScriptsToFix;
				if (EmitterData->ScratchPads)
				{
					ScratchPadScriptsToFix.Append(EmitterData->ScratchPads->Scripts.FilterByPredicate([](const UNiagaraScript* Script) { return Script != nullptr; }));
				}
				for (TPair<UNiagaraScript*, TArray<UNiagaraNodeFunctionCall*>> ExternalScratchPadScriptFunctionCallNodesPair : ExternalScratchPadScriptToFunctionCallNodes)
				{
					UNiagaraScript* TargetScratchPadScriptCopy = CopyScratchPadScript(*ExternalScratchPadScriptFunctionCallNodesPair.Key);
					ExternalScratchPadScriptToCopy.Add(ExternalScratchPadScriptFunctionCallNodesPair.Key, TargetScratchPadScriptCopy);
					ScratchPadScriptsToFix.Add(TargetScratchPadScriptCopy);

					for (UNiagaraNodeFunctionCall* FunctionCallNode : ExternalScratchPadScriptFunctionCallNodesPair.Value)
					{
						FunctionCallNode->FunctionScript = TargetScratchPadScriptCopy;
						FixFunctionInputsFromFunctionScriptRename(*FunctionCallNode, TargetScratchPadScriptCopy->GetFName());
						FunctionCallNode->MarkNodeRequiresSynchronization(TEXT("Fix externally referenced scratch pad scripts."), true);
					}
				}

				// A scratch pad can call another of the source system's, so the copies and the emitter's own scratch pads call copies too, one per source script.
				while (ScratchPadScriptsToFix.Num() > 0)
				{
					UNiagaraScript* ScratchPadScript = ScratchPadScriptsToFix.Pop();
					TArray<UNiagaraScriptSource*, TInlineAllocator<1>> ScratchPadSources = { Cast<UNiagaraScriptSource>(ScratchPadScript->GetLatestSource()) };
					for (const FNiagaraAssetVersion& Version : ScratchPadScript->GetAllAvailableVersions())
					{
						ScratchPadSources.AddUnique(Cast<UNiagaraScriptSource>(ScratchPadScript->GetSource(Version.VersionGuid)));
					}
					for (UNiagaraScriptSource* ScratchPadSource : ScratchPadSources)
					{
						TArray<UNiagaraNodeFunctionCall*> ScratchPadFunctionCallNodes;
						if (ScratchPadSource && ScratchPadSource->NodeGraph)
						{
							ScratchPadSource->NodeGraph->GetNodesOfClass<UNiagaraNodeFunctionCall>(ScratchPadFunctionCallNodes);
						}
						for (UNiagaraNodeFunctionCall* FunctionCallNode : ScratchPadFunctionCallNodes)
						{
							if (!IsExternalScratchPadCall(*FunctionCallNode))
							{
								continue;
							}
							UNiagaraScript*& TargetScratchPadScriptCopy = ExternalScratchPadScriptToCopy.FindOrAdd(FunctionCallNode->FunctionScript);
							if (TargetScratchPadScriptCopy == nullptr)
							{
								TargetScratchPadScriptCopy = CopyScratchPadScript(*FunctionCallNode->FunctionScript);
								ScratchPadScriptsToFix.Add(TargetScratchPadScriptCopy);
							}
							FunctionCallNode->Modify();
							FunctionCallNode->FunctionScript = TargetScratchPadScriptCopy;
							FunctionCallNode->MarkNodeRequiresSynchronization(TEXT("Fix externally referenced scratch pad scripts."), true);
						}
					}
				}
			}
		}
	}
}
