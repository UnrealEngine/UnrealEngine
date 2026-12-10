// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseEditorAccessLibrary.h"
#include "ISolarisEditorModule.h"
#include "IVerseEditorAccessor.h"
#include "VerseEditorSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseEditorAccessLibrary)

TArray<FName> UVerseEditorAccessLibrary::GetRegisteredVerseEditors()
{
	TArray<FName> Ids;
	for (const IVerseEditorAccessor* Accessor : ISolarisEditorModule::Get().GetVerseEditorAccessors())
	{
		Ids.Add(Accessor->GetFName());
	}
	return Ids;
}

bool UVerseEditorAccessLibrary::IsVerseEditorAvailable(FName EditorId)
{
	for (const IVerseEditorAccessor* Accessor : ISolarisEditorModule::Get().GetVerseEditorAccessors())
	{
		if (Accessor->GetFName() == EditorId)
		{
			return Accessor->IsAvailable();
		}
	}
	return false;
}

FName UVerseEditorAccessLibrary::GetPreferredVerseEditor()
{
	return UVerseEditorSettings::GetPreferredVerseEditor();
}

FName UVerseEditorAccessLibrary::GetActiveVerseEditor()
{
	const IVerseEditorAccessor* Accessor = ISolarisEditorModule::Get().GetActiveVerseEditorAccessor();
	return Accessor ? Accessor->GetFName() : NAME_None;
}

bool UVerseEditorAccessLibrary::SetPreferredVerseEditor(FName EditorId)
{
	return ISolarisEditorModule::Get().SetPreferredVerseEditor(EditorId);
}

bool UVerseEditorAccessLibrary::OpenVerseFile(const FString& FilePath, int32 Line, int32 Column)
{
	return ISolarisEditorModule::Get().EditVerseFile(FilePath, Line, Column);
}

FVerseEditorOpenResult UVerseEditorAccessLibrary::GetLastVerseFileOpenResult()
{
	return ISolarisEditorModule::Get().GetLastVerseFileOpenResult();
}
