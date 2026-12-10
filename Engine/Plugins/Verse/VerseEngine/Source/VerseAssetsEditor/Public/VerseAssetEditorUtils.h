// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectKey.h"

class FObjectProperty;
class FProperty;
class IPropertyHandle;
class UClass;
class UObject;
class UVerseAssetPtr;
struct FAssetData;
struct FLinearColor;
struct FSoftObjectPath;
struct FTopLevelAssetPath;

namespace verse
{
	class asset;
}

/** Class lookup and wrapper creation shared by Verse asset pickers and editor tools. */
namespace UE::VerseAssetsEditor
{
	/**
	 * Chooses the asset base class for the property's declared type.
	 * General types such as UObject use verse::asset; more specific asset types keep DeclaredClass.
	 */
	VERSEASSETSEDITOR_API UClass* GetVerseAssetBaseClass(UClass* DeclaredClass);

	/** Appends each base class and its subclasses to OutAllClasses without clearing the array. */
	VERSEASSETSEDITOR_API void ExpandVerseAssetBaseClasses(TConstArrayView<TObjectKey<UClass>> BaseClasses, TArray<UClass*>& OutAllClasses);

	/**
	 * Collects the Verse asset classes implementing Interface, the classes a property typed as that interface accepts.
	 */
	VERSEASSETSEDITOR_API void GetVerseAssetClassesImplementing(const UClass* Interface, TArray<TObjectKey<UClass>>& OutBaseClasses, TArray<UClass*>& OutAllClasses);

	/**
	 * Builds a lookup from each asset's path to its Verse wrapper class.
	 * Skips classes that do not specify an asset path.
	 */
	VERSEASSETSEDITOR_API TMap<FString, TObjectKey<UClass>> MakeAssetPathToVerseClassMap(TConstArrayView<UClass*> VerseAssetClasses);

	/**
	 * Finds a wrapper class for the selected asset.
	 * Uses the class mapped to its path, or the first compatible base class if no map entry exists.
	 *
	 * @param BaseClasses The Verse asset base classes accepted by the target property.
	 * @param AssetPathToVerseClass A lookup built by MakeAssetPathToVerseClassMap from BaseClasses and their subclasses.
	 * @return The matching class, or nullptr if no class matches or the mapped class is no longer available.
	 */
	VERSEASSETSEDITOR_API UClass* FindVerseAssetClass(
		const FAssetData& AssetData,
		TConstArrayView<TObjectKey<UClass>> BaseClasses,
		const TMap<FString, TObjectKey<UClass>>& AssetPathToVerseClass);

	/**
	 * Finds a wrapper class for DeclaredClass, preferring the asset's reflected class when one exists.
	 * Builds a new class lookup map for each call.
	 */
	VERSEASSETSEDITOR_API UClass* FindVerseAssetClass(const FAssetData& AssetData, UClass* DeclaredClass);

	/**
	 * Finds the Verse class generated for the asset at AssetPath: BaseVerseAssetClass itself or one of its subclasses.
	 * Skips abstract and superseded (reinstanced) classes, and never creates a class default object.
	 */
	VERSEASSETSEDITOR_API UClass* FindReflectedVerseAssetClass(const UClass* BaseVerseAssetClass, const FSoftObjectPath& AssetPath);

	/** FindReflectedVerseAssetClass, trying each of the base classes accepted by a property in turn. */
	VERSEASSETSEDITOR_API UClass* FindReflectedVerseAssetClass(TConstArrayView<TObjectKey<UClass>> BaseClasses, const FSoftObjectPath& AssetPath);

	/**
	 * Finds a wrapper class for the selected asset without opting it into its reflected class.  A reflected class
	 * forces a UMaterialInstanceDynamic per slot, so moving to one is a deliberate user choice (the details panel's
	 * Enable Parameters button), not a side effect of assigning an asset.
	 *
	 * Falls back to the asset's own reflected class only when the property can't hold anything else, e.g. when it is
	 * typed as a Verse interface, whose accepted base classes are only the reflected classes that implement it.
	 *
	 * @param BaseClasses The Verse asset base classes accepted by the target property.
	 * @return The matching class, or nullptr if no class matches.
	 */
	VERSEASSETSEDITOR_API UClass* FindUnreflectedVerseAssetClass(const FAssetData& AssetData, TConstArrayView<TObjectKey<UClass>> BaseClasses);

	/** FindUnreflectedVerseAssetClass, using the plain asset picker's base class for DeclaredClass. */
	VERSEASSETSEDITOR_API UClass* FindUnreflectedVerseAssetClass(const FAssetData& AssetData, UClass* DeclaredClass);

	/**
	 * The first of the base classes that wraps the asset while bound to no asset itself, or nullptr. Unlike FindUnreflectedVerseAssetClass it
	 * never falls back to the asset's reflected class, so it tells whether an asset Verse doesn't declare can be wrapped.
	 *
	 * @param BaseClasses The Verse asset base classes accepted by the target property.
	 */
	VERSEASSETSEDITOR_API UClass* FindUnreflectedVerseAssetBaseClass(const FAssetData& AssetData, TConstArrayView<TObjectKey<UClass>> BaseClasses);

	/**
	 * Appends the asset classes the base classes wrap, bound to an asset or not, as roots of a search that includes subclasses.
	 *
	 * @param BaseClasses The Verse asset base classes accepted by the target property.
	 */
	VERSEASSETSEDITOR_API void GetVerseAssetRootClasses(TConstArrayView<TObjectKey<UClass>> BaseClasses, TArray<FTopLevelAssetPath>& OutAssetClasses);

	/**
	 * Creates a wrapper of VerseAssetClass, owned by Outer, initializes it from the asset's registry data and sets its asset reference.
	 * Marks all properties as overridden when prefab override tracking is enabled.
	 * The caller is responsible for assigning the wrapper to the property.
	 */
	VERSEASSETSEDITOR_API UVerseAssetPtr* NewVerseAsset(UObject* Outer, const UClass* VerseAssetClass, const FAssetData& AssetData);

	/**
	 * Assigns a new wrapper of VerseAssetClass to the property on every object edited through InPropertyHandle, optionally
	 * carrying matching parameter values over from the wrapper each one replaces (see CopyMatchingParams).
	 * Each wrapper is owned by the edited instance itself rather than its instance data object, so it stays a local subobject.
	 */
	VERSEASSETSEDITOR_API void SetPropertyToNewVerseAsset(
		const TSharedRef<IPropertyHandle>& InPropertyHandle,
		const UClass* VerseAssetClass,
		const FAssetData& AssetData,
		bool bCopyMatchingParams);

	/**
	 * The class to build the new wrapper from when replacing a wrapper of CurrentClass that has parameters enabled: the
	 * incoming asset's reflected class, but only if it shares at least one parameter with the current one.  Otherwise
	 * nullptr, leaving the assignment on the unreflected class, to avoid the overhead of generating a MID with all
	 * defaults.  Pair with CopyMatchingParams to carry the shared values over, or use ChooseWrapperClassForAssignment,
	 * which combines this with FindUnreflectedVerseAssetClass.
	 *
	 * @param BaseClasses The Verse asset base classes accepted by the target property.
	 */
	VERSEASSETSEDITOR_API UClass* FindParamPreservingClass(
		const UClass* CurrentClass,
		TConstArrayView<TObjectKey<UClass>> BaseClasses,
		const FSoftObjectPath& NewAssetPath);

	/**
	 * The wrapper class to build when assigning AssetData to a property, shared by the asset picker, the reference converter,
	 * and SetSlotAsset so they can't drift apart.  Normally FindUnreflectedVerseAssetClass, but when replacing a wrapper of
	 * CurrentClass that has parameters enabled, FindParamPreservingClass's result instead, with bOutCopyMatchingParams set to
	 * signal the caller should follow up with CopyMatchingParams from the old wrapper to the new one.
	 *
	 * @param CurrentClass The class of the wrapper being replaced, or null to not carry parameters over.
	 * @param BaseClasses The Verse asset base classes accepted by the target property.
	 * @return The class to build, or nullptr if the property accepts no wrapper for the asset.
	 */
	VERSEASSETSEDITOR_API UClass* ChooseWrapperClassForAssignment(
		const UClass* CurrentClass,
		TConstArrayView<TObjectKey<UClass>> BaseClasses,
		const FAssetData& AssetData,
		bool& bOutCopyMatchingParams);

	/**
	 * Copies every parameter the two wrappers share by displayed name and type, then pushes the copied values to the
	 * new wrapper's MID if it has one.  Returns how many were copied.
	 */
	VERSEASSETSEDITOR_API int32 CopyMatchingParams(const UObject* From, UObject* To);

	/**
	 * A Verse asset property on an object (e.g. a material slot on a mesh component), resolved for editing outside a
	 * details panel.  The slot edits below mirror the details panel:  each is one transaction, sends the owner the usual
	 * pre/post property change notifications (which is also what records prefab instance overrides), and chooses wrapper
	 * classes by the same rules as the asset picker and the Enable Parameters / Reset Parameters buttons.
	 *
	 * Supports properties declared as a Verse asset type or as a Verse interface that Verse asset classes implement.
	 */
	struct FVerseAssetSlot
	{
		UObject* Owner = nullptr;

		/** The property as declared on Owner:  ObjectProperty itself, or for a Verse ?asset slot, the FOptionalProperty around it. */
		const FProperty* Property = nullptr;

		/** The object property holding the wrapper pointer, the same as Property unless the slot is optional. */
		const FObjectProperty* ObjectProperty = nullptr;

		/** The Verse asset base classes the property accepts, the same set the asset picker uses. */
		TArray<TObjectKey<UClass>> BaseClasses;

		bool IsValid() const { return Owner && Property && ObjectProperty; }

		/** The wrapper the slot currently holds.  Null if there is none, including when an optional slot is unset. */
		VERSEASSETSEDITOR_API verse::asset* GetWrapper() const;
	};

	/** Resolves SlotName on Owner, matching either its Verse name or its UE property name.  False if no Verse asset property matches. */
	VERSEASSETSEDITOR_API bool FindVerseAssetSlot(UObject* Owner, FName SlotName, FVerseAssetSlot& OutSlot);

	/** The Verse names of Owner's material-typed properties. */
	VERSEASSETSEDITOR_API TArray<FName> GetMaterialSlotNames(const UObject* Owner);

	/**
	 * Whether the details panel inlines the reflected parameters of the Verse asset held by Property, per the
	 * Verse.UI.ShowVerseAssetParamsInline cvar:  0 never, 1 for properties declared as a material or as an interface
	 * materials implement, 2 for every asset type.
	 * An optional property is judged by the asset property it holds.
	 */
	VERSEASSETSEDITOR_API bool ShouldShowVerseAssetParamsInline(const FProperty* Property);

	/** True if the wrapper's class carries editable reflected parameters, i.e. the slot shows inline parameter rows. */
	VERSEASSETSEDITOR_API bool HasEnabledParams(const verse::asset* Wrapper);

	/**
	 * The reflected class Enable Parameters would switch the slot to:  the asset's own reflected class, when the slot isn't
	 * already on it and it carries editable parameters.  Null otherwise, including when the asset has no reflected class
	 * yet (needs a Verse compile).
	 */
	VERSEASSETSEDITOR_API UClass* FindParamsEnablingClass(const FVerseAssetSlot& Slot);

	/** What a slot's parameters controls can offer. */
	enum class EVerseAssetParamsState : uint8
	{
		/** The slot's asset carries no parameters, or the slot holds no asset. */
		Unavailable,
		/** The asset's reflected class does not exist yet and the next Verse compile generates it. */
		NeedsCompile,
		/** EnableSlotParams would switch the slot to the class FindParamsEnablingClass finds. */
		CanEnable,
		/** The slot shows inline parameter rows, and ResetSlotParams returns it to a plain reference. */
		Enabled,
		/** Slots sharing an asset, some Enabled and some CanEnable:  EnableSlotParams and ResetSlotParams each bring the remainder to one state. */
		Mixed
	};

	/** The parameters state of the slot's wrapper. */
	VERSEASSETSEDITOR_API EVerseAssetParamsState GetSlotParamsState(const FVerseAssetSlot& Slot, UClass*& OutEnablingClass);

	/**
	 * The parameters state shared by Slots, as one control editing all of them would offer it. 
	 */
	VERSEASSETSEDITOR_API EVerseAssetParamsState GetSlotsParamsState(TConstArrayView<FVerseAssetSlot> Slots, UClass*& OutEnablingClass);

	/** Same as the Enable Parameters button.  Returns false without changing anything if FindParamsEnablingClass finds nothing. */
	VERSEASSETSEDITOR_API bool EnableSlotParams(const FVerseAssetSlot& Slot);

	/** Same as the Material Parameters group's reset.  Returns false without changing anything if the slot has no enabled parameters. */
	VERSEASSETSEDITOR_API bool ResetSlotParams(const FVerseAssetSlot& Slot);

	/**
	 * Same as picking AssetData in the slot's asset picker.  With bPreserveMatchingParams, a slot with parameters enabled
	 * keeps them when the incoming asset shares any, and carries the shared values over (see ChooseWrapperClassForAssignment).
	 */
	VERSEASSETSEDITOR_API bool SetSlotAsset(const FVerseAssetSlot& Slot, const FAssetData& AssetData, bool bPreserveMatchingParams);

	/** The displayed (unqualified) names of the wrapper's editable parameters.  Names ambiguous across interfaces are omitted. */
	VERSEASSETSEDITOR_API TArray<FName> GetParamNames(const verse::asset* Wrapper);

	/** Exports a parameter's value as property text, e.g. "0.500000" for a float.  False if the wrapper has no such parameter. */
	VERSEASSETSEDITOR_API bool GetParamValueAsText(const verse::asset* Wrapper, FName ParamName, FString& OutValue);

	/**
	 * Imports a parameter's value from property text (the format GetParamValueAsText produces), as one transaction that
	 * notifies the wrapper, which records the override and pushes the value to its MID.  If the slot holds a wrapper its
	 * owner doesn't own (e.g. a prefab template's), the slot first gets one of its own carrying the same values, so the edit
	 * doesn't reach other objects sharing the wrapper.  False, changing nothing, if the slot has no such parameter or the
	 * text doesn't import.
	 */
	VERSEASSETSEDITOR_API bool SetParamValueFromText(const FVerseAssetSlot& Slot, FName ParamName, const FString& Value);

	/**
	 * Reads a Verse `color` or `color_alpha` parameter.  Colors need this rather than text, since FVColor's fields carry
	 * mangled names (__verse_0x35184040_R), making it impractical to propagate them as a text version of the FVColor struct.
	 * False if the wrapper has no such color parameter.
	 */
	VERSEASSETSEDITOR_API bool GetColorParamValue(const verse::asset* Wrapper, FName ParamName, FLinearColor& OutValue);

	/**
	 * Writes a Verse `color` or `color_alpha` parameter.  False if the slot has no such color parameter.
	 */
	VERSEASSETSEDITOR_API bool SetColorParamValue(const FVerseAssetSlot& Slot, FName ParamName, const FLinearColor& Value);
}
