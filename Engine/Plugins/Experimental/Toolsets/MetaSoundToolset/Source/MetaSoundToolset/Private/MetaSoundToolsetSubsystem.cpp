// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaSoundToolsetSubsystem.h"

#include "Editor.h"
#include "MetasoundBuilderBase.h"

UMetaSoundToolsetSubsystem* UMetaSoundToolsetSubsystem::Get()
{
	return GEditor ? GEditor->GetEditorSubsystem<UMetaSoundToolsetSubsystem>() : nullptr;
}

void UMetaSoundToolsetSubsystem::RegisterAttachment(FName BuilderName, const FString& AssetPath,
	UObject* Asset, UMetaSoundBuilderBase* Builder)
{
	FMetaSoundAttachment Attachment;
	Attachment.AssetPath = AssetPath;
	Attachment.Asset = Asset;
	Attachment.Builder = Builder;
	Attachments.Add(BuilderName, MoveTemp(Attachment));
}

const FMetaSoundAttachment* UMetaSoundToolsetSubsystem::FindAttachment(FName BuilderName) const
{
	return Attachments.Find(BuilderName);
}

void UMetaSoundToolsetSubsystem::DropAttachment(FName BuilderName)
{
	Attachments.Remove(BuilderName);
}

void UMetaSoundToolsetSubsystem::MarkDirty(FName BuilderName)
{
	if (const FMetaSoundAttachment* Attachment = Attachments.Find(BuilderName))
	{
		if (Attachment->Asset)
		{
			Attachment->Asset->Modify();
		}
	}
}
