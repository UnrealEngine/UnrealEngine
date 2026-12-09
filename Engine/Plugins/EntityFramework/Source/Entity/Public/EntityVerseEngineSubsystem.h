// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "Subsystems/EngineSubsystem.h"

#include "EntityVerseEngineSubsystem.generated.h"

#define UE_API ENTITY_API

class FReferenceCollector;
class UContentScopeRepository;

namespace verse
{
	class FContentScope;
	class mind;
}

/**
* The Verse World Subsystem keeps track of coroutines etc.
*/
UCLASS(MinimalAPI)
class UEntityVerseEngineSubsystem : public UEngineSubsystem
{
	GENERATED_BODY()

public:

	UContentScopeRepository* GetContentScopeRepository() const { return ContentScopeRepository; }

	static UE_API TNotNull<UEntityVerseEngineSubsystem*> Get();

protected:

	//~USubsystem interface
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	//~End of USubsystem interface

private:

	static UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	TObjectPtr<UContentScopeRepository> ContentScopeRepository = nullptr;
};

#undef UE_API
