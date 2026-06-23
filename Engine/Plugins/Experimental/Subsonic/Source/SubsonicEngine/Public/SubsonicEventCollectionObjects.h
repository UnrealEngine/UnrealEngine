// Copyright Epic Games, Inc. All Rights Reserved.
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
#endif // WITH_EDITOR

		UE_API void SetDefinition(Core::FSubsonicEventCollectionDefinition&& Definition);

		// Cycle-tolerant check (does NOT use the asserting effective-ancestor walk): returns true if
		// adding AddingParent as a reference of Child would create an inheritance cycle. Used by the
		// editor reference guard, which runs while a cyclic edge may momentarily exist.
		UE_API static bool WouldCreateCycle(const USubsonicEventCollection& Child, const USubsonicEventCollection& AddingParent);

#if WITH_EDITOR
		// Standard asset-validation hook. Runs the Core validation pass (event / action validators +
		// inheritance-signature checks) and routes Error findings into the validation context.
		UE_API virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;

		// Broadcast when this collection's authored content (events / parameters / references) changes.
		// Editor toolkits and the K2Node subsystem subscribe to the full effective-ancestor set on
		// demand, so a descendant's view / diagnostics refresh when any ancestor changes. The argument
		// is the collection that changed. The UObject only EXPOSES this delegate -- it does not
		// subscribe to other collections, so there is no cross-collection subscription lifecycle.
		DECLARE_MULTICAST_DELEGATE_OneParam(FOnAncestorSignatureChanged, const USubsonicEventCollection& /*Changed*/);
		UE_API FOnAncestorSignatureChanged& GetOnAncestorSignatureChangedDelegate();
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

		// Creates a transient executor that is bound to the given collection.
		UE_API static USubsonicEventCollectionExecutor* Create(UObject& Parent, FName Name, const USubsonicEventCollection& InCollection, Audio::FDeviceId DeviceId);

		// Executes an event with the given gameplay tag if it exists.
		// Returns true if event was found and executed, false otherwise.
		//
		// BlueprintInternalUseOnly: callers in Blueprint graphs should use the
		// Execute Subsonic Event K2Node (UK2Node_ExecuteSubsonicEvent), which
		// surfaces a dropdown of the bound Collection's public events and
		// strongly-typed per-parameter pins, then expands into ExecuteEventBP.
		UFUNCTION(BlueprintCallable, BlueprintInternalUseOnly, Category = "Subsonic|Internal", meta = (AutoCreateRefTerm = "Parameters"))
		UE_API bool ExecuteEvent(FGameplayTag EventTag, const FSubsonicParameterStore& Parameters);

		// CustomThunk-driven Blueprint entry point spawned by UK2Node_ExecuteSubsonicEvent.
		// Reads (FName, wildcard) pairs off the BP script stack until the variadic
		// terminator, builds a parameter store from them, overlays Override, and forwards
		// to FSubsonicExecutor::ExecuteEvent. Not callable from native code directly.
		UFUNCTION(BlueprintCallable, BlueprintInternalUseOnly, CustomThunk,
			Category = "Subsonic|Internal",
			meta = (Variadic, AutoCreateRefTerm = "Override"))
		UE_API bool ExecuteEventBP(FGameplayTag EventTag, UPARAM(Ref) const FSubsonicParameterStore& Override);

		DECLARE_FUNCTION(execExecuteEventBP);

		// Returns collection executor is bound to.
		UE_API const USubsonicEventCollection* GetCollection() const;

		// Returns collection executor is bound to and asserts if no collection is set.
		UE_API const USubsonicEventCollection& GetCollectionChecked() const;

		// Returns underlying executor UObject wraps.
		UE_API const Core::FSubsonicExecutor& GetExecutor() const;

		// Returns whether this executor is valid (has a valid ID and is bound to an event collection)
		UE_API bool IsValid() const;

		// Unregisters the underlying executor implementation, clearing
		// any state pertaining to the given executor managed by subscribers
		// and releasing association with the provided collection when created.
		UE_API void Unregister();

	private:
		UPROPERTY(Transient, BlueprintReadOnly, Category = "Subsonic", meta = (AllowPrivateAccess))
		TObjectPtr<const USubsonicEventCollection> Collection;

		TSharedPtr<Core::FSubsonicExecutor> Executor;
	};
} // namespace UE::Subsonic

#undef UE_API // SUBSONICENGINE_API
