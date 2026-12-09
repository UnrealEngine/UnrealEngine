// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Guid.h"
#include "NiagaraCommon.h"
#include "NiagaraParameterDefinitionsDelegates.h"

#include "NiagaraParameterDefinitionsSubscriber.generated.h"

class UNiagaraEditorParametersAdapterBase;
class UNiagaraParameterDefinitionsBase;
class UNiagaraScriptSourceBase;
namespace UE::Cook { class FCookEventContext; }


USTRUCT()
struct FParameterDefinitionsSubscription
{
public:
	GENERATED_BODY()

#if WITH_EDITORONLY_DATA
	FParameterDefinitionsSubscription() 
		: Definitions(nullptr)
		, DefinitionsId_DEPRECATED()
		, CachedChangeIdHash(0)
	{};

	UPROPERTY()
	TObjectPtr<UNiagaraParameterDefinitionsBase> Definitions;

	UPROPERTY(meta = (DeprecatedProperty))
	FGuid DefinitionsId_DEPRECATED;

	UPROPERTY()
	int32 CachedChangeIdHash;
#endif
};

/** How far name matching against parameter definitions has got for the subscribers loaded so far. */
enum class ENiagaraParameterDefinitionNameMatchState : uint8
{
	/** None has been name-matched; each is synchronized only with the definitions it subscribes to. */
	NotStarted,
	/** Every one has been name-matched once every definitions asset could be. Subscribers aren't matched again against definitions added later. */
	Complete,
	/** Some have been name-matched and others are still waiting. */
	Partial,
};

/** Interface for classes which subscribe to parameter definitions. */
class INiagaraParameterDefinitionsSubscriber
{
#if WITH_EDITORONLY_DATA
public:
	using FDeferredSyncFunction = TFunction<TArray<INiagaraParameterDefinitionsSubscriber*>(UObject*)>;

	virtual ~INiagaraParameterDefinitionsSubscriber() = default;

	// Post load definitions
	// If not every parameter definitions asset is loaded yet, the DeferredSync will be called in the editor once they are, with the first argument being resolved Owner
	// The callback is expected to return all of the subscribers that WeakOwner contains
	NIAGARA_API void PostLoadDefinitionsSubscriptions(TWeakObjectPtr<UObject> WeakOwner, FDeferredSyncFunction DeferredSync);

	/** Called by the Niagara editor module once every parameter definitions asset is loaded and kept alive. Runs the name-match syncs that waited for it. */
	static NIAGARA_API void OnAllParameterDefinitionsLoaded();

	/** How far name matching has got for the subscribers loaded so far. Game thread only. */
	static NIAGARA_API ENiagaraParameterDefinitionNameMatchState GetNameMatchState();

	//~ Begin Pure Virtual Methods
	virtual const TArray<FParameterDefinitionsSubscription>& GetParameterDefinitionsSubscriptions() const = 0;
	virtual TArray<FParameterDefinitionsSubscription>& GetParameterDefinitionsSubscriptions() = 0;

	/** Get all UNiagaraScriptSourceBase of this subscriber. */
	virtual TArray<UNiagaraScriptSourceBase*> GetAllSourceScripts() = 0;

	/** Get the path to the UObject of this subscriber. */
	virtual FString GetSourceObjectPathName() const = 0;
	//~ End Pure Virtual Methods

	/** Get All adapters to editor only script vars owned directly by this subscriber. */
	virtual TArray<UNiagaraEditorParametersAdapterBase*> GetEditorOnlyParametersAdapters() { return TArray<UNiagaraEditorParametersAdapterBase*>(); };

	/** Get all subscribers that are owned by this subscriber.
	 *  Note: Implemented for synchronizing UNiagaraSystem. UNiagaraSystem returns all UNiagaraEmitters it owns to call SynchronizeWithParameterDefinitions for each.
	 */
	virtual TArray<INiagaraParameterDefinitionsSubscriber*> GetOwnedParameterDefinitionsSubscribers() { return TArray<INiagaraParameterDefinitionsSubscriber*>(); };

	NIAGARA_API TArray<UNiagaraParameterDefinitionsBase*> GetSubscribedParameterDefinitions() const;
	NIAGARA_API bool GetIsSubscribedToParameterDefinitions(const UNiagaraParameterDefinitionsBase* Definition) const;
	NIAGARA_API UNiagaraParameterDefinitionsBase* FindSubscribedParameterDefinitionsById(const FGuid& DefinitionsId) const;

	NIAGARA_API void SubscribeToParameterDefinitions(UNiagaraParameterDefinitionsBase* NewParameterDefinitions, bool bDoNotAssertIfAlreadySubscribed = false);
	NIAGARA_API void UnsubscribeFromParameterDefinitions(const FGuid& ParameterDefinitionsToRemoveId);
	NIAGARA_API void SynchronizeWithParameterDefinitions(const FSynchronizeWithParameterDefinitionsArgs Args = FSynchronizeWithParameterDefinitionsArgs());

	FOnSubscribedParameterDefinitionsChanged& GetOnSubscribedParameterDefinitionsChangedDelegate() { return OnSubscribedParameterDefinitionsChangedDelegate; };

private:
	FOnSubscribedParameterDefinitionsChanged OnSubscribedParameterDefinitionsChangedDelegate;

private:
	/** Update the cached change Id of specified Synchronized Subscribed Parameter Definition subscriptions so that they are not marked pending sync. */
	NIAGARA_API void MarkParameterDefinitionSubscriptionsSynchronized(TArray<FGuid> SynchronizedParameterDefinitionsIds /*= TArray<FGuid>()*/);
#endif

#if WITH_EDITOR
public:
	/**
	 * Declares Package cook dependencies on the parameter definitions that feed Subscriber's cooked data (and, for its
	 * package's asset, those of every script/emitter it references, plus those scripts/emitters). Reads the asset registry
	 * and the subscriptions of those scripts/emitters that are loaded; loads nothing.
	 */
	static NIAGARA_API void AddParameterDefinitionsCookDependencies(UE::Cook::FCookEventContext& CookContext, const UObject& Subscriber, TConstArrayView<FParameterDefinitionsSubscription> Subscriptions);
#endif
};
