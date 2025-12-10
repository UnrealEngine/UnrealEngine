// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxTagging.h"

#include "Data/SandboxMetaData.h"

namespace UE::SandboxedEditing
{
bool IsOwnedBySandboxedEditing(const FFileSandboxCore_SandboxMetaData& InMetaData)
{
	return InMetaData.Tags.Contains(SandboxedEditingTag.Resolve());
}

void MarkOwnedBySandboxedEditing(FFileSandboxCore_SandboxMetaData& InMetaData)
{
	InMetaData.Tags.Add(SandboxedEditingTag.Resolve());
}
}
