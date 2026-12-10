// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditApi/NiagaraEditApiParameterBindingHandle.h"
#include "Misc/Guid.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraRendererProperties.h"
#include "Templates/SubclassOf.h"
#include "UObject/Object.h"

#include "NiagaraEditApiRenderers.generated.h"

class UNiagaraSystem;

/** A parameter of a renderer's materials that the renderer can set, from renderers.get_material_parameters. */
USTRUCT(meta = (ScriptName = "NiagaraMaterialParameterDescriptor"))
struct FNiagaraApiMaterialParameterDescriptor
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FName Name;

	/** Scalar, Vector, DoubleVector, Texture or StaticSwitch. */
	UPROPERTY(meta = (PythonReadOnly))
	FString ParameterType;

	/** The material's description of the parameter, often empty. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Description;

	/** Whether the renderer has an entry for it, which Handle then addresses. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bAdded = false;

	UPROPERTY(meta = (PythonReadOnly))
	FNiagaraParameterBindingHandle Handle;
};

/**
 * Renderers of an emitter in a system: the objects that draw its particles, such as sprites, meshes or ribbons, listed in stack order.
 *
 * A renderer is a UObject; its settings, including whether it is enabled, are properties set with set_editor_property, and its attribute
 * bindings go through parameter_bindings. An emitter is addressed by its handle, one of system.get_editor_property("emitter_handles"),
 * and works for standard and lightweight emitters alike. A renderer of a standard emitter belongs to the version the handle selects.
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
	TArray<UNiagaraRendererProperties*> GetRenderers(const UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle) const;

	/** The classes the stack offers to add to this emitter: ones this editor allows, and for a lightweight emitter only those it can run. */
	UFUNCTION(meta = (PythonCallable))
	TArray<TSubclassOf<UNiagaraRendererProperties>> GetRendererClasses(const UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle) const;

	/**
	 * Adds a renderer of RendererClass at Index in stack order, -1 appending, with the editor's default material or mesh. On a standard
	 * emitter, attributes it needs that the spawn script does not write are added to the spawn script, as the stack does.
	 */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraRendererProperties* AddRenderer(UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, TSubclassOf<UNiagaraRendererProperties> RendererClass, int32 Index = -1, bool bShouldTransact = true);

	/**
	 * Adds a copy of Source, a renderer of any emitter, at Index in stack order, -1 appending. The copy duplicates everything the source owns
	 * and is never taken for the source or a parent's renderer. Its custom display name and note come with it unless the source belongs to
	 * another lightweight emitter. Attributes it needs are added as add_renderer adds them. Raises for a class this emitter cannot run or this
	 * editor hides.
	 */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraRendererProperties* CopyRenderer(UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle, const UNiagaraRendererProperties* Source, int32 Index = -1, bool bShouldTransact = true);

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

	/**
	 * The parameters of the renderer's materials the renderer can set: global scalar, vector, double vector and texture parameters, and
	 * static switches. Sorted by name. A renderer sets only the ones it has an entry for, added with add_material_parameter. Raises for a
	 * renderer class without material parameters.
	 */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraApiMaterialParameterDescriptor> GetMaterialParameters(UNiagaraRendererProperties* Renderer) const;

	/**
	 * Adds an entry that sets the material parameter, starting unbound with the material's default, and returns its binding handle for
	 * parameter_bindings: set_binding to drive it from a Niagara parameter, set_constant for a fixed value. Returns the existing entry's
	 * handle, unchanged, when there is one. Raises for a name get_material_parameters does not list.
	 */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraParameterBindingHandle AddMaterialParameter(UNiagaraRendererProperties* Renderer, FName MaterialParameterName, bool bShouldTransact = true);

	/** Removes the renderer's entry for the material parameter, so the material's own value applies. Raises when there is none. Invalidates handles to later entries. */
	UFUNCTION(meta = (PythonCallable))
	void RemoveMaterialParameter(UNiagaraRendererProperties* Renderer, FName MaterialParameterName, bool bShouldTransact = true);
};
