// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "LevelStreamingPersistenceSettings.generated.h"

USTRUCT()
struct LEVELSTREAMINGPERSISTENCE_API FLevelStreamingPersistentProperty
{
	GENERATED_BODY()

	UPROPERTY()
	FString Path;

	UPROPERTY()
	bool bIsPublic = false;

	friend bool operator==(const FLevelStreamingPersistentProperty& A, const FLevelStreamingPersistentProperty& B)
	{
		return A.Path == B.Path && A.bIsPublic == B.bIsPublic;
	}

	friend uint32 GetTypeHash(const FLevelStreamingPersistentProperty& Property)
	{
		return HashCombine(GetTypeHash(Property.Path), GetTypeHash(Property.bIsPublic));
	}
};

// Editor-exposed persistence configuration per class.
USTRUCT()
struct LEVELSTREAMINGPERSISTENCE_API FLevelStreamingPersistenceClassSettings
{
	GENERATED_BODY()

	// The base object class to persist properties for. Any map placed actor or component of this class or derived, will have the properties configured below persisted.
	// Actor and component classes can be selected here. Although other cooked subobjects can be persisted too, their path name stability is an advanced topic.
	// To configure non-actor and components, see FLevelStreamingPersistentProperty for direct use in INI.
	UPROPERTY(EditAnywhere, Category = Persistence, meta=(AllowedClasses="/Script/Engine.Actor, /Script/Engine.ActorComponent"))
	FSoftClassPath ObjectClass;
	// Name of the class's property. The property must be a direct member of the class and can't be nested. 
	// The property should be instance editable to support persistence.
	UPROPERTY(EditAnywhere, Category = Persistence, meta = (GetOptions = "ListClassProperties"))
	TArray<FString> PublicPersistedProps;
	// Name of the class's property. The property must be a direct member of the class and can't be nested.
	// The property should be instance editable to support persistence.
	UPROPERTY(EditAnywhere, Category = Persistence, meta = (GetOptions = "ListClassProperties"))
	TArray<FString> PrivatePersistedProps;
};

UCLASS(Config = Engine, DefaultConfig, meta=(DisplayName="Level Streaming Persistence"))
class LEVELSTREAMINGPERSISTENCE_API ULevelStreamingPersistenceSettings : public UDeveloperSettings
{
	GENERATED_BODY()

	// Populate property dropdown for entries in 'PersistenceSettingsPerClass'. Known limitation: currently it lists properties 
	// for all classes selected in any PersistenceSettingsPerClass entry. Currently, the editor doesn't allow individual GetOptions 
	// per struct entry in an array so it's not possible to resolve which struct we're editing.
	UFUNCTION()
	TArray<FString> ListClassProperties();

	// Combines Properties and PersistenceSettingsPerClass.
	TArray<FLevelStreamingPersistentProperty> GetPersistedProperties() const;
	// Property paths that have been INI-configurable since plugin release
	UPROPERTY(Config)
	TArray<FLevelStreamingPersistentProperty> Properties;
	// Property paths that are editor configurable, added more recently
	UPROPERTY(Config, EditAnywhere, Category = Persistence)
	TArray<FLevelStreamingPersistenceClassSettings> PersistenceSettingsPerClass;

	friend class ULevelStreamingPersistentPropertiesInfo;
};