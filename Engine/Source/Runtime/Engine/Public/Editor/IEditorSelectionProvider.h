// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR

class AActor;
class UActorComponent;
class UObject;
class UClass;

/**
 * Editor-side actor/object selection operations callable from the runtime Engine module.
 *
 * USelection / FSelectionIterator do not cross this boundary; operations use plain types:
 *   - discrete (de)select             -> SelectActor / SelectNone
 *   - notify                          -> NoteSelectionChange
 *   - iterate selected actors         -> GetSelectedActors(TArray<AActor*>&)
 *   - top selected object of a type   -> GetFirstSelectedObjectOfClass
 *   - batch select                    -> BeginBatchSelectActors / EndBatchSelectActors
 *
 * Defaults are included so call sites stay byte-identical.
 */
class IEditorSelectionProvider
{
public:
	virtual ~IEditorSelectionProvider() = default;

	/** GEditor->SelectActor(...). */
	virtual void SelectActor(AActor* Actor, bool bInSelected, bool bNotify, bool bSelectEvenIfHidden = false, bool bForceRefresh = false) = 0;

	/** GEditor->SelectComponent(...). */
	virtual void SelectComponent(UActorComponent* Component, bool bInSelected, bool bNotify, bool bSelectEvenIfHidden = false) = 0;

	/** GEditor->SelectNone(...). */
	virtual void SelectNone(bool bNoteSelectionChange, bool bDeselectBSPSurfs, bool bWarnAboutManyActors = true) = 0;

	/** GEditor->NoteSelectionChange(...). */
	virtual void NoteSelectionChange(bool bNotify = true) = 0;

	/**
	 * Fills OutActors with the currently-selected actors, in selection order.
	 * Replaces the GEditor->GetSelectedActorIterator() / *GetSelectedActors() iteration sites.
	 */
	virtual void GetSelectedActors(TArray<AActor*>& OutActors) const = 0;

	/**
	 * Returns the top-of-stack selected object that IsA(ObjectClass), or null.
	 * Replaces GEditor->GetSelectedObjects()->GetTop<T>().
	 */
	virtual UObject* GetFirstSelectedObjectOfClass(const UClass* ObjectClass) const = 0;

	/** GEditor->GetSelectedActors()->BeginBatchSelectOperation(). */
	virtual void BeginBatchSelectActors() = 0;

	/** GEditor->GetSelectedActors()->EndBatchSelectOperation(bNotify). */
	virtual void EndBatchSelectActors(bool bNotify = true) = 0;
};

ENGINE_API void SetEditorSelectionProvider(IEditorSelectionProvider* InProvider);
ENGINE_API IEditorSelectionProvider* GetEditorSelectionProvider();

#endif // WITH_EDITOR
