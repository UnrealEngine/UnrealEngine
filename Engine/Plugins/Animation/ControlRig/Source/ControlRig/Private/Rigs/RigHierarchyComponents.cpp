// Copyright Epic Games, Inc. All Rights Reserved.

#include "Rigs/RigHierarchyComponents.h"
#include "Rigs/RigHierarchyElements.h"
#include "UObject/UObjectIterator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigHierarchyComponents)

////////////////////////////////////////////////////////////////////////////////
// FRigBaseComponent
////////////////////////////////////////////////////////////////////////////////

FRigBaseComponent::~FRigBaseComponent()
{
}

TArray<UScriptStruct*> FRigBaseComponent::GetAllComponentScriptStructs(bool bSorted)
{
	TArray<UScriptStruct*> RigComponentStructs;
	for (TObjectIterator<UScriptStruct> ScriptStructIt; ScriptStructIt; ++ScriptStructIt)
	{
		UScriptStruct* ScriptStruct = *ScriptStructIt;
		if(ScriptStruct != StaticStruct() && ScriptStruct->IsChildOf(StaticStruct()))
		{
			if(ScriptStruct->GetStructCPPName().Contains(TEXT("Base")))
			{
				continue;
			}
			RigComponentStructs.Add(ScriptStruct);
		}
	}
	if(bSorted)
	{
		Algo::Sort(RigComponentStructs, [](const UScriptStruct* A, const UScriptStruct* B) -> bool
		{
			return A->GetFName().LexicalLess(B->GetFName());
		});
	}
	return RigComponentStructs;
}

bool FRigBaseComponent::Serialize(FArchive& Ar)
{
	if(Ar.IsLoading())
	{
		Load(Ar);
	}
	else if(Ar.IsSaving())
	{
		Save(Ar);
	}
	return true;
}

void FRigBaseComponent::Save(FArchive& Ar)
{
	Ar << Key;
}

void FRigBaseComponent::Load(FArchive& Ar)
{
	Ar << Key;
	CachedNameString.Reset();
}

FString FRigBaseComponent::GetContentAsText() const
{
	FString Content;
	if(const UScriptStruct* ScriptStruct = GetScriptStruct())
	{
		ScriptStruct->ExportText(Content, this, nullptr, nullptr, PPF_ExternalEditor, nullptr);
	}
	return Content;
}
