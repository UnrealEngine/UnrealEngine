// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
#include "CoreMinimal.h"

class FProperty;

class UFunction;
class UObject;

namespace uLang
{
class CDefinition;
class CFunction;
class CSourceProject;
class CTypeBase;
}

/**
 * Reflection-driven access to UE types from Verse.
 *
 * Any UE module can be brought into Verse scope with `using { /Script/<Module> }`, and any content directory with
 * `using { /<Root>/<Dir> }`. Nothing is declared ahead of time: when the compiler looks a name up in one of those
 * scopes and misses, the definition is built on the spot from the module's UCLASS/USTRUCT/UFUNCTION/UPROPERTY data,
 * or the Blueprint asset of that name is loaded and its generated class bound the same way.
 *
 *   using { /Script/Engine }
 *   using { /Game/Blueprints }
 *
 *   cube_actor := class(actor):
 *       Mesh : static_mesh_component = static_mesh_component{}
 *       Flip(Target:BP_Flip_Actor):void = Target.Flip(Self, 1)
 *
 * A reflected type is bound to the existing UClass or UScriptStruct, so no C++ glue is generated for it: the Solaris
 * backend resolves members by their UE names and calls UFunctions with the standard UE calling convention, exactly
 * like Blueprint does. Native types take their UE object name in Verse spelling (`Actor` -> `actor`,
 * `StaticMeshComponent` -> `static_mesh_component`, `ECollisionChannel` -> `e_collision_channel`), which keeps UHT's
 * per-module uniqueness; a Blueprint class takes its asset name as is; functions, properties and enumerators keep
 * their UE names. `UBlueprintFunctionLibrary` classes become modules of static functions. A UEnum is a Verse enum
 * bound to it, with Blueprint's view of the enumerators (no hidden entries, no `_MAX`) and the UEnum's own values;
 * `int32` and `int64` storage is converted at the boundary, Verse keeping a byte.
 *
 * A function's inputs are its Verse parameters. Its return value and its output parameters (non-const references,
 * `UPARAM(ref)` ones included) are its results, return value first: one result is returned as is, several as a
 * `tuple`. So `void GetActorBounds(bool, FVector& Origin, FVector& Extent, bool)` is `GetActorBounds(..):tuple(vector, vector)`
 * and `void Increment(UPARAM(ref) int32& Value)` is `Increment(Value:int32_t):int32_t`. A pure function whose bool return
 * value guards its outputs is `<decides>` with the outputs as results, Blueprint's success pin as Verse failure:
 * `bool LinePlaneIntersection(.., float& T, FVector& Point)` is `LinePlaneIntersection(..)<decides>:tuple(float32_t, vector)`.
 *
 * What is exposed mirrors what Blueprint sees: BlueprintCallable/BlueprintPure functions and Blueprint events, and
 * BlueprintVisible/Edit properties. Members whose types Verse cannot represent yet are skipped. Since definitions
 * exist only for the names the source reaches, the cost scales with what the Verse code touches and never with the
 * size of Engine.
 *
 * A Blueprint class Verse binds to is not watched. The provider records, per asset it binds, the Verse packages that
 * imported it and a token for the state it bound against, and the next Verse build compares the tokens and rebuilds
 * the packages whose view of the asset changed. A Blueprint that loads before a Verse class it references exists gets a placeholder for it
 * (FLinkerLoad::TryCreatePlaceholderClassImport); the next Verse build reinstances the placeholder onto the real
 * class, and the provider resolves the placeholder to the class's definition meanwhile.
 */
namespace Verse::ScriptReflection
{
	/*
	 * Blueprint's rules for reading UE reflection data. They depend on nothing of the compiler, and the latent call
	 * runtime (USolarisCoroutineLibrary) applies them in builds without one, so they stay outside WITH_VERSE_COMPILER.
	 */

	/**
	 * The role of a UFunction parameter, by Blueprint's rule (UK2Node_CallFunction): a by-reference parameter is an
	 * input unless it is a plain non-const reference, and every non-const by-reference parameter is an output. Hence
	 * `T` and `const T&` are inputs, `T&` is an output and `UPARAM(ref) T&` is both. The return parameter is neither.
	 * The declaration generator and the code generator agree on this split through these two functions.
	 */
	bool IsInputParameter(const FProperty* Parameter);
	bool IsOutputParameter(const FProperty* Parameter);

	/**
	 * How a parameter whose pin Blueprint hides is filled. Blueprint hides the pins `meta=(HidePin=...)` and
	 * `meta=(InternalUseParam=...)` list, the `WorldContext` one and the `LatentInfo` one, and fills an unconnected pin
	 * with the calling object when it is the WorldContext or DefaultToSelf pin (FKCHandler_CallFunction::RegisterNets),
	 * with the latent action info when it is the LatentInfo pin, otherwise with the pin's default: the C++ default UHT
	 * records as `CPP_Default_<Name>`, or the type's zero (UK2Node_CallFunction::CreatePinsForFunctionInputs). The binding
	 * declares no Verse parameter for a hidden one when the call can supply what Blueprint would: the active content
	 * scope's world context, an untouched local of the parameter's type for the zero
	 * (FCodeGenerator::EmitReflectedInvocationImpl), or the latent call task itself (Verse::LatentTask). Verse has no
	 * default arguments, so a hidden parameter whose default is any other value, and a hidden DefaultToSelf one, stay
	 * parameters the caller passes. The metadata is editor-only data, which is where Verse is compiled; the LatentInfo
	 * parameter is known by its type in any build.
	 */
	enum class EHiddenParameter : uint8
	{
		None,         // A Verse parameter.
		WorldContext, // The active content scope's world context.
		Default,      // The type's zero.
		LatentInfo,   // The latent call task, as the action's callback target.
	};
	EHiddenParameter GetHiddenParameter(const UFunction& Function, const FProperty& Parameter);

	/**
	 * Whether a call to the function compiles to nothing. Blueprint drops a node calling a `meta=(DevelopmentOnly)`
	 * function when it is not compiling in development mode (UEdGraphNode::IsNodeEnabled,
	 * FEdGraphUtilities::CloneAndMergeGraphIn): execution passes through, the node's inputs are not evaluated, and
	 * whatever read its outputs reads a default. Development mode is on outside the cook commandlet, and under it when
	 * the cooker setting bCompileBlueprintsInDevelopmentMode is (UEdGraphNode::IsInDevelopmentMode);
	 * `verse.reflection.DevelopmentMode` overrides that.
	 */
	bool IsDevelopmentOnlyStripped(const UFunction& Function);

	/**
	 * Whether a Verse class may implement the UInterface, by Blueprint's rule for a Blueprint
	 * (FKismetEditorUtilities::IsClassABlueprintImplementableInterface): not with `meta=(CannotImplementInterfaceInBlueprint)`,
	 * and not when `NotBlueprintable` (IsBlueprintBase=false) applies to it or a parent. Editor-only metadata; true without it.
	 */
	bool CanImplementInterface(const UClass& Interface);

	/**
	 * The function `meta=(BlueprintGetter=...)` or `meta=(BlueprintSetter=...)` names on the property's class, or null.
	 * Blueprint reads and writes such a property only through these (UK2Node_VariableGet/Set::ExpandNode), the owning
	 * class included, and a setter-backed write gets none of the replication steps of a direct one. Editor-only metadata.
	 */
	UFunction* FindBlueprintAccessor(const FProperty& Property, bool bSetter);

	/**
	 * Whether a definition is a UE type the binding exposed, while `verse.UObjectBinding` is on. The Verse path registry
	 * records no edge to such a type: it holds Verse accessibility, which a UE type does not have. Always false in a build
	 * without the Verse compiler, which materializes nothing.
	 */
	AUTORTFM_DISABLE bool IsBoundUObjectType(const uLang::CDefinition& Definition);

#if WITH_VERSE_COMPILER
	AUTORTFM_DISABLE_BEGIN

	/** Installs the compiler hooks the reflection binding uses. Called from the Solaris module's startup and shutdown. */
	void Startup();
	void Shutdown();

	/**
	 * Adds one empty External package per loaded UE module (`Script/<Module>` at `/Script/<Module>`) and per mounted
	 * content root (`Content/<Root>` at `/<Root>`) to the project, plus an umbrella package that depends on all of them,
	 * and makes every source package that imports a module or a content path depend on the package it names and on
	 * the umbrella. Must be called after all source packages have been added to the project. Returns the Verse package
	 * names added; the caller must register them with the runtime's compiled package registry before building, as with
	 * any other external package. Adds nothing while Verse UObject binding is off.
	 */
	TArray<FName> AddScriptPackagesToProject(uLang::CSourceProject& SourceProject);

	/**
	 * The UE object a definition materialized from reflection stands for: the UClass or UScriptStruct of a class, the
	 * UEnum of an enum, the UClass whose static functions a module exposes, or the asset a content directory's data
	 * definition stands for (a value asset, e.g. a static mesh). Null for any other definition, including
	 * everything declared in generated or hand-written Verse.
	 */
	UObject* FindReflectedObject(const uLang::CDefinition& Definition);

	/**
	 * The UE property behind a reflected type's data member, by the member's Verse name: the property of Owner, or of a
	 * super, whose authored name is VerseName. A struct asset's properties are named `Name_N_<guid>` and its Verse names
	 * are the authored ones, so the two differ there; everywhere else they agree and this is the by-name search. A pure
	 * function of the UE type, so it answers with or without a build in progress. Null when no property is so named.
	 */
	FProperty* FindReflectedProperty(const UStruct& Owner, const TCHAR* VerseName);

	/** Name of the synthesized Verse package for a UE module, e.g. "Script/Engine". */
	FString GetPackageName(FName ModuleName);

	/** Verse path of the synthesized package for a UE module, e.g. "/Script/Engine". */
	FString GetVersePath(FName ModuleName);

	/**
	 * A dynamic delegate type is a Verse struct named after it (`FOnHit` -> `on_hit`), laid out as the multicast delegate
	 * storage, so a `BlueprintAssignable` property is a field of that type. What Blueprint offers on such a property are
	 * the type's extension methods: `OnHit.Bind(Callback)`, `OnHit.Unbind(Callback)`, `OnHit.UnbindAll()`, and
	 * `OnHit.Call(...)` on a property that is also `BlueprintCallable`. A callback takes the delegate's parameters as one
	 * value of `on_hit_params`, a struct with the signature's own layout, so the bound Verse method is the delegate's
	 * target as it is: the delegate holds the Verse object and the method's name, as it would a Blueprint custom event.
	 */
	enum class EDelegateOperation : uint8
	{
		Bind,
		Unbind,
		UnbindAll,
		Call,
	};

	/** The delegate operation a reflected function stands for, if it is one. Such a function has no UFunction of its own. */
	TOptional<EDelegateOperation> FindDelegateOperation(const uLang::CFunction& Function);

	/** The Verse type a UE property is declared as, by the same rules that declared it; null when it has none or no build is in progress. */
	const uLang::CTypeBase* GetVerseType(const FProperty& Property);

	AUTORTFM_DISABLE_END
#endif // WITH_VERSE_COMPILER
}
