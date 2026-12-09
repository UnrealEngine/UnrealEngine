// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Delegates/DelegateCombinations.h"
#include "SubsonicEventCollection.h"
#include "SubsonicExecutor.h"
#include "SubsonicHandles.h"
#include "UObject/Object.h"

#include "SubsonicEventCollectionObjects.generated.h"

#define UE_API SUBSONICENGINE_API

enum class EDataValidationResult : uint8;
class FDataValidationContext;

namespace UE::Subsonic
{
	UCLASS(MinimalAPI, BlueprintType)
	class USubsonicEventCollection final : public UObject, public Core::ISubsonicEventCollectionCore
	{
		GENERATED_BODY()

	public:
		UE_API virtual const Core::FSubsonicEventCollectionDefinition& GetDefinition() const override;

#if WITH_EDITOR
		UE_API static FName GetDefinitionPropertyName();
#endif // WITH_EDITOR

		UE_API Core::FCollectionHandle GetHandle() const;

#if WITH_EDITOR
		UE_INTERNAL UE_API virtual Core::FSubsonicEventCollectionDefinition& GetMutableDefinition() override;

		// Each edit of the collection begins here, transacted or not, so every executor gathers again what its actions observe
		// (see Core::FSubsonicExecutor::MarkCollectionsEdited).
		UE_API virtual bool Modify(bool bAlwaysMarkDirty = true) override;
#endif // WITH_EDITOR

		UE_API void SetDefinition(Core::FSubsonicEventCollectionDefinition&& Definition);

		// Adds the Subsonic.CollectionGraph tag listing this collection's local events and inheritance parents.
		UE_API virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;

		// Cycle-tolerant check (does NOT use the asserting effective-ancestor walk): returns true if
		// adding AddingParent as a reference of Child would create an inheritance cycle. Used by the
		// editor reference guard, which runs while a cyclic edge may momentarily exist.
		UE_API static bool WouldCreateCycle(const USubsonicEventCollection& Child, const USubsonicEventCollection& AddingParent);

#if WITH_EDITOR
		// Standard asset-validation hook. Runs the Core validation pass (event / action validators +
		// inheritance-signature checks) and routes Error findings into the validation context.
		UE_API virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;

		// Broadcast on a collection after its inherited content has been re-materialized in response to
		// an ancestor edit (see RefreshInheritedContent). An open editor toolkit subscribes to its own
		// collection's delegate to rebuild views; the argument is the refreshed collection. A collection
		// does NOT fire this for its own local edits -- those drive the owning editor through the normal
		// property-change path -- so a fire always means "an ancestor changed, re-derive inherited rows."
		DECLARE_MULTICAST_DELEGATE_OneParam(FOnAncestorSignatureChanged, const USubsonicEventCollection& /*Refreshed*/);
		UE_API FOnAncestorSignatureChanged& GetOnAncestorSignatureChangedDelegate();

		// Re-resolves stale bindings and re-materializes inherited parameter values onto this collection's
		// local action fields from the current ancestor content, then broadcasts OnAncestorSignatureChanged.
		// Inherited events / parameters are resolved dynamically, but their VALUES are copied onto local
		// actions by FSubsonicEventCollectionDefinition::BindAllParameters, so a child must re-run this
		// whenever an ancestor changes or the child is loaded. Idempotent.
		UE_INTERNAL UE_API void RefreshInheritedContent();

		// Sweeps every loaded USubsonicEventCollection and calls RefreshInheritedContent on each whose
		// effective ancestors include this collection. The ancestor walk is transitive, so one sweep
		// reaches children, grandchildren, and diamond descendants, each exactly once. Editor-only;
		// invoked from this collection's PostEditChangeChainProperty / PostEditUndo.
		UE_INTERNAL UE_API void PropagateChangeToLoadedDescendants();
#endif // WITH_EDITOR

	private:
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		Core::FSubsonicEventCollectionDefinition CollectionDefinition;

		virtual void PostInitProperties() override;
		virtual void PostLoad() override;
		virtual void BeginDestroy() override;

#if WITH_EDITOR
		virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
		virtual void PostEditUndo() override;

		// Syncs the collection's names (see Core::FSubsonicEventCollectionDefinition::SyncAudioHandles) unless cooking.
		virtual void PreSave(FObjectPreSaveContext SaveContext) override;

		// Removes any referenced collection that would create an inheritance cycle, logging a warning
		// for each rejected reference. Returns true if any reference was removed.
		bool RejectCyclicReferences();

		FOnAncestorSignatureChanged OnAncestorSignatureChanged;
#endif // WITH_EDITOR
	};

	// Executor handle for a Subsonic Event Collection.
	UCLASS(MinimalAPI, BlueprintType)
	class USubsonicEventCollectionExecutor final : public UObject
	{
		GENERATED_BODY()

	public:
		virtual void BeginDestroy() override;

		// Clears every parameter set on this executor, so the collection's own values apply again. Returns false if the
		// executor is no longer valid.
		UFUNCTION(BlueprintCallable, Category = "Subsonic", meta = (DisplayName = "Clear All Parameters"))
		UE_API bool ClearAllParameters();

		// Clears one parameter set on this executor, so the collection's own value applies again. Returns false if the
		// executor is no longer valid.
		UFUNCTION(BlueprintCallable, Category = "Subsonic", meta = (DisplayName = "Clear Parameter By Name"))
		UE_API bool ClearParameter(FName ParameterName);

		// Creates a transient executor that is bound to the given collection.
		UE_API static USubsonicEventCollectionExecutor* Create(UObject& Parent, FName Name, const USubsonicEventCollection& InCollection, ::Audio::FDeviceId DeviceId);

		// Executes an event with the given name if it exists.
		// Returns true if event was found and executed, false otherwise.
		//
		// BlueprintInternalUseOnly: callers in Blueprint graphs should use the
		// Execute Subsonic Event K2Node (UK2Node_ExecuteSubsonicEvent), which
		// surfaces a dropdown of the bound Collection's public events and
		// strongly-typed per-parameter pins, then expands into ExecuteEventBP.
		UFUNCTION(BlueprintCallable, BlueprintInternalUseOnly, Category = "Subsonic|Internal", meta = (AutoCreateRefTerm = "Parameters"))
		UE_API bool ExecuteEvent(FName EventName, const FSubsonicParameterStore& Parameters);

		// CustomThunk-driven Blueprint entry point spawned by UK2Node_ExecuteSubsonicEvent.
		// Reads (FName, wildcard) pairs off the BP script stack until the variadic
		// terminator, builds a parameter store from them, overlays Override, and forwards
		// to FSubsonicExecutor::ExecuteEvent. Not callable from native code directly.
		UFUNCTION(BlueprintCallable, BlueprintInternalUseOnly, CustomThunk,
			Category = "Subsonic|Internal",
			meta = (Variadic, AutoCreateRefTerm = "Override"))
		UE_API bool ExecuteEventBP(FName EventName, UPARAM(Ref) const FSubsonicParameterStore& Override);

		DECLARE_FUNCTION(execExecuteEventBP);

		// Returns collection executor is bound to.
		UE_API const USubsonicEventCollection* GetCollection() const;

		// Returns collection executor is bound to and asserts if no collection is set.
		UE_API const USubsonicEventCollection& GetCollectionChecked() const;

		// Returns underlying executor UObject wraps.
		UE_API const Core::FSubsonicExecutor& GetExecutor() const;

		// Returns whether this executor is valid (has a valid ID and is bound to an event collection)
		UE_API bool IsValid() const;

		// Writes the executor-scope parameter store, which overrides the bound collection's parameters
		// for every event this executor fires. Merge overlays the supplied names and leaves the rest
		// untouched; Replace discards the store's current contents first. Returns true if the store was
		// applied, false if the executor is no longer valid. Taken by value so Replace can move rather
		// than copy.
		UFUNCTION(BlueprintCallable, BlueprintInternalUseOnly, Category = "Subsonic|Internal")
		UE_API bool SetParameters(FSubsonicParameterStore Parameters, ESubsonicParameterSetMode Mode = ESubsonicParameterSetMode::Merge);

		// Reads (FName, wildcard) pairs off the Blueprint script stack until the variadic terminator,
		// builds a parameter store from them, overlays Override, and forwards to SetParameters. Not
		// callable from native code directly.
		UFUNCTION(BlueprintCallable, BlueprintInternalUseOnly, CustomThunk,
			Category = "Subsonic|Internal",
			meta = (Variadic, AutoCreateRefTerm = "Override"))
		UE_API bool SetParametersBP(ESubsonicParameterSetMode Mode, UPARAM(Ref) const FSubsonicParameterStore& Override);

		DECLARE_FUNCTION(execSetParametersBP);

		// Unregisters the underlying executor implementation, clearing
		// any state pertaining to the given executor held by data stores
		// and releasing association with the provided collection when created.
		UE_API void Unregister();

	private:
		UPROPERTY(Transient, BlueprintReadOnly, Category = "Subsonic", meta = (AllowPrivateAccess))
		TObjectPtr<const USubsonicEventCollection> Collection;

		TSharedPtr<Core::FSubsonicExecutor> Executor;
	};
} // namespace UE::Subsonic

#undef UE_API // SUBSONICENGINE_API
