// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/CharacterEditingTestTypes.h"

// CoreUObject
#include "Templates/Casts.h"
#include "UObject/Package.h"

// UnrealEd
#include "Editor.h"

// CharacterEditTools
#include "Tools/CharacterEditToolRegistry.h"

// CharacterEditing
#include "CharacterEditingSubsystem.h"

// AsyncFunctionResult
#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditingTestTypes)

const FName UCharacterEditingTestProvider::ToolName("Test");

UAsyncFunctionResultVoid* UCharacterEditingTestTool::Edit()
{
	FCharacterEditOperation Operation = BeginScriptOperation(TEXT("edit"));
	if (!Operation.IsAcquired())
	{
		return nullptr;
	}

	CastChecked<UCharacterEditingTestAsset>(GetEditedAsset())->EditCount++;

	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>(GetTransientPackage());
	Result->SetCompleted();
	return Result;
}

bool UCharacterEditingTestTool::StartHeldOperation()
{
	FCharacterEditOperation Operation = BeginScriptOperation(TEXT("start_held_operation"));
	if (!Operation.IsAcquired())
	{
		return false;
	}

	HeldOperation = MoveTemp(Operation);
	return true;
}

void UCharacterEditingTestTool::FinishHeldOperation()
{
	HeldOperation.Release();
}

void UCharacterEditingTestTool::Shutdown()
{
	HeldOperation.Release();
	bIsShutDown = true;
	Super::Shutdown();
}

bool UCharacterEditingTestTool::IsShutDown() const
{
	return bIsShutDown;
}

void UCharacterEditingTestTool::ReconcileAfterUndo()
{
}

TArray<FName> UCharacterEditingTestProvider::GetToolNames(const UObject* InAsset) const
{
	return { ToolName };
}

UCharacterEditToolRegistry* UCharacterEditingTestProvider::CreateTools(UObject* InAsset)
{
	++CreateCount;

	UCharacterEditToolRegistry* Registry = NewObject<UCharacterEditToolRegistry>(this);
	UCharacterEditingTestTool* Tool = NewObject<UCharacterEditingTestTool>(Registry);
	Tool->ToolName = ToolName;
	Registry->Register(Tool);
	return Registry;
}

void UCharacterEditingTestProvider::ReleaseTools(UObject* InAsset, TNotNull<UCharacterEditToolRegistry*> InTools)
{
	++ReleaseCount;
	Super::ReleaseTools(InAsset, InTools);
}

const FName UCharacterEditingAbstractTestProvider::HiddenToolName("Hidden");

TArray<FName> UCharacterEditingAbstractTestProvider::GetToolNames(const UObject* InAsset) const
{
	return { HiddenToolName };
}

TWeakObjectPtr<UCharacterEditingTestTool> UCharacterEditingReentrantTestProvider::LastCreatedTool;

UCharacterEditToolRegistry* UCharacterEditingReentrantTestProvider::CreateTools(UObject* InAsset)
{
	UCharacterEditToolRegistry* Registry = Super::CreateTools(InAsset);
	LastCreatedTool = Registry->Find<UCharacterEditingTestTool>(ToolName);
	GEditor->GetEditorSubsystem<UCharacterEditingSubsystem>()->ReleaseSession(InAsset);
	return Registry;
}

void UCharacterEditingKeepAliveTestProvider::ReleaseTools(UObject* InAsset, TNotNull<UCharacterEditToolRegistry*> InTools)
{
	++ReleaseCount;
}
