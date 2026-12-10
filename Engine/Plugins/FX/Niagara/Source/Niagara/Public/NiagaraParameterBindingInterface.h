// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Misc/EnumClassFlags.h"
#include "StructUtils/StructView.h"
#include "Templates/Function.h"
#include "NiagaraTypes.h"

#include "NiagaraParameterBindingInterface.generated.h"

class FProperty;
class UClass;

// Binding usage flags
// Note that Emitter / Particle bindings are only allowed if the binding variable is outered to a UNiagaraEmitter
// Output / Transient / StackContext are left out of All so existing bindings do not widen
enum class ENiagaraParameterBindingUsage
{
	User			= 1 << 0,		// Can we bind to user parameters
	System			= 1 << 1,		// Can we bind to system parameters
	Emitter			= 1 << 2,		// Can we bind to emitter parameters
	Particle		= 1 << 3,		// Can we bind to particle parameters
	StaticVariable	= 1 << 4,		// Can we bind to static variables
	Output			= 1 << 5,		// Can we bind to script output parameters
	Transient		= 1 << 6,		// Can we bind to script transient parameters
	StackContext	= 1 << 7,		// Can we bind to stack context parameters

	NotParticle	= StaticVariable | User | System | Emitter,
	All			= StaticVariable | User | System | Emitter | Particle,
};

ENUM_CLASS_FLAGS(ENiagaraParameterBindingUsage)

UENUM()
enum ENiagaraBindingSource : int
{
	ImplicitFromSource = 0,
	ExplicitParticles,
	ExplicitEmitter,
	ExplicitSystem,
	ExplicitUser,
	MaxBindingSource
};

/** This enum decides how a renderer will attempt to process the incoming data from the stack.*/
UENUM()
enum class ENiagaraRendererSourceDataMode : uint8
{
	/** The renderer will draw particle data, but can potentially pull in data from the Emitter/User/or System namespaces when drawing each Particle.*/
	Particles = 0,
	/** The renderer will draw only one element per Emitter. It can only pull in data from Emitter/User/or System namespaces when drawing the single element. */
	Emitter
};

/** What an owner knows about one of its bindings, which the binding cannot work out from its own data. */
struct FNiagaraParameterBindingContext
{
	const UObject* Owner = nullptr;
	const FVersionedNiagaraEmitterBase* Emitter = nullptr;
	const FProperty* Property = nullptr;
	ENiagaraRendererSourceDataMode SourceMode = ENiagaraRendererSourceDataMode::Particles;
};

struct FNiagaraParameterBindingConstraints
{
	ENiagaraParameterBindingUsage Usage = ENiagaraParameterBindingUsage::NotParticle;
	TArray<FNiagaraTypeDefinition> AllowedTypeDefinitions;
	TArray<UClass*> AllowedDataInterfaces;
	TArray<UClass*> AllowedObjects;
	TArray<UClass*> AllowedInterfaces;

	/** The compiler needs the parameter referenced by a graph, so being exposed is not enough. */
	bool bRequiresGraphReference = false;

	bool AllowUserParameters() const { return EnumHasAllFlags(Usage, ENiagaraParameterBindingUsage::User); }
	bool AllowSystemParameters() const { return EnumHasAllFlags(Usage, ENiagaraParameterBindingUsage::System); }
	bool AllowEmitterParameters() const { return EnumHasAllFlags(Usage, ENiagaraParameterBindingUsage::Emitter); }
	bool AllowParticleParameters() const { return EnumHasAllFlags(Usage, ENiagaraParameterBindingUsage::Particle); }
	bool AllowStaticVariables() const { return EnumHasAllFlags(Usage, ENiagaraParameterBindingUsage::StaticVariable); }
	bool AllowOutputParameters() const { return EnumHasAllFlags(Usage, ENiagaraParameterBindingUsage::Output); }
	bool AllowTransientParameters() const { return EnumHasAllFlags(Usage, ENiagaraParameterBindingUsage::Transient); }
	bool AllowStackContextParameters() const { return EnumHasAllFlags(Usage, ENiagaraParameterBindingUsage::StackContext); }

	NIAGARA_API bool IsTypeAllowed(const FNiagaraTypeDefinition& TypeDefinition) const;
	NIAGARA_API bool IsNamespaceAllowed(const FNiagaraVariableBase& AliasedParameter) const;
};

/** Editor only base for every parameter binding. It has no members, so runtime layout and serialization are unchanged. */
USTRUCT()
struct FNiagaraParameterBindingInterface
{
	GENERATED_USTRUCT_BODY()

#if WITH_EDITORONLY_DATA
	virtual ~FNiagaraParameterBindingInterface() = default;

	// Nothing is pure virtual: UHT default constructs every USTRUCT, so the base cannot be abstract.
	virtual void GatherConstraints(const FNiagaraParameterBindingContext& Context, FNiagaraParameterBindingConstraints& OutConstraints) const {}

	/** The authoritative accept test. GatherConstraints cannot express owner rules such as IsSupportedVariableForBinding. */
	NIAGARA_API virtual bool IsSupportedParameter(const FNiagaraVariableBase& AliasedParameter, const FNiagaraParameterBindingContext& Context) const;

	/** The candidates one graph parameter offers this binding: the parameter itself, or several, such as one per vector component. */
	virtual void ExpandCandidate(const FNiagaraVariableBase& AliasedParameter, TArray<FNiagaraVariableBase>& OutCandidates) const { OutCandidates.Add(AliasedParameter); }
	/** As ExpandCandidate, for bindings whose candidates depend on the owner, such as variables exposed by a data interface instance. */
	virtual void ExpandCandidateWithContext(const FNiagaraVariableBase& AliasedParameter, const FNiagaraParameterBindingContext& Context, TArray<FNiagaraVariableBase>& OutCandidates) const { ExpandCandidate(AliasedParameter, OutCandidates); }

	/** Emitter.X rather than NamedEmitter.X. */
	virtual FNiagaraVariableBase GetAliasedParameter() const { return FNiagaraVariableBase(); }
	virtual FNiagaraVariableBase GetResolvedParameter() const { return FNiagaraVariableBase(); }

	/** The aliased graph parameter as the parameter panel lists it, for bindings whose GetAliasedParameter reports a candidate such as one vector component. */
	virtual FNiagaraVariableBase GetReferencedAliasedParameter() const { return GetAliasedParameter(); }

	/** Both forms are supplied because the binding kinds differ in which one they store. */
	virtual bool SetBoundParameter(const FNiagaraVariableBase& AliasedParameter, const FNiagaraVariableBase& ResolvedParameter, const FNiagaraParameterBindingContext& Context) { return false; }

	/** Whether the binding can be left bound to nothing, which for a binding with a constant value means it uses that value. */
	virtual bool CanClearBoundParameter() const { return false; }
	virtual bool ClearBoundParameter(const FNiagaraParameterBindingContext& Context) { return false; }

	/** What the binding does with its parameter, for a binding whose behaviour the bound name alone does not explain. Empty to use the generic description. */
	virtual FText GetBindingDescription(const FNiagaraParameterBindingContext& Context) const { return FText(); }

	/** False for a binding that stores its own default or has none, so callers can skip constructing one and pass null. */
	virtual bool UsesOwnerDefault() const { return false; }

	/** Default is the same binding on a freshly initialized owner, so it is always this binding's concrete type. */
	virtual bool IsBindingAtDefault(const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context) const { return false; }
	virtual bool ResetBindingToDefault(const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context) { return false; }

	/** True when the stored namespace can follow the owner's source mode rather than the parameter name. */
	virtual bool SupportsImplicitBindingSource() const { return false; }
	virtual ENiagaraBindingSource GetBindingSource() const { return ENiagaraBindingSource::ExplicitParticles; }

	virtual bool AllowConstantValue() const { return false; }
	virtual FNiagaraTypeDefinition GetConstantTypeDef() const { return FNiagaraTypeDefinition(); }
	virtual FConstStructView GetConstantValue() const { return FConstStructView(); }
	virtual bool SetConstantValue(FConstStructView Value) { return false; }

	/** Used in place of GetConstantValue when the constant type is an object, which has no struct to view. */
	virtual UObject* GetConstantObject() const { return nullptr; }
	virtual bool SetConstantObject(UObject* Object) { return false; }

	/** Re-resolves an Emitter namespace binding against the context's emitter after that emitter is renamed. */
	virtual void RenameEmitter(const FNiagaraParameterBindingContext& Context) {}

	/** @return Whether the binding was bound to OldParameter and now follows NewParameter. */
	virtual bool RenameParameter(const FNiagaraVariableBase& OldParameter, const FNiagaraVariableBase& NewParameter, const FNiagaraParameterBindingContext& Context) { return false; }

	/** Unbinds, or restores the default, when bound to Parameter. Default is as for ResetBindingToDefault, and null when the owner has none. */
	virtual bool RemoveParameter(const FNiagaraVariableBase& Parameter, const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context) { return false; }
#endif
};

#if WITH_EDITORONLY_DATA
namespace UE::Niagara::ParameterBindings
{
	/** How an owner reads one of its bindings: a renderer by its source mode, a simulation stage's particle state binding as particles, anything else as emitter. */
	NIAGARA_API ENiagaraRendererSourceDataMode GetBindingSourceMode(const UObject& Owner, const FNiagaraParameterBindingInterface& Binding);

	/** Every binding the owner holds, nested ones included, follows the rename. The owner is not modified; callers do that. */
	NIAGARA_API void RenameEmitter(UObject& Owner, const FVersionedNiagaraEmitterBase& Emitter);
	NIAGARA_API void RenameParameter(UObject& Owner, const FNiagaraVariableBase& OldParameter, const FNiagaraVariableBase& NewParameter, const FVersionedNiagaraEmitterBase& Emitter);

	/** FindDefault supplies the default for bindings that use their owner's (UsesOwnerDefault), or null to leave such a binding alone. */
	NIAGARA_API void RemoveParameter(UObject& Owner, const FNiagaraVariableBase& Parameter, const FVersionedNiagaraEmitterBase& Emitter, TFunctionRef<const FNiagaraParameterBindingInterface*(const FNiagaraParameterBindingInterface& Binding)> FindDefault);
}
#endif
