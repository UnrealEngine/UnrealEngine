// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Misc/NotNull.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

// CoreUObject
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectKey.h"
#include "UObject/ObjectPtr.h"

// EditorSubsystem
#include "EditorSubsystem.h"

// CharacterEditing
#include "CharacterEditingSettings.h"

#include "CharacterEditingSubsystem.generated.h"

#define UE_API CHARACTEREDITING_API

class FCharacterEditAssetLock;
class UCharacterEditingSession;
class UCharacterEditToolBase;
class UCharacterEditToolProvider;
enum class EPackageReloadPhase : uint8;
class FPackageReloadedEvent;

/** Narrows a character search. Empty fields match everything. Exposed to Python only. */
USTRUCT(meta = (PythonType))
struct FCharacterSearchFilter
{
	GENERATED_BODY()

	/** Matches assets whose name contains this text, ignoring case. */
	UPROPERTY(meta = (PythonReadWrite))
	FString Name;

	/** Matches assets under this package path, such as "/Game/Characters". */
	UPROPERTY(meta = (PythonReadWrite))
	FString Path;

	/** Matches only characters of this class or its subclasses. */
	UPROPERTY(meta = (PythonReadWrite))
	TSubclassOf<UObject> CharacterClass;
};

/**
 * The script entry point for character editing. Finds characters and related assets, reports which tools and skills
 * apply to an asset, and hands out the asset's tools. It edits nothing itself; the tools do.
 *
 * Tools live in sessions, at most one per asset, created the first time a script asks for one of the asset's tools.
 * A session ends when its asset is deleted, unloaded or reloaded, when a script releases it, or after a period without
 * use. Ending a session loses nothing because every edit is already on the asset.
 */
UCLASS(MinimalAPI)
class UCharacterEditingSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	//~Begin USubsystem interface
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	//~End USubsystem interface

	/** Finds the characters that match InFilter, loading each one, so narrow the filter for large projects. */
	UFUNCTION(meta = (PythonCallable), Category = "Character Editing")
	UE_API TArray<UObject*> FindCharacters(const FCharacterSearchFilter& InFilter) const;

	/** The names of the tools available for InAsset, without starting a session. Raises when nothing is registered for it. */
	UFUNCTION(meta = (PythonCallable), Category = "Character Editing")
	UE_API TArray<FName> GetToolNames(const UObject* InAsset) const;

	/** Class paths of the agent skills that apply to InAsset, to read with AgentSkillToolset.GetSkills. */
	UFUNCTION(meta = (PythonCallable), Category = "Character Editing")
	UE_API TArray<FString> GetSkills(const UObject* InAsset) const;

	/**
	 * The tool named InToolName for InAsset, ready to use. Starts the asset's session if it has none.
	 * Raises when the asset has no tool of that name.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Character Editing")
	UE_API UCharacterEditToolBase* GetTool(UObject* InAsset, FName InToolName);

	/** Ends InAsset's session, if it has one. Tools obtained from it stop accepting operations. */
	UFUNCTION(meta = (PythonCallable), Category = "Character Editing")
	UE_API void ReleaseSession(const UObject* InAsset);

	/** True while InAsset has a session, i.e. GetTool has created its tools and they have not been released. */
	UFUNCTION(meta = (PythonCallable), Category = "Character Editing")
	UE_API bool HasSession(const UObject* InAsset) const;

	/** Adds a registration at runtime, alongside those from config, ending affected sessions. For modules that register in code, and for tests. */
	UE_API void AddRegistration(const FCharacterEditingRegistration& InRegistration);

	/** Removes registrations added through AddRegistration for InAssetClass, ending affected sessions. */
	UE_API void RemoveRegistrations(TSubclassOf<UObject> InAssetClass);

private:
	TArray<FCharacterEditingRegistration> GetRegistrationsFor(const UClass* InAssetClass) const;
	TArray<FCharacterEditingRegistration> GetAllRegistrations() const;
	UCharacterEditToolProvider* GetOrCreateProvider(const TSoftClassPtr<UCharacterEditToolProvider>& InProviderClass);

	UCharacterEditingSession* FindSession(const UObject* InAsset) const;
	UCharacterEditingSession* StartSession(UObject* InAsset);
	void EndSession(UCharacterEditingSession* InSession);
	void EndSessionsFor(TFunctionRef<bool(TNotNull<const UCharacterEditingSession*>)> InPredicate);

	void HandleAssetsPreDelete(const TArray<UObject*>& InObjects);
	void HandlePackageReloaded(EPackageReloadPhase InPhase, FPackageReloadedEvent* InEvent);
	bool TickSessions(float InDeltaTime);

	UPROPERTY(Transient)
	TArray<TObjectPtr<UCharacterEditingSession>> Sessions;

	UPROPERTY(Transient)
	TMap<TObjectPtr<UClass>, TObjectPtr<UCharacterEditToolProvider>> Providers;

	TArray<FCharacterEditingRegistration> RuntimeRegistrations;

	/** Each asset's lock, outliving the session that made it while an operation still holds it. */
	TMap<TObjectKey<UObject>, TWeakPtr<FCharacterEditAssetLock>> AssetLocks;

	FTSTicker::FDelegateHandle TickHandle;
	FDelegateHandle AssetsPreDeleteHandle;
	FDelegateHandle PackageReloadedHandle;
};

#undef UE_API
