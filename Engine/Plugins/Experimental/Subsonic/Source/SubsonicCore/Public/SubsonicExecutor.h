// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioDefines.h"
#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "Templates/SharedPointer.h"
#include "Templates/Function.h"
#include "Templates/SharedPointerInternals.h"
#include "Templates/TypeHash.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"


// Forward Declarations
class FProperty;
struct FSubsonicEvent;
struct FSubsonicEventCollectionDefinition;

#define UE_API SUBSONICCORE_API


namespace UE::Subsonic::Core
{
	// A change of a bound value an action observes (see FSubsonicEventActionBase::ObservesBoundValue): the parameter the
	// binding reads, the property path the binding drives, and the key the action gave the path when it said it observes it.
	struct FObservedBindingChange
	{
		FName ParameterName;
		FName PropertyPath;
		uint32 Key = 0;
	};

	/**
	 * Execution object that tracks explicit execution context for any caller of events related to a
	 * given collection. RAII: Create registers with the Subsonic Event Registry and by extension
	 * every data store on the matching audio device, and Unregister (also called by the destructor)
	 * fans the unregistration that makes those data stores release the state they keyed to this
	 * executor. That teardown is the only reliable release point -- dropping the executor without
	 * it leaks sounds and generator sources for the process lifetime.
	 *
	 * The collection is reached through an ICollectionAccessor indirection rather than a raw
	 * pointer, so a UObject-backed asset and a transient native definition present the same
	 * interface.
	 *
	 * SetParameters, ClearParameters and ClearParameter tell each action observing a binding on a Public
	 * collection parameter whose value they change (see FSubsonicEventActionBase::ObservesBoundValue), so
	 * what the action started follows the value while it plays. The executors of one collection share the
	 * table of those bindings: a cooked build gathers it once, as its collection never changes, and the
	 * editor again after an edit that can change it (see MarkCollectionsEdited). A write compares only the
	 * names an action observes, and NotifyCollectionParametersEdited carries an edit of a collection
	 * parameter, Private ones included, to an audition. Event parameters and Private ones never change
	 * under an action that executed, so nothing watches them at runtime.
	 *
	 * ExecuteEvent resolves across the effective set in the editor and against local storage in
	 * cooked builds (where inheritance was already flattened), gates on the event being Public, and
	 * brackets dispatch with the registry's pre/post callbacks.
	 *
	 * Parent is a weak pointer used only where a sound needs a place in the world: the transform it
	 * follows, the world it plays in and the actor it reports as its owner. Actions should not
	 * otherwise reach for it.
	 */
	struct FSubsonicExecutor final : public TSharedFromThis<FSubsonicExecutor>
	{
	private:
		template <typename ObjectType, ESPMode Mode>
		friend class SharedPointerInternals::TIntrusiveReferenceController;

		FSubsonicExecutor();
		FSubsonicExecutor(const FSubsonicExecutor&) = delete;
		FSubsonicExecutor(FSubsonicExecutor&&) = delete;
		FSubsonicExecutor& operator=(const FSubsonicExecutor& InOther) = delete;
		FSubsonicExecutor& operator=(FSubsonicExecutor&& InOther) = delete;

	public:
		~FSubsonicExecutor();

		struct ICollectionAccessor
		{
			virtual ~ICollectionAccessor() = default;

			virtual const FSubsonicEventCollectionDefinition* GetDefinition() const = 0;
			virtual FCollectionHandle GetHandle() const = 0;
		};
		using FCollectionAccessorPtr = TUniquePtr<ICollectionAccessor>;

		UE_API static TSharedRef<FSubsonicExecutor> Create(::Audio::FDeviceId InDeviceId, FCollectionAccessorPtr&& CollectionPtr, UObject* Parent);

		// Executes the named Public event with InParameters as its Event Instance store. The store keeps only the event's own
		// Public parameters, the ones Execute Subsonic Event offers, and the rest is dropped with a warning, so no script passes a
		// value for a Private parameter, which is a constant of authoring.
		UE_API bool ExecuteEvent(FName EventName, const FSubsonicParameterStore& InParameters) const;

		UE_INTERNAL UE_API UObject* GetParent() const;

		UE_API static uint32 GetInvalidId();

		UE_API const FSubsonicEventCollectionDefinition* GetCollection() const;
		UE_API FCollectionHandle GetCollectionHandle() const;
		UE_API ::Audio::FDeviceId GetDeviceId() const;
		UE_API uint32 GetId() const;

		UE_API bool IsValid() const;

		UE_API FString ToString() const;

		UE_API void Unregister();

		// Sets the executor parameter store. It keeps only the collection's Public parameters, its own and its ancestors', the ones
		// Set Collection Parameters offers, and the rest is dropped with a warning, so no script writes a Private parameter, an
		// event's or the collection's, which is a constant of authoring. Each public collection parameter whose value the set
		// changes reaches the actions that observe a binding on it (see FSubsonicEventActionBase::ObservesBoundValue), so what
		// they started follows it. So do ClearParameters and ClearParameter, which bring back the collection's values. A set of
		// the value a parameter holds already reaches no action, and only the names an action observes are compared.
		UE_API void SetParameters(FSubsonicParameterStore NewParameters, ESubsonicParameterSetMode Mode = ESubsonicParameterSetMode::Merge);

		// Empties the executor parameter store.
		UE_API void ClearParameters();

		// Removes one parameter from the executor parameter store. SanitizedBagName must already be in
		// FInstancedPropertyBag's sanitized form.
		UE_API void ClearParameter(FName SanitizedBagName);

		// Returns the top-level executor parameter store.
		UE_API const FSubsonicParameterStore& GetParameters() const;

#if WITH_EDITOR
		// Tells the actions observing a binding on a collection parameter in EditedNames, Public or Private, that an edit changed
		// its authored value, so what an audition started follows the edit. Call it after BindAllParameters, which seeds a
		// Private parameter's value into the properties bound to it (see BindingUtils::SeedBindings). A cooked build has no such
		// edit, and keeps no Private parameter to observe.
		UE_INTERNAL UE_API void NotifyCollectionParametersEdited(TConstArrayView<FName> EditedNames) const;

		// Has every executor gather the bindings its collection's actions observe again at its next write, after an edit that
		// can change them: a binding, an action, an event, a parameter's access or an ancestor. A cooked build has no such edit.
		UE_INTERNAL UE_API static void MarkCollectionsEdited();
#endif // WITH_EDITOR

	private:
		void Register();

		// A binding an action observes on a collection parameter: the action, the property path the binding drives and the
		// key the action gave the path.
		struct FObservedBinding
		{
			FActionHandle Action;
			FName PropertyPath;
			uint32 Key = 0;
		};
		using FObservedBindingMap = TMap<FName, TArray<FObservedBinding>>;

		// The bindings one collection's actions observe on its public parameters, shared by its executors, and the edit revision
		// they were gathered at.
		struct FSharedObservedBindings;

		// Gathers into OutBindings, by the collection parameter each reads, the bindings the collection's actions observe.
		// An event's own parameter is passed anew with each execution, so its bindings are left out, as are those of actions
		// that observe nothing. Only an edit in the editor changes a Private collection parameter, so its bindings are left
		// out too unless bIncludePrivate.
		void GatherObservedBindings(FObservedBindingMap& OutBindings, bool bIncludePrivate) const;

		// The bindings the collection's actions observe on its public parameters, which script sets, as the collection's
		// executors share them: gathered by the first that writes, and again after an edit in the editor.
		const FObservedBindingMap& GetObservedBindings() const;

		// Tells each action observing a binding of Bindings on a parameter in ChangedNames, once, with all its changes. With
		// bReadsPrivateParameters, the context the actions read reads the collection's Private parameters too, as an edit of one
		// in the editor reaches an audition; otherwise it reads them as a cooked build does, which keeps none.
		void NotifyBoundValuesChanged(const FObservedBindingMap& Bindings, TConstArrayView<FName> ChangedNames, bool bReadsPrivateParameters = false) const;

		mutable TSharedPtr<const FSharedObservedBindings> ObservedBindings;

		FCollectionAccessorPtr CollectionAccessor;

		::Audio::FDeviceId DeviceId;

		uint32 ExecutorId = GetInvalidId();

		FSubsonicParameterStore Parameters;

		TWeakObjectPtr<UObject> Parent;
	};

	/**
	 * Per-dispatch carrier assembled by FSubsonicEvent::Execute and threaded to every action in the
	 * event. Holds the ordered parameter stores an action resolves against, plus the UScriptStruct
	 * of the action currently being dispatched, which GetParameter and ResolveParameter need to
	 * find the action's own property.
	 *
	 * A binding reads its parameter through FindBoundParameter, which reads in the editor the
	 * parameter a cooked build reads. A cooked build strips the parameters a cook does not keep (see
	 * FSubsonicParameterStore::IsKeptByCook) from the stores a collection authors, and folds the
	 * collection's ancestors into the collection's own store, which keeps the first parameter of each
	 * name. A cook also moves a binding the event's own stripped parameter drives under a key no
	 * parameter holds (see FSubsonicEvent::MakeCookedCopy). So in the editor FindBoundParameter reads
	 * nothing for a binding the event's own stripped parameter can drive, which leaves the value
	 * seeding copied in, passes over the parameters of the collection's levels a cook strips, and reads
	 * no store past the first parameter of the name it finds in the collection's levels.
	 */
	struct FExecutorContext
	{
		// A parameter a binding reads: its property, and the address of its value in its store.
		struct FBoundParameter
		{
			const FProperty* Property = nullptr;
			const void* ValueAddress = nullptr;
		};

		// Returns the parameter named ParamName a binding reads: the first of ParameterStores whose property CanRead
		// accepts. Empty when there is none, when the event's own Private parameter of the name is one CanRead accepts,
		// or when CanRead refuses the first one the collection's levels hold.
		UE_INTERNAL UE_API FBoundParameter FindBoundParameter(FName ParamName, TFunctionRef<bool(const FProperty&)> CanRead) const;

		// Ordered parameter store pointers, most-specific-first. 8 inline slots avoid a per-dispatch
		// allocation: 4 fixed scopes plus typical ancestor depth.
		TArray<const FSubsonicParameterStore*, TInlineAllocator<8>> ParameterStores;

#if WITH_EDITORONLY_DATA
		// The stores of ParameterStores a collection authors, which hold access levels: the event's own, and the
		// collection's levels, its own and then its ancestors'. The others, such as the executor's, are written at runtime.
		const FSubsonicParameterStore* EventStore = nullptr;
		TArray<const FSubsonicParameterStore*, TInlineAllocator<8>> CollectionStores;
#endif // WITH_EDITORONLY_DATA

		// UScriptStruct of the action currently being dispatched, updated per action.
		const UScriptStruct* ActionScriptStruct = nullptr;
	};

	// Key consisting of executor ID and Audio DeviceId (holds CollectionHandle in builds with logging
	// enabled for debugging). Provides easily readable, hashable key while not providing direct executor 
	// access, enabling data stores to organize data based in hashed executor scope related to execution context.
	struct FExecutorScopeKey
	{
		uint32 ExecutorId = FSubsonicExecutor::GetInvalidId();
		::Audio::FDeviceId DeviceId = INDEX_NONE;

#if !NO_LOGGING
		FCollectionHandle CollectionHandle;
#endif // !NO_LOGGING

		FExecutorScopeKey() = default;
		FExecutorScopeKey(const FSubsonicExecutor& InExecutor)
			: ExecutorId(InExecutor.GetId())
			, DeviceId(InExecutor.GetDeviceId())
#if !NO_LOGGING
			, CollectionHandle(InExecutor.GetCollectionHandle())
#endif // !NO_LOGGING
		{
		}

		friend uint32 GetTypeHash(const FExecutorScopeKey& Key)
		{
			return HashCombineFast(Key.ExecutorId, GetTypeHash(Key.DeviceId));
		}

		friend bool operator==(const FExecutorScopeKey& A, const FExecutorScopeKey& B)
		{
			return A.ExecutorId == B.ExecutorId && A.DeviceId == B.DeviceId;
		}

		FString ToString() const
		{
#if NO_LOGGING
			return FString::Printf(TEXT("ExecId: %u, AudioDevice Id: %u"), ExecutorId, DeviceId);
#else // !NO_LOGGING
			return FString::Printf(TEXT("%s [ExecId: %u, AudioDevice Id: %u]"), *CollectionHandle.ToString(), ExecutorId, DeviceId);
#endif // !NO_LOGGING
		}
	};
} // namespace UE::Subsonic::Core

#undef UE_API // SUBSONICCORE_API
