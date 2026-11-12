// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Guid.h"
#include "NiagaraRendererProperties.h"
#include "Templates/SubclassOf.h"
#include "UObject/Object.h"

#include "NiagaraEditApiRenderers.generated.h"

class UNiagaraSystem;

/**
 * Renderers of an emitter in a system: the objects that draw its particles, such as sprites, meshes or ribbons, listed in stack order.
 *
 * A renderer is a UObject; its settings, including whether it is enabled, are properties set with set_editor_property, and its attribute
 * bindings go through parameter_bindings. An emitter is addressed by its handle id within the system, and works for standard and
 * lightweight emitters alike. A renderer of a standard emitter belongs to the version the handle selects.
 *
 * A failure raises and leaves the asset unchanged. A write is one undo step, titled as the stack titles the same edit.
 */
UCLASS()
class UNiagaraEditApiRenderers : public UObject
{
	GENERATED_BODY()

public:
	/** In stack order. */
	UFUNCTION(meta = (PythonCallable))
	TArray<UNiagaraRendererProperties*> GetRenderers(const UNiagaraSystem* System, FGuid EmitterHandleId) const;

	/** The classes the stack offers to add to this emitter: ones this editor allows, and for a lightweight emitter only those it can run. */
	UFUNCTION(meta = (PythonCallable))
	TArray<TSubclassOf<UNiagaraRendererProperties>> GetRendererClasses(const UNiagaraSystem* System, FGuid EmitterHandleId) const;

	/**
	 * Adds a renderer of RendererClass at Index in stack order, -1 appending, with the editor's default material or mesh. On a standard
	 * emitter, attributes it needs that the spawn script does not write are added to the spawn script, as the stack does.
	 */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraRendererProperties* AddRenderer(UNiagaraSystem* System, FGuid EmitterHandleId, TSubclassOf<UNiagaraRendererProperties> RendererClass, int32 Index = -1, bool bShouldTransact = true);

	/** Renderers inherited from the parent emitter can only be removed there. */
	UFUNCTION(meta = (PythonCallable))
	void RemoveRenderer(UNiagaraRendererProperties* Renderer, bool bShouldTransact = true);

	/** Moves the renderer so it ends up at Index in stack order. Inherited renderers can only be moved in the parent emitter. */
	UFUNCTION(meta = (PythonCallable))
	void MoveRenderer(UNiagaraRendererProperties* Renderer, int32 Index, bool bShouldTransact = true);

	/**
	 * Resets a renderer inherited from the parent emitter to the parent's settings. The renderer is replaced by a new object at the same index,
	 * keeping its custom display name and note; use the returned renderer from then on.
	 */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraRendererProperties* ResetRendererToBase(UNiagaraRendererProperties* Renderer, bool bShouldTransact = true);
};
