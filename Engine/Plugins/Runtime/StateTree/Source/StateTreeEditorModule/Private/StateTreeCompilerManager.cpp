// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeCompilerManager.h"
#include "StateTree.h"
#include "StateTreeCompilerLog.h"
#include "StateTreeDelegates.h"
#include "StateTreeEditingSubsystem.h"
#include "StateTreeEditorData.h"

#include "Editor.h"
#include "StructUtilsDelegates.h"
#include "StructUtils/UserDefinedStruct.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

namespace UE::StateTree::Compiler::Private
{

class FCompilerManagerImpl
{
public:
	FCompilerManagerImpl();
	~FCompilerManagerImpl();
	FCompilerManagerImpl(const FCompilerManagerImpl&) = delete;
	FCompilerManagerImpl& operator=(const FCompilerManagerImpl&) = delete;

private:
	bool HandleCompileStateTree(UStateTree& StateTree);
	void UpdateBindingsInstanceStructsIfNeeded(TSet<const UStruct*>& Structs, TNotNull<UStateTreeEditorData*> EditorData);

	using FReplacementObjectMap = TMap<UObject*, UObject*>;
	void HandleObjectsReinstanced(const FReplacementObjectMap& ObjectMap);
	void HandlePreBeginPIE(bool bIsSimulating);
	void HandleUserDefinedStructReinstanced(const UUserDefinedStruct& UserDefinedStruct);

private:
	FDelegateHandle ObjectsReinstancedHandle;
	FDelegateHandle UserDefinedStructReinstancedHandle;
	FDelegateHandle PreBeginPIEHandle;
};
static TUniquePtr<FCompilerManagerImpl> CompilerManagerImpl;

FCompilerManagerImpl::FCompilerManagerImpl()
{
	UE::StateTree::Delegates::OnRequestCompile.BindRaw(this, &FCompilerManagerImpl::HandleCompileStateTree);
	ObjectsReinstancedHandle = FCoreUObjectDelegates::OnObjectsReinstanced.AddRaw(this, &FCompilerManagerImpl::HandleObjectsReinstanced);
	UserDefinedStructReinstancedHandle = UE::StructUtils::Delegates::OnUserDefinedStructReinstanced.AddRaw(this, &FCompilerManagerImpl::HandleUserDefinedStructReinstanced);
	PreBeginPIEHandle = FEditorDelegates::PreBeginPIE.AddRaw(this, &FCompilerManagerImpl::HandlePreBeginPIE);
}

FCompilerManagerImpl::~FCompilerManagerImpl()
{
	FEditorDelegates::PreBeginPIE.Remove(PreBeginPIEHandle);
	UE::StructUtils::Delegates::OnUserDefinedStructReinstanced.Remove(UserDefinedStructReinstancedHandle);
	FCoreUObjectDelegates::OnObjectsReinstanced.Remove(ObjectsReinstancedHandle);
	UE::StateTree::Delegates::OnRequestCompile.Unbind();
}

void FCompilerManagerImpl::UpdateBindingsInstanceStructsIfNeeded(TSet<const UStruct*>& Structs, TNotNull<UStateTreeEditorData*> EditorData)
{
	bool bShouldUpdate = false;
	EditorData->VisitAllNodes([&Structs, &bShouldUpdate](const UStateTreeState* State, const FStateTreeBindableStructDesc& Desc, const FStateTreeDataView Value)
		{
			if (Structs.Contains(Value.GetStruct()))
			{
				bShouldUpdate = true;
				return EStateTreeVisitor::Break;
			}
			return EStateTreeVisitor::Continue;
		});

	if (!bShouldUpdate)
	{
		bShouldUpdate = EditorData->GetEditorPropertyBindings()->ContainsAnyStruct(Structs);
	}

	if (bShouldUpdate)
	{
		EditorData->UpdateBindingsInstanceStructs();
	}
}

bool FCompilerManagerImpl::HandleCompileStateTree(UStateTree& StateTree)
{
	FStateTreeCompilerLog Log;
	return UStateTreeEditingSubsystem::CompileStateTree(&StateTree, Log);
}

void FCompilerManagerImpl::HandlePreBeginPIE(const bool bIsSimulating)
{
	for (TObjectIterator<UStateTree> It; It; ++It)
	{
		check(!It->HasAnyFlags(RF_ClassDefaultObject));
		It->CompileIfChanged();
	}
}

void FCompilerManagerImpl::HandleObjectsReinstanced(const FReplacementObjectMap& ObjectMap)
{
	if (ObjectMap.IsEmpty())
	{
		return;
	}

	TArray<const UObject*> ObjectsToBeReplaced;
	ObjectsToBeReplaced.Reserve(ObjectMap.Num());
	for (TMap<UObject*, UObject*>::TConstIterator It(ObjectMap); It; ++It)
	{
		if (const UObject* ObjectToBeReplaced = It->Value)
		{
			ObjectsToBeReplaced.Add(ObjectToBeReplaced);
		}
	}

	TSet<const UStruct*> Structs;
	Structs.Reserve(ObjectsToBeReplaced.Num());
	for (const UObject* ObjectToBeReplaced : ObjectsToBeReplaced)
	{
		// It's a UClass or a UScriptStruct
		if (const UStruct* StructToReplaced = Cast<const UStruct>(ObjectToBeReplaced))
		{
			Structs.Add(StructToReplaced);
		}
		else
		{
			Structs.Add(ObjectToBeReplaced->GetClass());
		}
	}

	for (TObjectIterator<UStateTreeEditorData> It; It; ++It)
	{
		UStateTreeEditorData* StateTreeEditorData = *It;
		UpdateBindingsInstanceStructsIfNeeded(Structs, StateTreeEditorData);
	}

	for (TObjectIterator<UStateTree> It; It; ++It)
	{
		UStateTree* StateTree = *It;
		check(!StateTree->HasAnyFlags(RF_ClassDefaultObject));
		bool bShouldRelink = false;

		// Relink if one of the out of date objects got reinstanced.
		if (StateTree->OutOfDateStructs.Num() > 0)
		{
			for (const FObjectKey& OutOfDateObjectKey : StateTree->OutOfDateStructs)
			{
				if (const UObject* OutOfDateObject = OutOfDateObjectKey.ResolveObjectPtr())
				{
					if (ObjectMap.Contains(OutOfDateObject))
					{
						bShouldRelink = true;
						break;
					}
				}
			}
		}

		// If the asset is not linked yet (or has failed), no need to link.
		if (!bShouldRelink && !StateTree->bIsLinked)
		{
			continue;
		}

		// Relink only if the reinstantiated object belongs to this asset,
		// or anything from the property binding refers to the classes of the reinstantiated object.
		if (!bShouldRelink)
		{
			for (const UObject* ObjectToBeReplaced : ObjectsToBeReplaced)
			{
				if (ObjectToBeReplaced->IsInOuter(StateTree))
				{
					bShouldRelink = true;
					break;
				}
			}
		}

		if (!bShouldRelink)
		{
			bShouldRelink |= StateTree->PropertyBindings.ContainsAnyStruct(Structs);
		}

		if (bShouldRelink)
		{
			if (!StateTree->Link())
			{
				UE_LOG(LogStateTree, Error, TEXT("%s failed to link after Object reinstantiation. Take a look at the asset for any errors. Asset will not be usable at runtime."), *StateTree->GetPathName());
			}
		}
	}
}

void FCompilerManagerImpl::HandleUserDefinedStructReinstanced(const UUserDefinedStruct& UserDefinedStruct)
{
	TSet<const UStruct*> Structs;
	Structs.Add(&UserDefinedStruct);

	for (TObjectIterator<UStateTreeEditorData> It; It; ++It)
	{
		UStateTreeEditorData* StateTreeEditorData = *It;
		UpdateBindingsInstanceStructsIfNeeded(Structs, StateTreeEditorData);
	}

	for (TObjectIterator<UStateTree> It; It; ++It)
	{
		UStateTree* StateTree = *It;
		if (StateTree->PropertyBindings.ContainsAnyStruct(Structs))
		{
			if (!StateTree->Link())
			{
				UE_LOG(LogStateTree, Error, TEXT("%s failed to link after Struct reinstantiation. Take a look at the asset for any errors. Asset will not be usable at runtime."), *StateTree->GetPathName());
			}
		}
	}
}

} // namespace UE::StateTree::Compiler::Private


namespace UE::StateTree::Compiler
{

void FCompilerManager::Startup()
{
	Private::CompilerManagerImpl = MakeUnique<Private::FCompilerManagerImpl>();
}

void FCompilerManager::Shutdown()
{
	Private::CompilerManagerImpl.Reset();
}

} // UE::StateTree::Compiler

