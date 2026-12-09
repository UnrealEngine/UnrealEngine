// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "StandardDataStores/SubsonicStandardDataStoreHandles.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"
#include "SubsonicExecutor.h"
#include "Templates/SharedPointer.h"

#include "SubsonicActiveSoundModifierBase.generated.h"


namespace UE::Subsonic
{
	// Forward Declarations
	class FSubsonicActiveSoundInstance;

	// Per-modifier execution context. Carries the inputs the modifier base's parameter helpers
	// need to walk the owning action's binding map and the executor's parameter stores. Fields
	// are private so an implementing modifier struct only ever sees the context as a token to
	// forward into those helpers -- the modifier base accesses the fields via friend.
	struct FActiveSoundModifierContext
	{
	public:
		FActiveSoundModifierContext(
			const Core::FSubsonicEventActionBase& InOwnerAction,
			FName InOwnerPathPrefix,
			const Core::FExecutorContext& InExecutorContext)
			: OwnerAction(InOwnerAction)
			, OwnerPathPrefix(InOwnerPathPrefix)
			, ExecutorContext(InExecutorContext)
		{
		}

	private:
		friend struct FSubsonicEventAction_ActiveSoundModifierBase;

		const Core::FSubsonicEventActionBase& OwnerAction;
		FName OwnerPathPrefix;
		const Core::FExecutorContext& ExecutorContext;
	};

	/**
	 * A unit of work smaller than an action: it operates on a sound the owning action has
	 * already resolved, so it takes that target as a direct parameter and carries no addressing
	 * properties and no Bindings map of its own.
	 *
	 * Bindings for modifier sub-properties live on the OUTER action, keyed by paths that encode the
	 * modifier's position -- "Modifiers[0].Sound" for an entry in a Modify action's list, or
	 * "Modifier.Sound" for the fixed member of a one-modifier shell. Per-index addressing is why a
	 * binding on one list entry does not leak to its siblings. GetParameter joins the owner's path
	 * prefix with the property name to reconstruct exactly what the editor stored, then falls back
	 * to the modifier's own UPROPERTY resolved against the StaticStruct the derived type passes in
	 * -- the base cannot know the derived type, and passing it per call costs less than a virtual.
	 *
	 * The context is opaque on purpose: its fields are private with the base as friend, so a
	 * derived modifier only ever forwards the token. Changing how lookups resolve -- caching,
	 * flattening, batching -- touches no subclass.
	 *
	 * Two surfaces reach the same modifier body. A Modify action holds an ordered array and
	 * dispatches each entry with an indexed prefix. A modifier-action shell embeds exactly one
	 * modifier and is a first-class action; its Execute is final because acquisition plus one
	 * dispatch is the whole contract. The editor discovers shells by reflection off a
	 * ShowOnlyInnerProperties member and renders them flat, since SubsonicEditor cannot see these
	 * private types.
	 *
	 * Limits worth knowing: the path prefix is a single name rather than a stack, so a modifier
	 * cannot nest its own modifier array and have the scheme compose; the owner's binding map is
	 * searched linearly per lookup; and enum and container fields are read straight off the
	 * UPROPERTY, so a binding authored on one never applies.
	 */
	USTRUCT(MinimalAPI, meta = (Abstract, Hidden))
	struct FSubsonicEventAction_ActiveSoundModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModifierBase() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const { }

#if WITH_EDITOR
		// The value a Modify Sound row header shows in parentheses after the modifier's name, as authored, such as Set
		// Paused's true or false. None by default.
		virtual FText GetHeaderValue() const
		{
			return FText::GetEmpty();
		}
#endif // WITH_EDITOR

	protected:
		// Resolves a modifier UPROPERTY through the owning action's binding map (if any
		// binding targets the indexed path "<OwnerPathPrefix>.<PropertyName>") and the
		// executor's parameter stores. Falls back to the modifier's own authored UPROPERTY
		// value resolved via reflection against InModifierStruct (the derived modifier
		// passes its own StaticStruct()). Mirrors FSubsonicEventActionBase::GetParameter
		// but routes binding lookups through the owner action since modifiers do not
		// carry their own Bindings map. Ensures and returns nullptr when neither step resolves.
		template <typename DataType>
		const DataType* GetParameter(
			const FActiveSoundModifierContext& InContext,
			FName PropertyName,
			const UScriptStruct* InModifierStruct) const
		{
			using namespace UE::Subsonic::Core;

			// A pointer into the parameter's own memory cannot hold the value a parameter of another width or kind converts to.
			static_assert(!std::is_floating_point_v<DataType> && !BindingUtils::TIsSoftObjectPtr<DataType>::Value,
				"GetParameter cannot read a property the binding gate lets a parameter of another type drive; read it through ResolveParameter.");

			const DataType* ParameterValue = nullptr;

			const FName FullPath = InContext.OwnerPathPrefix.IsNone()
				? PropertyName
				: BindingUtils::MakePathName({ InContext.OwnerPathPrefix, PropertyName });

			const FName BoundParamName = InContext.OwnerAction.GetBoundParameterForProperty(FullPath);
			if (!BoundParamName.IsNone())
			{
				ParameterValue = static_cast<const DataType*>(InContext.ExecutorContext.FindBoundParameter(BoundParamName, [](const FProperty& Property)
				{
					return BindingUtils::IsPropertyCompatibleWithType<DataType>(&Property);
				}).ValueAddress);
			}

			if (!ParameterValue && InModifierStruct)
			{
				const BindingUtils::FResolvedActionProperty Resolved = BindingUtils::ResolvePropertyByPath(this, InModifierStruct, PropertyName);
				if (Resolved.Property && BindingUtils::IsPropertyCompatibleWithType<DataType>(Resolved.Property))
				{
					ParameterValue = static_cast<const DataType*>(Resolved.ValueAddress);
				}
			}

			ensureAlwaysMsgf(ParameterValue, TEXT("No parameter '%s' of compatible type found on modifier"),
				*PropertyName.ToString());
			return ParameterValue;
		}

		// Returns a value copy of the modifier UPROPERTY at PropertyName with applicable
		// sub-field bindings overlaid on top. Mirrors FSubsonicEventActionBase::ResolveParameter
		// but routes binding lookups through the owner action: a binding on the owner's path
		// "<OwnerPathPrefix>.<PropertyName>" sets the whole value, and any whose path starts with
		// "<OwnerPathPrefix>.<PropertyName>." is treated as a sub-field override and copied onto
		// the corresponding offset inside the returned struct. Each reads its parameter through
		// BindingUtils::CopyBoundParameter, which converts as the binding gate admits.
		//
		// Use this (rather than GetParameter) for a value property, and when DataType is a struct
		// that holds bindable sub-fields.
		template <typename DataType>
		DataType ResolveParameter(
			const FActiveSoundModifierContext& InContext,
			FName PropertyName,
			const UScriptStruct* InModifierStruct) const
		{
			using namespace UE::Subsonic::Core;

			DataType Result{ };

			const FName FullPath = InContext.OwnerPathPrefix.IsNone()
				? PropertyName
				: BindingUtils::MakePathName({ InContext.OwnerPathPrefix, PropertyName });

			// The authored value, then the one the full path's own binding reads, converted to the property's type.
			const BindingUtils::FResolvedActionProperty Resolved = BindingUtils::ResolvePropertyByPath(this, InModifierStruct, PropertyName);
			if (ensureAlwaysMsgf(Resolved.Property && Resolved.ValueAddress && BindingUtils::IsPropertyCompatibleWithType<DataType>(Resolved.Property),
				TEXT("No parameter '%s' of compatible type found on modifier"), *PropertyName.ToString()))
			{
				Result = *static_cast<const DataType*>(Resolved.ValueAddress);

				const FName BoundParamName = InContext.OwnerAction.GetBoundParameterForProperty(FullPath);
				if (!BoundParamName.IsNone())
				{
					BindingUtils::CopyBoundParameter(InContext.ExecutorContext, BoundParamName, *Resolved.Property, &Result);
				}
			}

			if constexpr (requires { DataType::StaticStruct(); })
			{
				// Sub-field bindings are stored owner-relative (e.g. "Modifiers[0].Foo.Bar").
				// Strip "<OwnerPathPrefix>.<PropertyName>." so the remainder resolves against
				// &Result (a DataType copy whose root corresponds to PropertyName on the modifier).
				//
				// A binding on the full path itself was already applied by the top-level read above and
				// needs no special case here -- it lacks the trailing '.' the prefix test requires.
				// Excluding it by parameter name instead would be wrong: one parameter can hold both
				// a top-level and a nested path, and that would drop the nested overlay.
				TStringBuilder<256> PrefixBuilder;
				FullPath.ToString(PrefixBuilder);
				PrefixBuilder.AppendChar(TEXT('.'));
				const FStringView Prefix(PrefixBuilder);

				// Applied outermost first, as FSubsonicEventActionBase::ResolveParameter applies them, so the binding nearest a value
				// sets it: in binding-map order a struct's copy could land last and undo a field's own binding.
				struct FNestedBinding
				{
					FName ParamName;
					FName SubPath;
					int32 Depth = 0;
				};
				TArray<FNestedBinding, TInlineAllocator<8>> NestedBindings;
				for (const TPair<FName, FSubsonicEventActionBoundProperties>& BindingPair : InContext.OwnerAction.GetBindings())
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

					// If the binding reads nothing, a constant, then the field takes the modifier's own value, which seeding set, as
					// FSubsonicEventActionBase::ResolveParameter leaves it.
					void* SubAddress = const_cast<void*>(SubResolved.ValueAddress);
					if (!BindingUtils::CopyBoundParameter(InContext.ExecutorContext, NestedBinding.ParamName, *SubResolved.Property, SubAddress) && Resolved.ValueAddress)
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
	};

	// Top-level action that runs a single embedded modifier on the sound its handle names, while one is there: like every
	// Sound action but Play Sound, it never starts a sound of its own. An operation's parameters and body are therefore
	// authored once on the modifier and reuseable. Its Category groups every shell in the Add Action
	// menu, which reads the nearest one up the hierarchy.
	USTRUCT(MinimalAPI, meta = (Abstract, Hidden, Category = "Sound"))
	struct FSubsonicEventAction_ActiveSoundModifierActionBase : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModifierActionBase() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override final;

#if WITH_EDITOR
		virtual const FSlateBrush* GetEditorIcon() const override;
#endif // WITH_EDITOR

		// Returns the embedded modifier this action forwards to. A concrete action overrides this
		// to return the address of its "Modifier" member.
		virtual const FSubsonicEventAction_ActiveSoundModifierBase* GetModifier() const { return nullptr; }

		// The sound the modifier applies to: the last one Play Sound started under the handle.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FActiveSoundHandle Handle;
	};

	namespace ActiveSoundPrivate
	{
		// A new sound under the executor's name, releasing the one there, for a play to start. Held for as long as the sound
		// is used, since starting it can drop it from the data store (see USubsonicActiveSoundDataStore::AddActiveSound).
		TSharedPtr<FSubsonicActiveSoundInstance> AddActiveSound(const Core::FSubsonicExecutor& InExecutor, FName Name);

		// The executor's named sound, which every Sound action but a play addresses, or null. Never creates one. Held as
		// AddActiveSound's is.
		TSharedPtr<FSubsonicActiveSoundInstance> FindActiveSound(const Core::FExecutorScopeKey& InKey, FName Name);
	} // namespace ActiveSoundPrivate
} // namespace UE::Subsonic
