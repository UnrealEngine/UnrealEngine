// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanAnimatorScriptingSubsystem.h"

#include "Editor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanAnimatorScriptingSubsystem)

void UMetaHumanAnimatorScriptingSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	ToolsetRegistration = MakeUnique<UE::Toolset::FToolsetRegistration>(StaticClass());
}

void UMetaHumanAnimatorScriptingSubsystem::Deinitialize()
{
	ToolsetRegistration.Reset();
	Super::Deinitialize();
}

UObject* UMetaHumanAnimatorScriptingSubsystem::ResolveToolDispatchTarget() const
{
	return GEditor ? GEditor->GetEditorSubsystem<UMetaHumanAnimatorScriptingSubsystem>() : nullptr;
}
