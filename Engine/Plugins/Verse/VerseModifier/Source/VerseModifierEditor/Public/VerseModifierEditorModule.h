// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"

class SWidget;
class UClass;
class UVerseModifierStackImpl;

// Called when a modifier verse subclass is picked from the modifier picker.
using FOnModifierClassPicked = TDelegate<void(UClass*)>;

// Factory that builds a modifier picker widget for a specific UVerseModifierStackImpl subclass.
// Given the callback to invoke when a modifier class is chosen, it returns the picker widget.
using FOnGetModifierPicker = TDelegate<TSharedRef<SWidget>(FOnModifierClassPicked)>;

class FVerseModifierEditorModule : public IModuleInterface
{
public:
	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	// Register (or replace) the picker factory used for modifier stacks whose implementation is
	// InImplClass. The factory also serves stacks whose implementation derives from InImplClass,
	// unless a more-derived class has its own registration (see FindModifierPickerFactory).
	VERSEMODIFIEREDITOR_API void RegisterModifierPickerFactory(TSubclassOf<UVerseModifierStackImpl> InImplClass, FOnGetModifierPicker InFactory);

	// Unregister a previously-registered picker factory.
	VERSEMODIFIEREDITOR_API void UnregisterModifierPickerFactory(TSubclassOf<UVerseModifierStackImpl> InImplClass);

	// Find the nearest picker factory registered for InImplClass, walking up the superclass chain to
	// UVerseModifierStackImpl. Returns an unbound delegate if InImplClass is null or nothing matches.
	VERSEMODIFIEREDITOR_API FOnGetModifierPicker FindModifierPickerFactory(TSubclassOf<UVerseModifierStackImpl> InImplClass) const;

private:
	FName ModifierStackClassName;
	FName ModifierStackEntryClassName;

	// Map of modifier stack implementation subclass to its registered picker factory. Keyed by raw
	// UClass* (not TObjectKey) so registration/lookup never touches GUObjectArray - native UClass
	// objects are permanent, and building an object key from one during shutdown can assert once the
	// class has been removed from the global object array.
	TMap<UClass*, FOnGetModifierPicker> ImplClassToPickerFactory;
};
