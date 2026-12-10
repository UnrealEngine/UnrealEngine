// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialUMSLToolset.h"

#include "Editor.h"
#include "Editor/Transactor.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MaterialEditingLibrary.h"
#include "Materials/MaterialExpressionGraphData.h"
#include "MaterialUMSLEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunction.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialUMSLToolset)

namespace UE::MaterialUMSLToolset::Private
{

// Makes the FName of a name an agent gave, raising a script error if it is too long: FName would assert.
static bool TryMakeName(const FString& String, FName& OutName)
{
	if (String.Len() >= NAME_SIZE)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Name '%s...' is longer than %d characters."), *String.Left(32), NAME_SIZE - 1));
		return false;
	}
	OutName = FName(*String);
	return true;
}

// The last transaction of the undo buffer, null if none.
static const FTransaction* GetLastTransaction()
{
	const UTransactor* Transactor = GEditor ? GEditor->Trans.Get() : nullptr;
	const int32 NumTransactions = Transactor ? Transactor->GetQueueLength() : 0;
	return NumTransactions > 0 ? Transactor->GetTransaction(NumTransactions - 1) : nullptr;
}

} // namespace UE::MaterialUMSLToolset::Private

FString UMaterialUMSLToolset::GetUMSLCode(UMaterialExpressionUMSL* Expression)
{
	return UMaterialUMSLEditingLibrary::GetCode(Expression);
}

void UMaterialUMSLToolset::SetUMSLCode(UMaterialExpressionUMSL* Expression, const FString& Code)
{
	FinishUMSLEdit(Expression, [&]() { return UE::MaterialUMSLEditing::SetCode(Expression, Code); });
}

int32 UMaterialUMSLToolset::AddUMSLInput(UMaterialExpressionUMSL* Expression, const FString& Name, EMaterialExpressionUMSLType Type)
{
	int32 Index = INDEX_NONE;
	FName InputName;
	if (UE::MaterialUMSLToolset::Private::TryMakeName(Name, InputName))
	{
		FinishUMSLEdit(Expression, [&]() { return UE::MaterialUMSLEditing::AddInput(Expression, InputName, Type, &Index); });
	}
	return Index;
}

void UMaterialUMSLToolset::SetUMSLInput(UMaterialExpressionUMSL* Expression, int32 Index, const FString& Name, EMaterialExpressionUMSLType Type)
{
	FName InputName;
	if (UE::MaterialUMSLToolset::Private::TryMakeName(Name, InputName))
	{
		FinishUMSLEdit(Expression, [&]() { return UE::MaterialUMSLEditing::SetInput(Expression, Index, InputName, Type); });
	}
}

void UMaterialUMSLToolset::RemoveUMSLInput(UMaterialExpressionUMSL* Expression, int32 Index)
{
	FinishUMSLEdit(Expression, [&]() { return UE::MaterialUMSLEditing::RemoveInput(Expression, Index); });
}

void UMaterialUMSLToolset::SetUMSLNumOutputs(UMaterialExpressionUMSL* Expression, int32 NumOutputs)
{
	FinishUMSLEdit(Expression, [&]() { return UE::MaterialUMSLEditing::SetNumOutputs(Expression, NumOutputs); });
}

TArray<FMaterialExpressionUMSLParameter> UMaterialUMSLToolset::GetUMSLParameters(UMaterialExpressionUMSL* Expression)
{
	return UMaterialUMSLEditingLibrary::GetParameters(Expression);
}

void UMaterialUMSLToolset::SetUMSLParameter(UMaterialExpressionUMSL* Expression, const FMaterialExpressionUMSLParameter& Parameter)
{
	const bool bReplaces = Expression && Expression->FindParameterIndex(Parameter.Name) != INDEX_NONE;
	FinishUMSLEdit(Expression, [&]()
	{
		return bReplaces ? UE::MaterialUMSLEditing::SetParameter(Expression, Parameter.Name, Parameter) : UE::MaterialUMSLEditing::AddParameter(Expression, Parameter);
	});
}

void UMaterialUMSLToolset::RenameUMSLParameter(UMaterialExpressionUMSL* Expression, const FString& OldName, const FString& NewName)
{
	FName Name;
	FName RenamedName;
	if (!UE::MaterialUMSLToolset::Private::TryMakeName(OldName, Name) || !UE::MaterialUMSLToolset::Private::TryMakeName(NewName, RenamedName))
	{
		return;
	}

	// The parameter, renamed. Without it, SetParameter reports there is none.
	FMaterialExpressionUMSLParameter Renamed;
	const int32 Index = Expression ? Expression->FindParameterIndex(Name) : INDEX_NONE;
	if (Expression && Index != INDEX_NONE)
	{
		Renamed = Expression->Parameters[Index];
	}
	Renamed.Name = RenamedName;
	FinishUMSLEdit(Expression, [&]() { return UE::MaterialUMSLEditing::SetParameter(Expression, Name, Renamed); });
}

void UMaterialUMSLToolset::MoveUMSLParameter(UMaterialExpressionUMSL* Expression, const FString& Name, int32 NewIndex)
{
	FName ParameterName;
	if (UE::MaterialUMSLToolset::Private::TryMakeName(Name, ParameterName))
	{
		FinishUMSLEdit(Expression, [&]() { return UE::MaterialUMSLEditing::MoveParameter(Expression, ParameterName, NewIndex); });
	}
}

void UMaterialUMSLToolset::MoveUMSLParameterGroup(UMaterialExpressionUMSL* Expression, const FString& Group, int32 NewIndex)
{
	FName GroupName;
	if (UE::MaterialUMSLToolset::Private::TryMakeName(Group, GroupName))
	{
		FinishUMSLEdit(Expression, [&]() { return UE::MaterialUMSLEditing::MoveParameterGroup(Expression, GroupName, NewIndex); });
	}
}

void UMaterialUMSLToolset::DeleteUMSLParameter(UMaterialExpressionUMSL* Expression, const FString& Name)
{
	FName ParameterName;
	if (UE::MaterialUMSLToolset::Private::TryMakeName(Name, ParameterName))
	{
		FinishUMSLEdit(Expression, [&]() { return UE::MaterialUMSLEditing::RemoveParameter(Expression, ParameterName); });
	}
}

TArray<FMaterialExpressionUMSLMaterialCacheTag> UMaterialUMSLToolset::GetUMSLMaterialCacheTags(UMaterialExpressionUMSL* Expression)
{
	return UMaterialUMSLEditingLibrary::GetMaterialCacheTags(Expression);
}

void UMaterialUMSLToolset::SetUMSLMaterialCacheTag(UMaterialExpressionUMSL* Expression, const FMaterialExpressionUMSLMaterialCacheTag& Tag)
{
	FinishUMSLEdit(Expression, [&]() { return UE::MaterialUMSLEditing::SetMaterialCacheTag(Expression, Tag); });
}

void UMaterialUMSLToolset::DeleteUMSLMaterialCacheTag(UMaterialExpressionUMSL* Expression, const FString& Name)
{
	FName TagName;
	if (UE::MaterialUMSLToolset::Private::TryMakeName(Name, TagName))
	{
		FinishUMSLEdit(Expression, [&]() { return UE::MaterialUMSLEditing::RemoveMaterialCacheTag(Expression, TagName); });
	}
}

void UMaterialUMSLToolset::FinishUMSLEdit(UMaterialExpressionUMSL* Expression, TFunctionRef<FString()> Edit)
{
	// An edit that changes something is a transaction; one changing nothing leaves the editor as it is, keeping its
	// unapplied changes.
	const FTransaction* LastTransaction = UE::MaterialUMSLToolset::Private::GetLastTransaction();
	if (const FString Error = Edit(); !Error.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(Error);
		return;
	}
	if (UE::MaterialUMSLToolset::Private::GetLastTransaction() == LastTransaction)
	{
		return;
	}

	// An expression shown in the graph of a material editor updated the editor itself. The others refresh the editor of
	// their material or function, if one is open, like the edits of MaterialToolset.
	if (Expression->GetPartial<FMaterialExpressionGraphData>().GraphNode)
	{
		return;
	}
	if (UMaterial* Material = Cast<UMaterial>(Expression->GetOuter()))
	{
		UMaterialEditingLibrary::RefreshMaterialEditor(Material);
	}
	else if (UMaterialFunction* Function = Cast<UMaterialFunction>(Expression->GetOuter()))
	{
		UMaterialEditingLibrary::RefreshMaterialFunctionEditor(Function);
	}
}
