// Copyright Epic Games, Inc. All Rights Reserved.

#include "Rigs/RigModuleDefines.h"

#include "ModularRigModel.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigModuleDefines)

bool FRigModuleConnector::operator==(const FRigModuleConnector& Other) const
{
	return Name == Other.Name && GetTypeHash(Settings) == GetTypeHash(Other.Settings);
}

bool FModuleReferenceData::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
	static constexpr FLazyName ReferencedModuleName("ReferencedModule");
	if (Tag.GetProperty()->GetFName() == ReferencedModuleName && Tag.GetType().IsStruct(FSoftClassPath::StaticStruct()->GetFName()))
	{
		FSoftClassPath SoftClassPath;
		FSoftClassPath::StaticStruct()->SerializeItem(Slot, &SoftClassPath, nullptr);
		
		ReferencedModule = SoftClassPath;
		return true;
	}
	return false;
}

FModuleReferenceData::FModuleReferenceData(const FRigModuleReference* InModule)
{
	if (InModule)
	{
		ModulePath = InModule->GetModulePath();
		if (InModule->ControlRigAssetReference.IsValid())
		{
			ReferencedModule = InModule->ControlRigAssetReference.Get();
		}
	}
}
