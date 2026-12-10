// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TaggedObjectQueryWorldSubsystemBase.h"

#include "Engine/Level.h"
#include "Engine/World.h"
#include "VerseContentScope.h"
#include "VerseTagsLogging.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TaggedObjectQueryWorldSubsystemBase)

UTaggedObjectQueryWorldSubsystemBase* UTaggedObjectQueryWorldSubsystemBase::GetFromWorld(const UWorld* World)
{
	UTaggedObjectQueryWorldSubsystemBase* Subsystem = nullptr;
	if (World)
	{
		Subsystem = UWorld::GetSubsystem<UTaggedObjectQueryWorldSubsystemBase>(World);
	}

	if (!Subsystem && World)
	{
		// Try retrieving from the persistent level's world
		if (World->PersistentLevel && World->PersistentLevel->OwningWorld)
		{
			Subsystem = UWorld::GetSubsystem<UTaggedObjectQueryWorldSubsystemBase>(World->PersistentLevel->OwningWorld);
		}
	}
	return Subsystem;
}

// FORT-687867: This should not exist, it has to be removed. We should never try to get an actor from the execution context.
// When this is removed we can remove the Owner from the ContentScope
const AActor* TagQueryUtils::GetActorFromActiveVerseExecutionContentScope()
{
	const AActor* Actor = nullptr;

	// Attempt to pull an actor from the active execution context content scope
	if (const UObject* Owner = verse::FContentScopeGuard::GetActiveScope()->GetOwner())
	{
		Actor = Cast<AActor>(Owner);
		if (!Actor)
		{
			Actor = Owner->GetTypedOuter<AActor>();
		}
	}

	if (!Actor)
	{ 
		VERSETAGS_LOGF(Error, "%s - Failed to obtain Actor from Active Verse Execution Content Scope", __FUNCTION__);
	}

	return Actor;
}

