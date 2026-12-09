// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioDefines.h"
#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "StructUtils/StructView.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicExecutor.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "UObject/Interface.h"
#include "UObject/NameTypes.h"

#include "SubsonicEventCollection.generated.h"

#define UE_API SUBSONICCORE_API

// Forward Declarations
struct FSlateBrush;

namespace UE::Subsonic::Core
{
	// Forward Declarations
	struct FDataStoreHandle;
	struct FSubsonicEvent;
	struct FSubsonicEventActionDefinition;
	struct FSubsonicEventCollectionDefinition;
	class USubsonicEventCollectionCore;

#if WITH_EDITOR
	namespace Validation
	{
		// Forward Declarations
		struct FSubsonicDataValidationContext;
	} // namespace Validation
#endif // WITH_EDITOR

	// Well-known built-in event names. These are plain FName keys into
	// FSubsonicEventCollectionDefinition::Events.
	UE_API extern const FName PlayEventName;
	UE_API extern const FName StopEventName;

	USTRUCT()
	struct FSubsonicEventActionBoundProperties
	{
		GENERATED_BODY()

		// Action-relative, dot-qualified property paths bound to the owning parameter.
		// Each FName is a path produced by BindingUtils::MakePathName (e.g.,
		// "Volume", "Context.Sound", "Context.SourceParameters.Volume"). Path-based
		// keying avoids collisions when a leaf name appears at multiple nesting depths
		// (e.g., top-level "Sound" vs. a "Sound" graph input inside a property bag).
		UPROPERTY()
		TArray<FName> Properties;
	};

	/**
	 * Base for every unit of work an event performs. Subclasses are stored in an event's ordered
	 * ActionCollection as TInstancedStruct, so an action's identity is (collection, event name,
	 * index) and any insert or reorder invalidates the indices after it.
	 *
	 * Subclasses need no registration: the editor discovers them by walking reflection for children
	 * of this type. The USTRUCT DisplayName is what the Add Action menu shows, meta = (Category)
	 * names the group the menu lists it under (a parent's Category applies to a subclass that names
	 * none, and a type with no Category sits at the top level), and meta = (Hidden) keeps a type out
	 * of that menu while leaving already-authored instances working. A new
	 * subclass is a new reflected type, so it requires a full rebuild rather than Live Coding.
	 *
	 * A member that addresses an object a data store owns has the data store's handle type (see SubsonicDataStoreHandle.h),
	 * is named Handle and carries meta = (NoBinding). Execute reads the handle's name with GetAudioHandleName. The editor
	 * offers the member the handles its and any referenced collections declare for that type.
	 *
	 * Value resolution. GetParameter and ResolveParameter consult the context's ordered parameter
	 * stores only when the property carries a binding; without one the action's own UPROPERTY is
	 * authoritative and no store is read. GetParameter returns a pointer directly into bag memory,
	 * so it reads only a parameter of the property's own type, and refuses at compile time a
	 * float, double or soft object DataType, which a parameter of another width or kind can drive.
	 * A complete miss -- neither a binding nor a resolvable UPROPERTY -- fires ensureAlwaysMsgf,
	 * which is what catches a renamed property whose Execute body still names the old one.
	 *
	 * ResolveParameter is the read for value properties: it returns a copy rather than a pointer
	 * that can be null, and reads every binding through BindingUtils::CopyBoundParameter, which
	 * takes the first parameter of the binding's name the binding gate lets drive the property and
	 * converts it. So a Double bag entry -- what Blueprint produces for a float pin -- drives a float
	 * property, and an object parameter a soft object one, at the top level as within a UStruct.
	 * When DataType is a USTRUCT it overlays sub-bindings, resolving any binding whose stored path
	 * is nested under the requested property against the returned copy, outermost first, so the
	 * binding nearest a value sets it: a field's own binding overrides one on the struct that holds
	 * it, as a binding nested anywhere overrides the requested property's own.
	 *
	 * Execute is const. An action needing run-time mutable state should keep it in a data store
	 * rather than reaching for mutable; see SubsonicDataStoreBase.h.
	 *
	 * An action whose work outlives Execute, such as a sound that plays on, can follow a bound value that
	 * changes afterward: ObservesBoundValue names the bindings it follows, and OnBoundValuesChanged hears
	 * of their changes, which only a Public collection parameter has at runtime (see
	 * FSubsonicExecutor::SetParameters). Each action decides what its use takes live.
	 */
	USTRUCT(MinimalAPI, BlueprintType, meta = (Abstract, Hidden))
	struct FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventActionBase() = default;

		UE_INTERNAL UE_API const TMap<FName, FSubsonicEventActionBoundProperties>& GetBindings() const;

#if WITH_EDITOR
		UE_INTERNAL UE_API static FName GetBindingsParameterName();

		// Computes a reasonable default base identifiable name from the provided owning event handle.
		UE_API static FName GenerateDefaultBaseIdentifier(const FEventHandle& OwnerHandle);

		// Returns display info that is custom to the given action instance to be shown
		// adjacent to the action, for example, in the Subsonic Event Editor action tree.
		// The row header shows handle members, and the members GetHeaderFormat names, in widgets of their own, so
		// this leaves them out.
		UE_API virtual FText GetDisplayInfo() const;

		// The sentence the action's row header reads as, e.g. "{Type} of {Handle} to {Modifier.Attenuation}". {Type} places
		// the action's type picker, and any other argument a member, by its action-relative path (see
		// BindingUtils::MakePathName): a handle member shows its handle selector, and an object member, or a set
		// of objects, an asset picker. Name members the sentence leaves out follow it. Empty text reads as the type alone,
		// which the base implementation returns.
		virtual FText GetHeaderFormat() const { return FText::GetEmpty(); }

		// Returns an optional custom icon to display in the action row, or nullptr for none.
		UE_API virtual const FSlateBrush* GetEditorIcon() const;

		// Initializes default property names on a newly created action config.
		// Computes a base name from context, then delegates to the virtual InitializeDefaultName.
		// The editor does not call it for an action with a handle member: the user names those.
		UE_API static void InitializeDefaultActionName(TInstancedStruct<FSubsonicEventActionBase>& ActionConfig, const FEventHandle& OwnerHandle);

		// Virtual hook for per-action-type customization of default property names.
		// Called by InitializeDefaultActionName with the computed base name.
		// Base implementation sets the first FNameProperty named "Name" to BaseName if it is unset.
		UE_API virtual void InitializeDefaultName(const UScriptStruct* ActionStruct, FName BaseName);

		// Per-action self-validation. Overrides emit findings describing configuration problems with
		// this action (e.g. a required asset is unset); the pass fills in the owning event name and
		// this action's index where an override left them unset (see SubsonicValidation.h). Definition
		// is the collection being validated, for rules that compare actions across its effective events.
		// Base implementation is a no-op.
		virtual void IsDataValid(const FSubsonicEventCollectionDefinition& Definition, const FSubsonicEvent& OwningEvent, int32 ActionIndex, TArray<Validation::FSubsonicDataValidationContext>& OutValidationContext) const { }

		// Whether the Inspector shows the member property PropertyName. Override to hide a member that
		// applies only to some configurations of the action, such as a parameter set for one kind of
		// Sound. A member marked ShowOnlyInnerProperties is asked about once for every field it flattens
		// into the Inspector. Evaluated per frame. Base implementation shows every member.
		virtual bool IsPropertyVisible(FName PropertyName) const { return true; }

		// Per-action fixup hook, invoked on load and after a paste. Override to rebuild transient
		// state derived from referenced assets (e.g. parameter interface metadata sourced from a
		// USoundWave field). Base implementation is a no-op.
		virtual void OnPostLoad() { }

		// Per-action edit hook, invoked by the collection editor after each edit to this action made in the Inspector
		// or on the event card, inside that edit's transaction. Undo / redo does not call it. bInIsInteractive is true
		// for each step of a gesture such as a slider drag; a non-interactive call follows when it commits. InHandle
		// addresses this action, e.g. to find what it is playing. InOuter is the collection object, the outer for any
		// subobject the action creates; null when the caller doesn't have it. Return true after changing what the action's
		// rows are built from (e.g. adding or removing parameter entries); the editor then rebinds parameters, propagates to
		// loaded descendants and rebuilds the rows. Base implementation does nothing.
		virtual bool OnPostEditChange(const FActionHandle& InHandle, bool bInIsInteractive, UObject* InOuter = nullptr) { return false; }

		// Invoked by the collection editor on each action an edit copies, inside its transaction. InCopiedActions holds every action
		// that edit copied. InOuter is the collection object they were copied into; null when the caller doesn't have it. Base
		// implementation does nothing.
		virtual void OnPostDuplicate(TConstArrayView<FSubsonicEventActionDefinition*> InCopiedActions, UObject* InOuter = nullptr) { }
#endif // WITH_EDITOR

	public:
		// Returns the parameter name that the given action property path is currently bound to,
		// or NAME_None if unbound. PropertyPath is an action-relative, dot-qualified FName
		// produced by BindingUtils::MakePathName (e.g., "Context.Sound").
		UE_API FName GetBoundParameterForProperty(FName PropertyPath) const;

		// The name of the handle the member at MemberPath binds to (see SubsonicDataStoreHandle.h): the key its data store
		// holds the addressed object under. NAME_None when the member has no handle.
		UE_API FName GetAudioHandleName(FName MemberPath) const;

		// Whether the action follows the value bound at PropertyPath as it changes after the action executed. At runtime only a
		// binding on a public collection parameter can change then, as script sets the parameter on an executor (see
		// FSubsonicExecutor::SetParameters): an event's own parameter is passed anew with each execution, and a Private one is
		// never set, as a cook strips it once seeding has copied its value into the properties bound to it. In the editor, an
		// edit of a collection parameter's value, Private ones included, also reaches the action, so an audition follows it
		// (see FSubsonicExecutor::NotifyCollectionParametersEdited). An action whose work outlives its execution, such as a
		// playing sound, returns true for the values that work can still take, and OnBoundValuesChanged then hears of them.
		// OutKey takes a value of the action's own, such as what the path sets, which comes back with each change of the
		// binding, so the action need not read the path again. Asked once per binding as the executors of a collection
		// gather the bindings they watch, so it should not read state that changes. False by default, as an action that
		// finishes as it executes has nothing left to update.
		virtual bool ObservesBoundValue(FName PropertyPath, uint32& OutKey) const { return false; }

		// Called on the game thread when collection parameters that bindings of the action read change on InExecutor, with a
		// change for each binding ObservesBoundValue took: the parameter, the property path and its key. InContext reads the
		// parameters as they now stand at the collection's levels, the executor's and then the collection's, with no event's,
		// so a value an execution read from its event stays as that execution read it. InHandle is the action, as Execute
		// receives it, and this is the instance that executed.
		virtual void OnBoundValuesChanged(const FSubsonicExecutor& InExecutor, const FActionHandle& InHandle, const FExecutorContext& InContext, TConstArrayView<FObservedBindingChange> Changes) const { }

#if WITH_EDITOR
		// Binds the handle member at MemberPath to Name, stored as a parameter bag key, or unbinds it for NAME_None.
		// The collection's next SyncAudioHandles declares a handle no entry holds yet.
		UE_API void SetAudioHandleName(FName MemberPath, FName Name);

		// Binds an action property to a named parameter, replacing any previous binding for that
		// property path. PropertyPath is action-relative and dot-qualified (see GetBoundParameterForProperty).
		UE_API void AddPropertyBinding(FName ParameterName, FName PropertyPath);

		// Removes all property bindings associated with the parameter of the given name.
		// Returns true if binding was found and removed, false if not.
		UE_API bool RemoveAllPropertyBindingsToParameter(FName ParameterName);

		// Removes any binding for the given action property path.
		UE_API void RemovePropertyBinding(FName PropertyPath);
#endif // WITH_EDITOR

	protected:
		virtual void Execute(const FSubsonicExecutor& InExecutor, const FActionHandle& InHandle, const FExecutorContext& InContext) const { }

		// Gets pointer to a named parameter of the requested DataType for the action currently executing.
		// Returns nullptr and ensures if no compatible parameter is found anywhere. Type compatibility
		// matches BindingUtils::IsPropertyCompatibleWithType.
		template <typename DataType>
		const DataType* GetParameter(const FExecutorContext& InContext, FName PropertyName) const
		{
			// A pointer into the parameter's own memory cannot hold the value a parameter of another width or kind converts to.
			static_assert(!std::is_floating_point_v<DataType> && !BindingUtils::TIsSoftObjectPtr<DataType>::Value,
				"GetParameter cannot read a property the binding gate lets a parameter of another type drive; read it through ResolveParameter.");

			const DataType* ParameterValue = nullptr;

			// Map the action's PropertyName to its bound Subsonic parameter name (if any). Without
			// a binding, store entries are not consulted at all -- the action's UPROPERTY value
			// is authoritative.
			const FName BoundParamName = GetBoundParameterForProperty(PropertyName);
			if (!BoundParamName.IsNone())
			{
				ParameterValue = static_cast<const DataType*>(InContext.FindBoundParameter(BoundParamName, [](const FProperty& Property)
				{
					return BindingUtils::IsPropertyCompatibleWithType<DataType>(&Property);
				}).ValueAddress);
			}

			if (!ParameterValue && InContext.ActionScriptStruct)
			{
				const BindingUtils::FResolvedActionProperty Resolved = BindingUtils::ResolvePropertyByPath(this, InContext.ActionScriptStruct, PropertyName);

				if (Resolved.Property && BindingUtils::IsPropertyCompatibleWithType<DataType>(Resolved.Property))
				{
					ParameterValue = static_cast<const DataType*>(Resolved.ValueAddress);
				}
			}

			ensureAlwaysMsgf(ParameterValue, TEXT("No parameter '%s' of compatible type found on action"), *PropertyName.ToString());
			return ParameterValue;
		}

		// Returns a value copy of the parameter at PropertyName, with all applicable sub-bound data applied, outermost first,
		// so the binding nearest a value sets it. A nested binding that reads nothing, a constant, leaves its field the
		// action's own value, which seeding set. Ensures, and returns a default DataType with the sub-bound data applied,
		// when PropertyName names no property of DataType.
		template <typename DataType>
		DataType ResolveParameter(const FExecutorContext& InContext, FName PropertyName) const
		{
			DataType Result { };

			// The authored value, then the one PropertyName's own binding reads, converted to the property's type.
			const BindingUtils::FResolvedActionProperty Resolved = BindingUtils::ResolvePropertyByPath(this, InContext.ActionScriptStruct, PropertyName);
			if (ensureAlwaysMsgf(Resolved.Property && Resolved.ValueAddress && BindingUtils::IsPropertyCompatibleWithType<DataType>(Resolved.Property),
				TEXT("No parameter '%s' of compatible type found on action"), *PropertyName.ToString()))
			{
				Result = *static_cast<const DataType*>(Resolved.ValueAddress);

				const FName BoundParamName = GetBoundParameterForProperty(PropertyName);
				if (!BoundParamName.IsNone())
				{
					BindingUtils::CopyBoundParameter(InContext, BoundParamName, *Resolved.Property, &Result);
				}
			}

			if constexpr (requires { DataType::StaticStruct(); })
			{
				// Overlay any inner bindings whose target path is nested under PropertyName
				// (e.g. "Context.SourceParameters.Parameters.Volume" while resolving "Context.SourceParameters").
				// The stored binding paths are action-relative, but resolution here happens against
				// &Result (a DataType copy whose root corresponds to PropertyName on the action);
				// strip the "PropertyName." prefix from each binding path so the remainder is the
				// path relative to DataType, then resolve unambiguously via ResolvePropertyByPath.
				// Bindings outside the prefix target sibling fields and don't apply to this copy.
				//
				// A binding on PropertyName itself was already applied by the top-level read above and
				// needs no special case here -- it lacks the trailing '.' the prefix test requires.
				// Excluding it by parameter name instead would be wrong: one parameter can hold both
				// a top-level and a nested path, and that would drop the nested overlay.
				TStringBuilder<256> PrefixBuilder;
				PropertyName.ToString(PrefixBuilder);
				PrefixBuilder.AppendChar(TEXT('.'));
				const FStringView Prefix(PrefixBuilder);

				// Applied outermost first (see BindingUtils::GetPathDepth), so the binding nearest a value sets
				// it: one on a struct copies the whole struct, and one on a field inside it then overlays that field. In
				// binding-map order the struct's copy could land last and undo the field's. Each path resolves against the
				// copy only as its turn comes, after any copy of what holds it, which can move the memory it names.
				struct FNestedBinding
				{
					FName ParamName;
					FName SubPath;
					int32 Depth = 0;
				};
				TArray<FNestedBinding, TInlineAllocator<8>> NestedBindings;
				for (const TPair<FName, FSubsonicEventActionBoundProperties>& BindingPair : Bindings)
				{
					for (const FName& BoundPropPath : BindingPair.Value.Properties)
					{
						TStringBuilder<256> PathBuilder;
						BoundPropPath.ToString(PathBuilder);
						const FStringView PathView(PathBuilder);
						if (!PathView.StartsWith(Prefix))
						{
							continue; // binding targets a sibling field; not relevant to this DataType
						}

						const FStringView SubPathView = PathView.RightChop(Prefix.Len());
						NestedBindings.Add(FNestedBinding{ BindingPair.Key, FName(SubPathView), BindingUtils::GetPathDepth(SubPathView) });
					}
				}
				NestedBindings.Sort([](const FNestedBinding& A, const FNestedBinding& B) { return A.Depth < B.Depth; });

				for (const FNestedBinding& NestedBinding : NestedBindings)
				{
					const BindingUtils::FResolvedActionProperty SubResolved = BindingUtils::ResolvePropertyByPath(&Result, DataType::StaticStruct(), NestedBinding.SubPath);
					if (!SubResolved.Property || !SubResolved.ValueAddress)
					{
						continue;
					}

					// If the binding reads nothing, then the field takes the action's own value, which seeding set, as an unread
					// binding on PropertyName leaves it, rather than what a binding on a struct holding it copied. A binding reads
					// nothing when it is a constant: one on a parameter a cook strips, or one a cook moved under
					// BindingUtils::GetConstantBindingName.
					void* SubAddress = const_cast<void*>(SubResolved.ValueAddress);
					if (!BindingUtils::CopyBoundParameter(InContext, NestedBinding.ParamName, *SubResolved.Property, SubAddress) && Resolved.ValueAddress)
					{
						const BindingUtils::FResolvedActionProperty Authored = BindingUtils::ResolvePropertyByPath(Resolved.ValueAddress, DataType::StaticStruct(), NestedBinding.SubPath);
						if (Authored.Property && Authored.ValueAddress)
						{
							BindingUtils::CopyCompatibleValue(Authored.Property, Authored.ValueAddress, SubResolved.Property, SubAddress);
						}
					}
				}
			}

			return Result;
		}

		// Map of Subsonic parameter name -> action property path(s) bound to it. Each path is
		// an action-relative, dot-qualified FName produced by BindingUtils::MakePathName (e.g.,
		// "Context.Sound" for a nested field, "Volume" for a top-level UPROPERTY).
		UPROPERTY()
		TMap<FName, FSubsonicEventActionBoundProperties> Bindings;

		friend struct FSubsonicEvent;
	};

	// Action definition iteratively executed per Subsonic event.
	USTRUCT(MinimalAPI, BlueprintType)
	struct FSubsonicEventActionDefinition
	{
		GENERATED_BODY()

		UE_API const TInstancedStruct<FSubsonicEventActionBase>& GetAction() const;

		UE_API bool IsEnabled() const;

#if WITH_EDITOR
		UE_API void SetAction(TInstancedStruct<FSubsonicEventActionBase> NewAction);

		UE_INTERNAL UE_API void SetEnabled(bool bInEnabled);

		// Returns a mutable pointer to the underlying action base, or nullptr if no action is set.
		UE_INTERNAL UE_API FSubsonicEventActionBase* GetMutableActionBase();
#endif // WITH_EDITOR

	private:
		friend struct FSubsonicEvent;

		UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Actions", meta = (AllowPrivateAccess))
		TInstancedStruct<FSubsonicEventActionBase> Action;

		// Whether this action executes. Defaults to enabled; disabled actions are skipped.
		UPROPERTY()
		bool bEnabled = true;
	};

	USTRUCT(MinimalAPI, BlueprintType)
	struct FSubsonicEvent
	{
		GENERATED_BODY()

		virtual ~FSubsonicEvent() = default;

#if WITH_EDITOR
		UE_INTERNAL UE_API static FName GetActionCollectionPropertyName();
		UE_INTERNAL UE_API static FName GetParametersPropertyName();
#endif // WITH_EDITOR

		UE_API const TArray<FSubsonicEventActionDefinition>& GetActionCollection() const;

		UE_API const FSubsonicParameterStore& GetParameters() const;

		UE_API ESubsonicMemberAccess GetAccess() const;

		// Saves a cooked copy when cooking (see MakeCookedCopy). Other archives use tagged-property serialization.
		UE_API bool Serialize(FArchive& Ar);

#if WITH_EDITOR
		UE_API const FText& GetDescription() const;
		UE_INTERNAL UE_API TArray<FSubsonicEventActionDefinition>& GetMutableActionCollection();
		UE_INTERNAL UE_API FSubsonicParameterStore& GetMutableParameters();
		UE_INTERNAL UE_API void SetAccess(ESubsonicMemberAccess InAccess);
		UE_INTERNAL UE_API void SetDescription(const FText& InDescription);

		// A copy of the event as a cook saves it: its parameters as a cook saves them, the ones a cook keeps only (see
		// FSubsonicParameterStore::MakeCookedCopy), and each binding that one of its own parameters a cook strips drives
		// (see BindingUtils::FindEventBindingSource) moved under BindingUtils::GetConstantBindingName, so that it reads
		// nothing and the value seeding copied in plays. If the binding kept its parameter's name, then a collection
		// parameter of that name would replace the value at runtime, since a cooked build strips the event's own one and
		// reads a binding by name. The path stays bound, so a binding on what holds it still leaves it alone.
		UE_INTERNAL UE_API FSubsonicEvent MakeCookedCopy() const;
#endif // WITH_EDITOR

	private:
		friend struct FSubsonicEventCollectionDefinition;
		friend struct FSubsonicExecutor;

#if WITH_EDITOR
		// Copies into each value this event's actions bind the value of the parameter its binding reads, the event's own,
		// Definition's or an ancestor's, outermost first (see BindingUtils::SeedBindings).
		UE_INTERNAL void BindParameters(const FSubsonicEventCollectionDefinition& Definition);
		UE_INTERNAL void UnbindParameter(FName Name);
#endif // WITH_EDITOR

	private:
		// Iterates the event's enabled actions. Asserts if the provided executor and handle have
		// mismatched collection contexts.
		UE_INTERNAL void Execute(const FSubsonicExecutor& InExecutor, const FEventHandle& InHandle, const FSubsonicParameterStore& InParameters) const;

		UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Event", meta = (AllowPrivateAccess))
		ESubsonicMemberAccess Access = ESubsonicMemberAccess::Public;

		UPROPERTY(EditAnywhere, Category = "Event")
		FSubsonicParameterStore Parameters;

		UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Actions", meta = (AllowPrivateAccess))
		TArray<FSubsonicEventActionDefinition> ActionCollection;

#if WITH_EDITORONLY_DATA
		// Author-facing documentation for this event.
		UPROPERTY(EditAnywhere, Category = "Event", meta = (AllowPrivateAccess, MultiLine = true))
		FText Description;
#endif // WITH_EDITORONLY_DATA
	};

	// Core implementation of collection split out to support non-UObject
	// interface implementation of collection references without GC-managed
	// lifetime.
	UINTERFACE(MinimalAPI, NotBlueprintType, meta = (CannotImplementInterfaceInBlueprint))
	class USubsonicEventCollectionCore : public UInterface
	{
		GENERATED_BODY()

	};

	class ISubsonicEventCollectionCore : public IInterface
	{
		GENERATED_BODY()

	public:
#if WITH_EDITOR
		virtual FSubsonicEventCollectionDefinition& GetMutableDefinition()= 0;
#endif // WITH_EDITOR

		virtual const FSubsonicEventCollectionDefinition& GetDefinition() const = 0;
	};

#if WITH_EDITORONLY_DATA
	// Editor-only provenance for an entry yielded by the ForEachEffective* iterators. Identifies
	// the collection that authored the entry so editor UI can show "(inherited from X)". Only the
	// stable CollectionId is carried; the editor resolves the display name from the reference object.
	struct FEventCollectionAncestorMetadata
	{
		uint32 CollectionId = INDEX_NONE;
	};

	// Editor-only, per-event options stored alongside (not inside) a definition's keyed Events map,
	// associated to an event by EventName.
	USTRUCT()
	struct FSubsonicEditorEventMetadata
	{
		GENERATED_BODY()

		// Identifies which event in the owning definition's Events map this metadata applies to.
		UPROPERTY()
		FName EventName;

		// If true, execute this event as soon as an audition executor is created.
		UPROPERTY()
		bool bAutoAudition = false;
	};

	// How the Content Browser previews a collection: the event its play button plays, and when that preview stops by itself.
	USTRUCT()
	struct FSubsonicBrowserPreviewSettings
	{
		GENERATED_BODY()

		// The public event the preview plays. None hides the Content Browser's play button.
		UPROPERTY()
		FName EventName;

		// Whether the preview stops by itself after Timeout seconds. Without it, the preview plays until stopped, as a
		// looping sound wave does.
		UPROPERTY()
		bool bEnableTimeout = false;

		// How long the preview plays before it stops, while bEnableTimeout is set. Zero never stops it.
		UPROPERTY(meta = (ClampMin = "0.0", Units = "s"))
		float Timeout = 0.0f;
	};
#endif // WITH_EDITORONLY_DATA

	// A collection's events, its parameters, and the collections it inherits from.
	//~ The authored surface of one collection: named events, a collection-scope parameter store, and
	//~ references to parent collections.
	//~
	//~ Identity is CollectionId, a process-unique uint32 assigned at initialization and independent
	//~ of any UObject, which is what lets a definition be created and executed without a UObject
	//~ wrapper (see Create). Because that id is registered, the type is move-only -- copying one
	//~ would duplicate it.
	//~
	//~ Events are a TMap keyed by name, so they carry no authored order and a rename is a map
	//~ re-key. A Private event is fully editable and appears in the editor, but every dispatch path
	//~ routes through FSubsonicExecutor::ExecuteEvent, which refuses it -- including the delay-event
	//~ action inside its own collection.
	//~
	//~ Inheritance. A child stores only its own local entries; inherited events and parameters are
	//~ never copied in at author time. The "effective" surface is the union of local and inherited,
	//~ resolved depth-first leftmost-first and deduplicated by CollectionId, with a local entry
	//~ shadowing an inherited one of the same name. GetEffectiveAncestors is rebuilt per call and
	//~ returned by value: the pointers are valid only for the consuming expression, kept alive by
	//~ the hard references during the walk, so there is no cache to keep fresh or to dangle across
	//~ GC or undo.
	//~
	//~ Two derived forms are materialized rather than live. In the editor, BindAllParameters copies
	//~ bound parameter values onto local action fields -- what the details panel shows and what is
	//~ saved -- and re-runs at load and across every loaded descendant when an ancestor changes. In
	//~ cooked builds FlattenInheritedContentForRuntime folds inherited events and Public collection
	//~ parameters into local storage once at PostLoad, after which the ancestor walk is empty and the
	//~ executor resolves against local storage alone.
	//~
	//~ Cycles are forbidden. BuildEffectiveAncestors asserts on a true cycle and dedups diamonds;
	//~ reaching that assert means a reference was built without the editor's cycle guard.
	USTRUCT(MinimalAPI, BlueprintType)
	struct FSubsonicEventCollectionDefinition final
	{
		GENERATED_BODY()

		// Generates empty, invalid event collection. Required to be public
		// to support UObject reflection. To produce a valid definition natively
		// without UObject support, call static Create function below.
		FSubsonicEventCollectionDefinition() = default;

		FSubsonicEventCollectionDefinition(FSubsonicEventCollectionDefinition&& Definition);
		FSubsonicEventCollectionDefinition(const FSubsonicEventCollectionDefinition& Definition) = delete;

		UE_API FSubsonicEventCollectionDefinition& operator=(FSubsonicEventCollectionDefinition&& Definition);
		FSubsonicEventCollectionDefinition& operator=(const FSubsonicEventCollectionDefinition& Definition) = delete;

		UE_API ~FSubsonicEventCollectionDefinition();

		// Create a collection definition with a valid transient Id for tracking
		// within the Subsonic System. Used to create and register definitions
		// outside of UObject reflection.
		static FSubsonicEventCollectionDefinition Create(FName Name, TMap<FName, FSubsonicEvent> InEvents, ::Audio::FDeviceId DeviceId);

#if WITH_EDITOR
		// Adds action to event with handle if it exists. If insert index set to less than 0 (default), adds to end of collection array.
		UE_INTERNAL UE_API FSubsonicEventActionDefinition* AddAction(const FEventHandle& InHandle, int32 InsertIndex = INDEX_NONE);

		// Adds event with given name if it does not yet exist. Returns pointer to new event if added, null if none added.
		UE_INTERNAL UE_API FSubsonicEvent* AddEvent(FName InName = NAME_None, FSubsonicEvent NewEvent = {});
#endif // WITH_EDITOR

		// Assigns a universal CollectionId to the given collection.
		UE_INTERNAL UE_API void AssignId();

#if WITH_EDITOR
		// Clears all actions under the given event
		UE_INTERNAL UE_API bool ClearActions(const FEventHandle& InHandle);

		// Removes all events in the given collection. A preview event that no longer resolves is cleared (see
		// ClearStaleBrowserPreviewEvent).
		UE_INTERNAL UE_API void ClearEvents();

		// Returns true if the collection store, or the named event's store, defines ParameterName.
		UE_INTERNAL UE_API bool ContainsBinding(FName EventName, FName ParameterName) const;

		// Fired when a structural parameter change creates stale editor bindings.
		// The handler should show appropriate UI and return the desired response.
		// If unbound, stale bindings are removed automatically.
		UE_INTERNAL UE_API BindingUtils::FOnStaleBindingsDetected& GetOnStaleBindingsDetectedDelegate();
#endif // WITH_EDITOR

		UE_API bool ContainsEvent(FName Name) const;
		UE_API bool ContainsEvent(const FEventHandle& InHandle) const;

		// Returns pointer to action at handle if it exists
		UE_API const FSubsonicEventActionDefinition* FindAction(const FActionHandle& InHandle) const;

		// Returns event with the given name.
		UE_API const FSubsonicEvent* FindEvent(FName Name) const;
		UE_API const FSubsonicEvent* FindEvent(const FEventHandle& InHandle) const;

#if WITH_EDITOR
		// Returns pointer to action at handle if it exists
		UE_INTERNAL UE_API FSubsonicEventActionDefinition* FindMutableAction(const FActionHandle& InHandle);

		// Returns mutable pointer to event at handle if it exists
		UE_INTERNAL UE_API FSubsonicEvent* FindMutableEvent(const FEventHandle& InHandle);
#endif // WITH_EDITOR

		UE_API uint32 GetCollectionId() const;

		UE_API const TMap<FName, FSubsonicEvent>& GetEvents() const;

		// Returns Id of invalid (default constructed or unregistered/reset collection).
		UE_API static uint32 GetInvalidId();

#if WITH_EDITOR
		UE_API static FName GetEventsPropertyName();
		UE_API static FName GetParametersPropertyName();

		// Mutable accessor for editor-side bulk operations that need to walk every action across
		// every event (e.g. seeding default SourceParameter signatures on newly added Play actions).
		// Gated to editor so cooked content can't reach through it.
		UE_INTERNAL UE_API TMap<FName, FSubsonicEvent>& GetMutableEvents();

		// Mutable accessor for the local collection parameter store, for editor-side operations such
		// as overriding an inherited parameter into local storage or reverting one. Editor-gated.
		UE_INTERNAL UE_API FSubsonicParameterStore& GetMutableParameters();
#endif // WITH_EDITOR

		UE_API const FSubsonicParameterStore& GetParameters() const;

		// --- Inheritance / effective views ------------------------------------------------------

		// Depth-first, leftmost-first list of all transitive ancestors, deduplicated by CollectionId.
		// Built fresh per call and empty in cooked builds; the pointers are valid only for the
		// consuming expression.
		UE_API TArray<const FSubsonicEventCollectionDefinition*> GetEffectiveAncestors() const;

		// Resolves an event by name across the effective set: the local override if present, else
		// the leftmost ancestor that defines the name. Returns nullptr if none.
		UE_API const FSubsonicEvent* FindEffectiveEvent(FName EventName) const;

		// Visits each handle of exactly HandleType the effective collection declares (see SubsonicDataStoreHandle.h), by
		// name: local handles first, then inherited ones, and an entry of any type shadows an inherited entry of the same
		// name. Cooked builds fold inherited handles in at load, so every handle visits as local there.
		UE_API void ForEachAudioHandle(const UScriptStruct& HandleType, TFunctionRef<void(FName /*Name*/, const FDataStoreHandle& /*Value*/, bool /*bIsInherited*/)> Func) const;

		// Folds all inherited events / parameters into local Events / Parameters for runtime
		// self-containment. Cooked builds call this once at PostLoad; the editor does not. With
		// editor-only data, a folded parameter keeps its access, so a caller can read the flattened
		// collection as a cooked build reads it.
		UE_API void FlattenInheritedContentForRuntime();

#if WITH_EDITOR
		// Editor-reachable enumeration of the reference UObjects (not their definitions), so the
		// owning UObject / editor toolkits can reach ancestor change delegates. Skips null entries.
		UE_INTERNAL UE_API void IterateReferencedCollectionObjects(TFunctionRef<void(UObject&)> Func) const;

		// Appends a parent reference. Does NOT cycle-check -- the editor guard in
		// USubsonicEventCollection::PostEditChangeChainProperty does. For programmatic setup (tooling, tests).
		UE_INTERNAL UE_API void AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore> Reference);

		// Removes any direct reference resolving to the given CollectionId. Used by the editor cycle
		// guard to revert a rejected reference edit. Returns true if any reference was removed.
		UE_INTERNAL UE_API bool RemoveReferencedCollectionById(uint32 ReferencedCollectionId);

		UE_API static FName GetCollectionReferencesPropertyName();

		// Returns the reference UObject (a USubsonicEventCollection) that authored the effective event
		// for EventName -- depth-first leftmost across the reference graph -- or nullptr if the name is
		// local or unresolved. Lets the editor bind disabled property handles into the authoring asset
		// when an inherited event / action is selected.
		UE_INTERNAL UE_API UObject* FindEffectiveEventSourceObject(FName EventName) const;

		// Resolves a collection-level parameter by name across the effective set: the local store if it
		// defines Name, else the leftmost ancestor that does. Returns the descriptor and sets
		// OutSourceStore to the owning store, or nullptr (OutSourceStore cleared) if no collection-level
		// store defines it. Event-level parameters are intentionally NOT consulted -- callers that need
		// event precedence check the event store first. Editor-only (the ancestor walk is empty in cooked).
		UE_INTERNAL UE_API const FPropertyBagPropertyDesc* FindEffectiveCollectionParameterDesc(FName Name, const FSubsonicParameterStore*& OutSourceStore) const;
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
		// Visits every effective event (local + inherited). bIsInherited is true when the name is not
		// present in local Events. Source names the authoring collection.
		UE_API void ForEachEffectiveEvent(TFunctionRef<void(FName /*EventName*/, const FSubsonicEvent& /*Event*/, bool /*bIsInherited*/, const FEventCollectionAncestorMetadata& /*Source*/)> Func) const;

		// Visits every effective collection parameter (local + inherited), Public and Private alike.
		UE_API void ForEachEffectiveParameter(TFunctionRef<void(const FPropertyBagPropertyDesc& /*Desc*/, ESubsonicMemberAccess /*Access*/, bool /*bIsInherited*/, const FEventCollectionAncestorMetadata& /*Source*/)> Func) const;

		// Visits the full parameter set (Public + Private) of the effective event resolved for
		// EventName -- the same set the authoring collection sees for its own copy.
		UE_API void ForEachEffectiveEventParameter(FName EventName, TFunctionRef<void(const FPropertyBagPropertyDesc& /*Desc*/, ESubsonicMemberAccess /*Access*/, bool /*bIsInherited*/, const FEventCollectionAncestorMetadata& /*Source*/)> Func) const;

		// Per-event auto-audition, backed by the EventMetadata sidecar. Auto-audition is a per-collection
		// editor preview preference keyed by name, so GetAutoAudition reads this collection's own sidecar
		// for local and inherited events alike (a child can toggle audition on an inherited row without
		// overriding it). Private events always read false (the option is meaningless for them).
		// SetAutoAudition find-or-adds the local entry and prunes it when it returns to the default state.
		UE_API bool GetAutoAudition(FName EventName) const;
		UE_INTERNAL UE_API void SetAutoAudition(FName EventName, bool bInAutoAudition);

		// The Content Browser's preview of the collection, saved with it.
		UE_API const FSubsonicBrowserPreviewSettings& GetBrowserPreviewSettings() const;
		UE_INTERNAL UE_API void SetBrowserPreviewSettings(const FSubsonicBrowserPreviewSettings& InSettings);

		// Whether the Content Browser's preview can play EventName: a public event of the effective set.
		UE_API bool CanBrowserPreviewEvent(FName EventName) const;

		// Clears the preview event once the effective set no longer holds it as a public event, as after the event is
		// deleted or made private. Returns whether it cleared it.
		UE_INTERNAL UE_API bool ClearStaleBrowserPreviewEvent();
#endif // WITH_EDITORONLY_DATA

		UE_API bool IsValid() const;

#if WITH_EDITOR
		UE_INTERNAL UE_API void IterateMutableReferencedCollections(TFunctionRef<void(FSubsonicEventCollectionDefinition&)> Func);
#endif // WITH_EDITOR

		UE_API void IterateReferencedCollections(TFunctionRef<void(const FSubsonicEventCollectionDefinition&)> Func) const;

		// Register's the given collection with the SubsonicEventRegistry.
		UE_INTERNAL UE_API void Register(const Core::FCollectionHandle& InHandle, ::Audio::FDeviceId InDeviceId);

#if WITH_EDITOR
		// Removes action at given handle and returns if successful.
		UE_INTERNAL UE_API bool RemoveAction(const FActionHandle& InHandle);

		// Removes event at given handle and returns if successful. A preview event that no longer resolves is cleared (see
		// ClearStaleBrowserPreviewEvent).
		UE_INTERNAL UE_API bool RemoveEvent(const FEventHandle& InHandle);

		// Removes all stale property bindings. Defined as stale if type or
		// name of mapped property does not match that of target parameter.
		// If bPromptRemoval is set, the OnStaleBindingsDetected delegate chooses between removal,
		// reverting the edit, and rebinding to a renamed parameter. Returns false when nothing was
		// stale or the edit was reverted.
		// Runs SyncAudioHandles first. Handle bindings are never stale: validation reports a handle whose entry has
		// another type.
		UE_INTERNAL UE_API bool RemoveStaleBindings(const FCollectionHandle& ParentHandle, bool bPromptRemoval = false);

		// Makes the collection's parameter store, and each of its events', remember its parameters' names as they stand,
		// moving no access level (see FSubsonicParameterStore::MoveAccessToRenamedParameters). An undo or redo restores the
		// access levels along with the names, so it runs this before RemoveStaleBindings reads a rename from them.
		UE_INTERNAL UE_API void RememberParameterNames();

		// Runs SyncAudioHandles, then copies into each value the collection's own events' actions bind the value of the
		// parameter its binding reads: the event's own, the collection's or an ancestor's, as a cooked build reads them (see
		// BindingUtils::FindBindingSource), outermost first (see BindingUtils::SeedBindings).
		UE_INTERNAL UE_API void BindAllParameters();

		// Brings the local handle entries in line with the handles the collection's own actions bind (see
		// SubsonicDataStoreHandle.h). Declares a Private entry, which a cook keeps, for a bound name that no effective
		// parameter holds, as after a paste or after an ancestor drops or renames the handle, makes a Public handle
		// entry Private, and removes a local handle entry no local action binds. It first clears the binding of a
		// handle member its action hides, such as a Control Bus Mix's handle while the action uses a mix asset. Every
		// edit path reaches it through RemoveStaleBindings or BindAllParameters. Returns whether it changed the entries
		// or a binding.
		UE_INTERNAL UE_API bool SyncAudioHandles();
#endif // WITH_EDITOR

		// Unregisters collection, leaving it in clear, invalid state.
		UE_INTERNAL UE_API void Unregister();

	private:
#if WITH_EDITOR
		BindingUtils::FOnStaleBindingsDetected OnStaleBindingsDetected;

		UE_INTERNAL void UnbindParameter(FName Parameter);

		// Removes all editor bindings to the given parameter name from all actions
		// in all events. Returns whether or not any bindings were removed.
		UE_INTERNAL UE_API bool RemoveAllPropertyBindingsToParameter(FName ParamName);
#endif // WITH_EDITOR

		// Shared depth-first, leftmost-first ancestor walk (diamond dedup by CollectionId; asserts on a
		// true cycle). Used by GetEffectiveAncestors (editor, on demand) and FlattenInheritedContentForRuntime
		// (cooked). Not gated -- the cooked flatten needs it. No result is cached.
		void BuildEffectiveAncestors(TArray<const FSubsonicEventCollectionDefinition*>& OutAncestors) const;

		// Process-unique id, independent of any UObject identifier.
		uint32 CollectionId = INDEX_NONE;

		// Device associated with the given event collection
		::Audio::FDeviceId DeviceId = INDEX_NONE;

		UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "References", meta = (AllowPrivateAccess))
		TArray<TScriptInterface<Core::ISubsonicEventCollectionCore>> CollectionReferences;

		UPROPERTY(EditAnywhere, Category = "Parameters")
		FSubsonicParameterStore Parameters;

		UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Events", meta = (AllowPrivateAccess))
		TMap<FName, FSubsonicEvent> Events;

#if WITH_EDITORONLY_DATA
		UPROPERTY(Transient)
		TArray<FSubsonicEditorEventMetadata> EventMetadata;

		UPROPERTY()
		FSubsonicBrowserPreviewSettings BrowserPreviewSettings;
#endif // WITH_EDITORONLY_DATA
	};

} // namespace UE::Subsonic::Core

// Required to be in global namespace still for UHT compatibility with namespaced Unreal reflected types
template <>
struct TStructOpsTypeTraits<UE::Subsonic::Core::FSubsonicEventCollectionDefinition>
	: public TStructOpsTypeTraitsBase2<UE::Subsonic::Core::FSubsonicEventCollectionDefinition>
{
	enum { WithCopy = false };
};

template <>
struct TStructOpsTypeTraits<UE::Subsonic::Core::FSubsonicEvent>
	: public TStructOpsTypeTraitsBase2<UE::Subsonic::Core::FSubsonicEvent>
{
	enum { WithSerializer = true };
};
#undef UE_API // SUBSONICCORE_API
