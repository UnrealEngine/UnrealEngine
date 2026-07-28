// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"
#include "SubsonicExecutor.h"

#include "SubsonicAudioComponentModifierBase.generated.h"


// Forward Declarations
class UAudioComponent;


namespace UE::Subsonic
{
	UENUM()
	enum class ESubsonicAudioComponentAccess : uint8
	{
		// Adds new component, releasing any existing component matching the given name.
		// Stops existing component if sound is not one-shot.
		Add,

		// Finds existing component with the given name, or creates a new one.
		FindOrAdd,

		// Ignore request if component with the given name doesn't already exist.
		Find
	};

	// Per-modifier execution context. Carries the inputs the modifier base's GetParameter
	// helper needs to walk the owning Modify action's binding map and the executor's parameter
	// stores. Fields are private so an implementing modifier struct only ever sees the context
	// as a token to forward into GetParameter -- the modifier base accesses the fields via friend.
	struct FAudioComponentModifierContext
	{
	public:
		FAudioComponentModifierContext(
			const Core::FSubsonicEventActionBase& InOwnerAction,
			FName InOwnerPathPrefix,
			const Core::FExecutorContext& InExecutorContext)
			: OwnerAction(InOwnerAction)
			, OwnerPathPrefix(InOwnerPathPrefix)
			, ExecutorContext(InExecutorContext)
		{
		}

	private:
		friend struct FSubsonicEventAction_AudioComponentModifierBase;

		const Core::FSubsonicEventActionBase& OwnerAction;
		FName OwnerPathPrefix;
		const Core::FExecutorContext& ExecutorContext;
	};

	USTRUCT(MinimalAPI, meta = (Abstract, Hidden))
	struct FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifierBase() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const { }

	protected:
		// Resolves a modifier UPROPERTY through the owning action's binding map (if any
		// binding targets the indexed path "<OwnerPathPrefix>.<PropertyName>") and the
		// executor's parameter stores. Falls back to the modifier's own authored UPROPERTY
		// value resolved via reflection against InModifierStruct (the derived modifier
		// passes its own StaticStruct()). Mirrors FSubsonicEventActionBase::GetParameter
		// but routes binding lookups through the owner action since modifiers do not
		// carry their own Bindings map.
		template <typename DataType>
		const DataType* GetParameter(
			const FAudioComponentModifierContext& InContext,
			FName PropertyName,
			const UScriptStruct* InModifierStruct) const
		{
			using namespace UE::Subsonic::Core;

			const DataType* ParameterValue = nullptr;

			const FName FullPath = InContext.OwnerPathPrefix.IsNone()
				? PropertyName
				: BindingUtils::MakePathName({ InContext.OwnerPathPrefix, PropertyName });

			const FName BoundParamName = InContext.OwnerAction.GetBoundParameterForProperty(FullPath);
			if (!BoundParamName.IsNone())
			{
				for (const FSubsonicParameterStore* Store : InContext.ExecutorContext.ParameterStores)
				{
					if (Store)
					{
						const FPropertyBagPropertyDesc* Desc = Store->FindPropertyDescByName(BoundParamName);
						if (Desc && Desc->CachedProperty
							&& BindingUtils::IsPropertyCompatibleWithType<DataType>(Desc->CachedProperty))
						{
							const FConstStructView BagView = Store->GetConstParameters().GetValue();
							ParameterValue = Desc->CachedProperty->ContainerPtrToValuePtr<const DataType>(BagView.GetMemory());
							break;
						}
					}
				}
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
		// but routes binding lookups through the owner action: any binding on the owner whose
		// path starts with "<OwnerPathPrefix>.<PropertyName>." is treated as a sub-field
		// override and copied onto the corresponding offset inside the returned struct.
		//
		// Use this (rather than GetParameter) when DataType is a struct that holds bindable
		// sub-fields. For primitive DataTypes only the GetParameter step runs.
		template <typename DataType>
		DataType ResolveParameter(
			const FAudioComponentModifierContext& InContext,
			FName PropertyName,
			const UScriptStruct* InModifierStruct) const
		{
			using namespace UE::Subsonic::Core;

			DataType Result{ };

			if (const DataType* Source = GetParameter<DataType>(InContext, PropertyName, InModifierStruct))
			{
				Result = *Source;
			}

			if constexpr (requires { DataType::StaticStruct(); })
			{
				// Sub-field bindings are stored owner-relative (e.g. "Modifiers[0].Foo.Bar").
				// Strip "<OwnerPathPrefix>.<PropertyName>." so the remainder resolves against
				// &Result (a DataType copy whose root corresponds to PropertyName on the modifier).
				const FName FullPath = InContext.OwnerPathPrefix.IsNone()
					? PropertyName
					: BindingUtils::MakePathName({ InContext.OwnerPathPrefix, PropertyName });

				TStringBuilder<256> PrefixBuilder;
				FullPath.ToString(PrefixBuilder);
				PrefixBuilder.AppendChar(TEXT('.'));
				const FStringView Prefix(PrefixBuilder);

				const FName TopLevelBoundParam = InContext.OwnerAction.GetBoundParameterForProperty(FullPath);
				for (const TPair<FName, FSubsonicEventActionBoundProperties>& BindingPair : InContext.OwnerAction.GetBindings())
				{
					const FName ParamName = BindingPair.Key;
					if (ParamName == TopLevelBoundParam)
					{
						continue; // already applied by the GetParameter step above
					}

					for (const FName& BoundPropPath : BindingPair.Value.Properties)
					{
						TStringBuilder<256> PathBuilder;
						BoundPropPath.ToString(PathBuilder);
						const FStringView PathView(PathBuilder);
						if (!PathView.StartsWith(Prefix))
						{
							continue; // binding targets a sibling field; not relevant to this DataType
						}

						const FName SubPath(PathView.RightChop(Prefix.Len()));
						const BindingUtils::FResolvedActionProperty SubResolved = BindingUtils::ResolvePropertyByPath(&Result, DataType::StaticStruct(), SubPath);
						if (!SubResolved.Property || !SubResolved.ValueAddress)
						{
							continue;
						}

						for (const FSubsonicParameterStore* Store : InContext.ExecutorContext.ParameterStores)
						{
							if (Store)
							{
								if (const FPropertyBagPropertyDesc* Desc = Store->FindPropertyDescByName(ParamName); Desc && Desc->CachedProperty)
								{
									if (BindingUtils::ArePropertiesBindingCompatible(Desc->CachedProperty, SubResolved.Property))
									{
										const FConstStructView BagView = Store->GetConstParameters().GetValue();
										const void* SrcAddr = Desc->CachedProperty->ContainerPtrToValuePtr<const void>(BagView.GetMemory());
										BindingUtils::CopyCompatibleValue(Desc->CachedProperty, SrcAddr, SubResolved.Property, const_cast<void*>(SubResolved.ValueAddress));
										break;
									}
								}
							}
						}
					}
				}
			}

			return Result;
		}
	};

	// Top-level action that resolves the addressed audio component (Name/Scope/Access) and runs
	// a single embedded modifier against it. A concrete action embeds one modifier member named
	// "Modifier" (with meta = (ShowOnlyInnerProperties)) and returns its address from GetModifier.
	// An operation's parameters and body are therefore authored once on the modifier and reused
	// verbatim whether invoked as a standalone action or inside a Modify action.
	USTRUCT(MinimalAPI, meta = (Abstract, Hidden))
	struct FSubsonicEventAction_AudioComponentModifierActionBase : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifierActionBase() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override final;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;
		virtual const FSlateBrush* GetEditorIcon() const override;
#endif // WITH_EDITOR

		// Returns the embedded modifier this action forwards to. A concrete action overrides this
		// to return the address of its "Modifier" member.
		virtual const FSubsonicEventAction_AudioComponentModifierBase* GetModifier() const { return nullptr; }

		// Addressable name of audio component instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FName Name;

		// Scope of component accessor.  If set to executor, named AudioComponent is
		// accessible only by pool of sibling event actions for a given
		// executor instance. If set to global, accesses any named AudioComponent
		// in the global pool.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Executor;

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		ESubsonicAudioComponentAccess Access = ESubsonicAudioComponentAccess::FindOrAdd;
	};

	namespace AudioComponentPrivate
	{
		// Resolves the named, scoped audio component per the requested access mode, creating
		// one when the mode permits. Shared by the top-level access actions and the
		// modifier-action shell.
		UAudioComponent* AccessComponent(const Core::FSubsonicExecutor& InExecutor, ESubsonicAudioComponentAccess Access, ESubsonicExecutionScope Scope, FName Name);

		// Finds the named, scoped audio component without creating one.
		UAudioComponent* FindScopedComponent(const Core::FExecutorScopeKey& InKey, ESubsonicExecutionScope Scope, FName Name);
	} // namespace AudioComponentPrivate
} // namespace UE::Subsonic
