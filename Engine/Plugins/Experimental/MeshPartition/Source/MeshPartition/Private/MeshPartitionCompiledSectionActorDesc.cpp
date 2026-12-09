// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionCompiledSectionActorDesc.h"

#if WITH_EDITOR
#include "Landscape.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/UE5ReleaseStreamObjectVersion.h"
#include "WorldPartition/ActorDescContainer.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"

namespace UE::MeshPartition
{
const FCompiledSectionActorDesc* FCompiledSectionActorDesc::GetFromActorDescInstance(const FWorldPartitionActorDescInstance& InActorDescInstance)
{
	// first we check version number (older versions do not use MeshPartition::FCompiledSectionActorDesc)
	int32 Version = 0;
	FName VersionName;
	if (InActorDescInstance.GetProperty(MegaMeshCompiledSectionProperties::MegaMeshCompiledSectionVersion, &VersionName))
	{
		Version = FCString::Atoi(*VersionName.ToString());
	}

	const int32 kVersionThatUsesCompiledSectionActorDesc = 2;
	if (Version < kVersionThatUsesCompiledSectionActorDesc)
	{
		return nullptr;
	}

	// we assume the version number indicates we can safely upcast to the compiled section actor desc (no checked dynamic cast is possible on structs)
	return (const FCompiledSectionActorDesc*) InActorDescInstance.GetActorDesc();
}

void FCompiledSectionActorDesc::Init(const AActor* InActor)
{
	FWorldPartitionActorDesc::Init(InActor);

	if (!bIsDefaultActorDesc)
	{
		const MeshPartition::ACompiledSection* CompiledSection = CastChecked<MeshPartition::ACompiledSection>(InActor);
		check(CompiledSection);

		this->BuildInfo = CompiledSection->GetBuildInfo();

		CachedSceneOutlinerParent.Invalidate();
	}
}

void FCompiledSectionActorDesc::Serialize(FArchive& Ar)
{
	FWorldPartitionActorDesc::Serialize(Ar);

	if (!bIsDefaultActorDesc)
	{
		BuildInfo.Serialize(Ar);

		if (Ar.IsLoading())
		{
			CachedSceneOutlinerParent.Invalidate();
		}
	}
}

bool FCompiledSectionActorDesc::Equals(const FWorldPartitionActorDesc* Other) const
{
	if (FWorldPartitionActorDesc::Equals(Other))
	{
		const FCompiledSectionActorDesc* CompiledSectionActorDesc = (FCompiledSectionActorDesc*) Other;
		return BuildInfo == CompiledSectionActorDesc->BuildInfo;
	}

	return false;
}

void FCompiledSectionActorDesc::SetContainer(UActorDescContainer* InContainer)
{
	FWorldPartitionActorDesc::SetContainer(InContainer);

	// the cached parent was resolved against the previous container
	CachedSceneOutlinerParent.Invalidate();
}

const FGuid& FCompiledSectionActorDesc::GetSceneOutlinerParent() const
{
	if (!CachedSceneOutlinerParent.IsValid() && BuildInfo.MegaMeshPath.IsValid())
	{
		if (const UActorDescContainer* ActorDescContainer = GetContainer())
		{
			if (const FWorldPartitionActorDesc* MeshPartitionActorDesc = ActorDescContainer->GetActorDescByPath(BuildInfo.MegaMeshPath))
			{
				// a compiled section can never be its own parent
				if (MeshPartitionActorDesc->GetGuid() != GetGuid())
				{
					CachedSceneOutlinerParent = MeshPartitionActorDesc->GetGuid();
				}
			}
		}
	}

	return CachedSceneOutlinerParent;
}
} // namespace UE::MeshPartition
#endif
