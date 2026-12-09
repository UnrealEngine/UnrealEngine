// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassIrisRepresentationReplicationSettings.h"
#include "MassNetExampleTransformSerializer.h"
#include "MassNetTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassIrisRepresentationReplicationSettings)

#if WITH_EDITOR
void UMassIrisRepresentationReplicationSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UMassIrisRepresentationReplicationSettings, bRegisterExampleTransformSerializer))
	{
		WarnIfRestartRequired();
	}
}
#endif // WITH_EDITOR

void UMassIrisRepresentationReplicationSettings::PostReloadConfig(FProperty* PropertyThatWasLoaded)
{
	Super::PostReloadConfig(PropertyThatWasLoaded);

	// Null means the whole object was reloaded.
	if (PropertyThatWasLoaded == nullptr
		|| PropertyThatWasLoaded->GetFName() == GET_MEMBER_NAME_CHECKED(UMassIrisRepresentationReplicationSettings, bRegisterExampleTransformSerializer))
	{
		WarnIfRestartRequired();
	}
}

void UMassIrisRepresentationReplicationSettings::WarnIfRestartRequired() const
{
	using ERegistrationState = FMassNetExampleTransformSerializer::ERegistrationState;
	const ERegistrationState State = FMassNetExampleTransformSerializer::GetRegistrationState();

	// Before EndOfEngineInit the registration has not read the flag yet, so the new value still applies.
	if (State == ERegistrationState::NotRun)
	{
		return;
	}

	// A restart would not help here: another module's registration replaces ours again on every start.
	if (bRegisterExampleTransformSerializer && State == ERegistrationState::Overridden)
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "[ExampleXform] bRegisterExampleTransformSerializer is true, but another module has registered its own "
				 "FTransformFragment serializer over the example one, so the flag has no effect. "
				 "Mass.Iris.PrintFragmentSerializers lists the active serializers.");
		return;
	}

	const bool bActive = State == ERegistrationState::Registered;
	if (bRegisterExampleTransformSerializer != bActive)
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "[ExampleXform] bRegisterExampleTransformSerializer is now %ls, but the example transform serializer is %ls. "
				 "Restart server and client to apply it%ls: the serializer is not swapped live because that changes the SchemaId. "
				 "Mass.Iris.PrintFragmentSerializers lists the active serializers."
			, bRegisterExampleTransformSerializer ? TEXT("true") : TEXT("false")
			, bActive ? TEXT("registered") : TEXT("not registered")
			, bRegisterExampleTransformSerializer ? TEXT(" (unless another module registers its own FTransformFragment serializer after this one)") : TEXT(""));
	}
}
