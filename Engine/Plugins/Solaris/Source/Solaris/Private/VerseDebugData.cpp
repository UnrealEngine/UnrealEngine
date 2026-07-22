// Copyright Epic Games, Inc. All Rights Reserved.

// Must include its own header first
#include "VerseDebugData.h"

#include "SolarisDebugDatabase.h"
#include "ISolarisModule.h"
#include "ISolarisRuntime.h"
#include "Misc/CoreMisc.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "VerseVM/VVMPackageName.h"
#include "VerseVM/VVMVerse.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseDebugData)

void UVerseDebugData::PostLoad()
{
	Super::PostLoad();

#if !WITH_EDITORONLY_DATA
	FName UPackageName = GetPackage()->GetFName();
	FName VersePackageName = Verse::FPackageName::GetVersePackageNameFromUPackagePath(UPackageName);
	ISolarisModule::Get().GetRuntime()->DebugDataLoaded(VersePackageName, this);
#endif
}

void UVerseDebugData::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	// Serialize embedded debug data
	bool bHasDebugData = DebugData.IsValid();
	Ar << bHasDebugData;
	if (!bHasDebugData)
	{
		return;
	}

	if (Ar.IsLoading())
	{
		if (IsRunningClientOnly())
		{
			ClientDebugData = MakeShared<FSolarisClientDebugData>();
			ClientDebugData->SerializeFromPackageDebugDataArchive(Ar, *GetPathName());
		}
		else
		{
			if (!DebugData.IsValid())
			{
				DebugData = MakeShared<FSolarisPackageDebugData>();
			}
			Ar << *DebugData;
		}
		return;
	}

	Ar << *DebugData;
}

void UVerseDebugData::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

#if WITH_EDITOR
	Context.AddTag(FAssetRegistryTag(Verse::InternalCodegenAssetRegistryTagName, TEXT("True"), FAssetRegistryTag::TT_Hidden));
#endif
}
