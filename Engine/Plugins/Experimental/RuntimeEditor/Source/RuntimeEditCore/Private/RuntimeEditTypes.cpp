// Copyright Epic Games, Inc. All Rights Reserved.

#include "RuntimeEditCore/RuntimeEditTypes.h"

#include "UObject/Object.h"

FRuntimeEditTargetId FRuntimeEditTargetId::MakeObject(const UObject& Object)
{
	return MakeObjectPath(Object.GetPathName());
}

FRuntimeEditTargetId FRuntimeEditTargetId::MakeObjectPath(FString ObjectPath)
{
	FRuntimeEditTargetId Target;
	Target.Domain = UE::RuntimeEdit::TargetDomains::Object;
	Target.Id = MoveTemp(ObjectPath);
	return Target;
}

FRuntimeEditBatch FRuntimeEditBatch::MakeSingle(FRuntimeEdit Edit)
{
	FRuntimeEditBatch Batch;
	Batch.Edits.Add(MoveTemp(Edit));
	Batch.AssignMissingIds();
	return Batch;
}

void FRuntimeEditBatch::AssignMissingIds()
{
	if (!BatchId.IsValid())
	{
		BatchId = FGuid::NewGuid();
	}

	for (FRuntimeEdit& Edit : Edits)
	{
		if (!Edit.EditId.IsValid())
		{
			Edit.EditId = FGuid::NewGuid();
		}
	}
}

const TCHAR* LexToString(ERuntimeEditOrigin Origin)
{
	switch (Origin)
	{
		case ERuntimeEditOrigin::Unset:
			return TEXT("Unset");
		case ERuntimeEditOrigin::PlayerConnection:
			return TEXT("PlayerConnection");
		case ERuntimeEditOrigin::EditorConnection:
			return TEXT("EditorConnection");
		case ERuntimeEditOrigin::System:
			return TEXT("System");
	}
	return TEXT("Unknown");
}
