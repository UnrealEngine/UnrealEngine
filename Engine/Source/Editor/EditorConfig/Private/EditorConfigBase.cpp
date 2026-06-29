// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorConfigBase.h"

#include "EditorConfigSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EditorConfigBase)

bool UEditorConfigBase::LoadEditorConfig()
{
	if (UEditorConfigSubsystem* Subsystem = UEditorConfigSubsystem::Get())
	{
		return Subsystem->LoadConfigObject(this->GetClass(), this);
	}
	return false;
}

bool UEditorConfigBase::SaveEditorConfig() const
{
	if (UEditorConfigSubsystem* Subsystem = UEditorConfigSubsystem::Get())
	{
		return Subsystem->SaveConfigObject(this->GetClass(), this);
	}
	return false;
}
