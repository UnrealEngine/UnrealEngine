// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "ImageCore.h"
#include "StructUtils/StructView.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/NameTypes.h"

namespace UE::TextureSynthesis
{
class FTextureSynthesisGPUImage;
class IResourceSource;
struct FHeadMeshView;

/**
 * A texture request that a model runs on a task (ITextureSynthesisModel::StartTextureSynthesisRequestAsync,
 * FTextureModel::StartTexture). It holds everything the request reads, so the model object may change, or be destroyed, while it runs. Only a model
 * makes requests, each kind its own subclass tagged with a kind no other kind can claim (IsOfKind); its FinishRequest
 * takes the requests of its own kind and object only.
 */
class FTextureRequestTask
{
public:
	virtual ~FTextureRequestTask() = default;

	/** True when the request has ended, with or without success. Any thread. */
	virtual bool IsDone() const = 0;

	/** Blocks the calling thread until IsDone. Not on the game thread when rendering is not threaded. */
	virtual void Wait() const = 0;

	/** The time the start of the request took on the game thread. */
	virtual double GetStartGameThreadSeconds() const = 0;

	/** The number the log lines of this request carry ("request #N"), unique in the process; 0 when unknown. */
	virtual uint32 GetRequestId() const
	{
		return 0;
	}

	/**
	 * Whether the request was made by the kind whose tag is InKind (see the constructor). A FinishRequest checks it before
	 * it reads the request as its own type.
	 */
	bool IsOfKind(const void* InKind) const
	{
		return Kind == InKind;
	}

	UE_NONCOPYABLE(FTextureRequestTask)

protected:
	/**
	 * For the request types of the model kinds, which may live outside this module. InKind is the address of a variable
	 * private to the kind's implementation, so that no other kind can make a request that passes for one of its own. The
	 * variable must not be const (for example a non-const uint8 at namespace scope in its .cpp): a linker may fold equal
	 * read-only constants of different kinds into one address (MSVC /Gw with /OPT:ICF), but never writable data.
	 */
	explicit FTextureRequestTask(const void* InKind)
		: Kind(InKind)
	{
	}

private:
	const void* Kind = nullptr;
};

/**
 * A texture synthesis model as a host drives it, whatever its kind: UTextureSynthesisConfig::CreateModel makes one, and
 * the config names its inputs struct, options struct and outputs. Call sequence: Load, SetHeadMesh, then
 * StartTextureSynthesisRequestAsync and, once the request IsDone on a later tick, FinishRequest; UpdateHeadMesh after an edit of the head shape.
 *
 * What only one kind offers (for example the color pickers of the stylized model) is an extension: GetExtension<T>()
 * returns the model as T when the model implements it, null otherwise. An extension type T declares
 * static FName GetExtensionName().
 *
 * Threads: Load may run on any thread for a new object that no other thread uses; every other function runs on the
 * game thread.
 */
class ITextureSynthesisModel
{
public:
	virtual ~ITextureSynthesisModel() = default;

	/**
	 * Loads the model from Source (null: the default model source of the process) with Options, a value of the config's
	 * options struct (empty: the defaults). Clears any earlier state first. On failure the object is not valid.
	 */
	virtual bool Load(TSharedPtr<const IResourceSource> Source, FConstStructView Options, FString& OutError) = 0;

	/** Sets the head the textures are made for. The model's options may restrict which heads it accepts. */
	virtual bool SetHeadMesh(const FHeadMeshView& Mesh, FString& OutError) = 0;

	/** A new shape of the current head: the same topology, so the same triangle count and corner order. */
	virtual bool UpdateHeadMesh(const FHeadMeshView& Mesh, FString& OutError) = 0;

	/**
	 * Starts a request for Outputs (names of the config's outputs enum entries) from Inputs, a value of the config's
	 * inputs struct, which is copied. Null with OutError when a check fails, for example for an output name the model
	 * does not make.
	 */
	virtual TSharedPtr<FTextureRequestTask> StartTextureSynthesisRequestAsync(
		FConstStructView Inputs,
		TConstArrayView<FName> Outputs,
		FString& OutError) = 0;

	/** Takes the result of a request of this object that IsDone: one image per requested output, keyed by its name. Once per request. */
	virtual bool FinishRequest(FTextureRequestTask& Task, TMap<FName, FImage>& OutImages, FString& OutError) = 0;

	/**
	 * Starts a request whose outputs may stay in GPU memory: FinishGPUResidentRequest then returns those as GPU images and
	 * reads nothing back. A kind that makes its outputs on the CPU keeps this default, a request as
	 * StartTextureSynthesisRequestAsync starts it.
	 */
	virtual TSharedPtr<FTextureRequestTask> StartGPUResidentRequestAsync(FConstStructView Inputs, TConstArrayView<FName> Outputs, FString& OutError)
	{
		return StartTextureSynthesisRequestAsync(Inputs, Outputs, OutError);
	}

	/**
	 * Takes the result of a request that StartGPUResidentRequestAsync started: each requested output once, either in
	 * OutImages or, when it stayed in GPU memory, in OutGPUImages. The default gives every output on the CPU.
	 */
	virtual bool FinishGPUResidentRequest(FTextureRequestTask& Task, TMap<FName, FImage>& OutImages, TMap<FName, TSharedRef<const FTextureSynthesisGPUImage>>& OutGPUImages,
		FString& OutError)
	{
		OutGPUImages.Reset();
		return FinishRequest(Task, OutImages, OutError);
	}

	/** The version of the loaded model; empty when not valid. */
	virtual FString GetModelVersion() const = 0;

	/**
	 * Identifies the model content that a Load of Source gives, without loading it: a value that changes with anything
	 * that changes the outputs for the same inputs, options and head. A host keys stored textures with it, so that it
	 * tells a texture of another model also without a loaded model. Any thread. False with OutError when Source cannot be
	 * read. Every kind implements it: a host refuses a model whose content version it cannot read.
	 */
	virtual bool ReadContentVersion(const TSharedRef<const IResourceSource>& Source, FString& OutVersion, FString& OutError) const = 0;

	/**
	 * Whether the outputs depend on a head (SetHeadMesh): a model that makes its textures in a fixed UV layout from the
	 * inputs alone needs none, and a host does not wait for a head or read one for it.
	 */
	virtual bool RequiresHeadMesh() const
	{
		return true;
	}

	/** Whether the model renders (the stylized model runs its chain on the GPU): a process that cannot render does not load it. */
	virtual bool RequiresRendering() const
	{
		return true;
	}

	/** The name the log lines of this object give it, for example the asset name of the character it makes textures for. */
	virtual void SetLogName(const FString& InLogName)
	{
	}

	virtual bool IsValid() const = 0;

	/** This model as the extension ExtensionType, or null when the model does not implement it. */
	template <typename ExtensionType>
	ExtensionType* GetExtension()
	{
		return static_cast<ExtensionType*>(const_cast<void*>(FindExtension(ExtensionType::GetExtensionName())));
	}

	template <typename ExtensionType>
	const ExtensionType* GetExtension() const
	{
		return static_cast<const ExtensionType*>(FindExtension(ExtensionType::GetExtensionName()));
	}

protected:
	/**
	 * The object that implements the extension named InExtensionName, as a pointer of that extension's type; null when
	 * there is none. Const, as the queries of an extension are; the non-const GetExtension gives the same object.
	 */
	virtual const void* FindExtension(FName InExtensionName) const
	{
		return nullptr;
	}
};
}
