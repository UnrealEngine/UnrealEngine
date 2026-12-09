// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassIrisReplicationSettings.h"
#include "MassNetProfileBuilder.h"
#include "MassNetTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassIrisReplicationSettings)

namespace UE::MassIrisReplication::Private
{
	static bool IsExclusionListProperty(const FName PropertyName)
	{
		return PropertyName == GET_MEMBER_NAME_CHECKED(UMassIrisReplicationSettings, ExcludedFragments)
			|| PropertyName == GET_MEMBER_NAME_CHECKED(UMassIrisReplicationSettings, ExcludedProperties)
			|| PropertyName == GET_MEMBER_NAME_CHECKED(UMassIrisReplicationSettings, ReplicateOnceProperties);
	}
}

#if WITH_EDITOR
void UMassIrisReplicationSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (UE::MassIrisReplication::Private::IsExclusionListProperty(PropertyChangedEvent.GetMemberPropertyName()))
	{
		WarnIfExclusionSnapshotStale(TEXT("Property edit"));
	}
}
#endif // WITH_EDITOR

void UMassIrisReplicationSettings::PostReloadConfig(FProperty* PropertyThatWasLoaded)
{
	Super::PostReloadConfig(PropertyThatWasLoaded);

	// Null means the whole object was reloaded.
	if (PropertyThatWasLoaded == nullptr || UE::MassIrisReplication::Private::IsExclusionListProperty(PropertyThatWasLoaded->GetFName()))
	{
		WarnIfExclusionSnapshotStale(TEXT("Config reload"));
	}
}

void UMassIrisReplicationSettings::WarnIfExclusionSnapshotStale(const TCHAR* ChangeSource) const
{
	if (FMassNetReplicationExclusions::HasSettingsDivergedFromProjectDefault(*this))
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "[Exclusions] %ls changed the replication exclusion settings after the exclusion snapshot was built. "
				 "The change takes effect after a restart: the lists are part of the wire contract, so server and "
				 "client must restart with the same values. Run Mass.Iris.PrintReplicationExclusions to compare."
			, ChangeSource);
	}
}
