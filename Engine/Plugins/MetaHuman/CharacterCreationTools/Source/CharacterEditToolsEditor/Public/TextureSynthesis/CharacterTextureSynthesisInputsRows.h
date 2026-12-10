// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Internationalization/Text.h"
#include "MaterialEdit/Customization/CharacterMaterialEditParameterDetails.h"
#include "Misc/NotNull.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

class FDetailWidgetRow;
class IDetailChildrenBuilder;
class IDetailGroup;
class IPropertyHandle;
class UCharacterEditTextureSynthesisTool;
class UClass;
class UScriptStruct;

namespace UE::TextureSynthesis
{
	class FTextureSynthesisSession;
	class ITextureSynthesisModel;
}

/**
 * What the rows of one texture synthesis inputs property in a material edit panel are drawn for: the texture synthesis tools
 * of the panel's character, of which the one whose active appearance reads its inputs from the property
 * (FCharacterMaterialEditTextureSynthesisMapping::InputsProperty) serves the rows, with its texture synthesis session and loaded model. The rows
 * show only while such a tool is active, so appearances of other models, or without texture synthesis, show the panel
 * without them. Shared by the rows of the property; game thread only.
 */
class FCharacterTextureSynthesisInputsContext
{
public:
	UE_API FCharacterTextureSynthesisInputsContext(TArray<TWeakObjectPtr<UCharacterEditTextureSynthesisTool>> InTools, FName InPropertyPath);

	/** The tool whose active appearance reads its inputs from the property, or null. */
	UE_API UCharacterEditTextureSynthesisTool* FindTool() const;

	/** Whether the rows are shown: a tool's active appearance reads its inputs from the property. */
	UE_API bool IsShown() const;

	/** The texture synthesis session of FindTool() once its model is ready; null while it loads, failed or there is no such tool. */
	UE_API TSharedPtr<UE::TextureSynthesis::FTextureSynthesisSession> GetReadySession() const;

	/**
	 * The loaded model of the ready session, for the queries of its kind's UI through ITextureSynthesisModel::
	 * GetExtension; null until it is ready. The returned pointer keeps the model alive while it is used.
	 */
	UE_API TSharedPtr<const UE::TextureSynthesis::ITextureSynthesisModel> GetReadyModel() const;

	/** Why the model is not ready (unavailable, loading, failed); empty once it is. */
	UE_API FText GetStatusText() const;

	/** The property's dot-path in the config's property bag. */
	FName GetPropertyPath() const
	{
		return PropertyPath;
	}

private:
	TArray<TWeakObjectPtr<UCharacterEditTextureSynthesisTool>> Tools;
	FName PropertyPath;
};

/** What a row builder gets to add the rows of one texture synthesis inputs property. References are only valid during the call. */
struct FCharacterTextureSynthesisInputsRowArgs
{
	IDetailChildrenBuilder& ChildBuilder;

	/** The group to add the rows to; null adds them to ChildBuilder. */
	IDetailGroup* ParentGroup = nullptr;

	/** Handle of the inputs property, a value of the registered struct. */
	TSharedRef<IPropertyHandle> InputsHandle;

	/** The tool, session and model the rows are drawn for; the rows may keep it. */
	TSharedRef<FCharacterTextureSynthesisInputsContext> Context;

	/** Optional host defaults for reset-to-default of property rows; may be empty. */
	const FCharacterMaterialEditParameterDetails::FMakePropertyReset& MakePropertyReset;

	/**
	 * Adds a custom row for the inputs, shown while Context->IsShown(). The row names the inputs property, so copy and
	 * paste carry the whole value; the builder sets its name and value content and its reset to default.
	 */
	UE_API FDetailWidgetRow& AddRow(const FText& InFilterString) const;
};

/** Adds the rows of one inputs property; FCharacterTextureSynthesisInputsRowArgs::AddRow adds each. */
using FCharacterTextureSynthesisInputsRowBuilder = TFunction<void(const FCharacterTextureSynthesisInputsRowArgs&)>;

/**
 * The texture synthesis inputs structs (those of the models' UTextureSynthesisConfig::GetInputsStruct, derived from
 * FTextureSynthesisInputsBase) and the rows the material edit details panels draw for them. Registering a struct makes
 * it a material edit leaf value of the texture synthesis mapping (FCharacterMaterialEditLeafStructRegistry, not offered
 * to direct mappings), so a property of it that an appearance names as its inputs is drawn as one value: a status row
 * while the model is not ready, then the struct's row builder's rows, or without one the struct's own property rows.
 * This part knows no model: a model kind's editor module registers the builder of its inputs struct
 * (CharacterEditToolsEditor registers the stylized one) on startup and unregisters on shutdown, because the registries
 * keep raw struct pointers; every other kind the class pickers offer gets its property rows (RegisterDefaultRows). Game
 * thread only.
 */
class FCharacterTextureSynthesisInputsRowRegistry
{
public:
	UE_API static FCharacterTextureSynthesisInputsRowRegistry& Get();

	/**
	 * Registers InStruct as texture synthesis inputs drawn by InBuilder, or by its property rows when InBuilder is empty;
	 * replaces an earlier registration. False, with a warning, when InStruct does not derive from FTextureSynthesisInputsBase.
	 */
	UE_API bool Register(TNotNull<const UScriptStruct*> InStruct, FCharacterTextureSynthesisInputsRowBuilder InBuilder = {});

	/**
	 * Registers the default rows (no builder) for the inputs struct of each config class of InConfigClasses (non-abstract
	 * UTextureSynthesisConfig classes) that has nothing registered yet, so that a model kind needs no editor code for its
	 * rows; a kind's builder, registered before or after, replaces them. Returns the structs it registered. The editor
	 * module runs it once the engine is initialized for every model kind the class pickers offer.
	 */
	UE_API TArray<const UScriptStruct*> RegisterDefaultRows(TConstArrayView<const UClass*> InConfigClasses);

	/** Removes the registration of InStruct and the leaf value and rows it made. */
	UE_API void Unregister(TNotNull<const UScriptStruct*> InStruct);

	/** Whether InStruct is registered, with or without a row builder. */
	UE_API bool IsRegistered(const UScriptStruct* InStruct) const;

	/** The row builder of InStruct; null when it is not registered or is drawn by its property rows. */
	UE_API const FCharacterTextureSynthesisInputsRowBuilder* FindBuilder(const UScriptStruct* InStruct) const;

	/** Adds a property row per field of the inputs, as the rows of a struct without a row builder. */
	UE_API static void AddDefaultRows(const FCharacterTextureSynthesisInputsRowArgs& InArgs);

private:
	FCharacterTextureSynthesisInputsRowRegistry() = default;

	TMap<const UScriptStruct*, FCharacterTextureSynthesisInputsRowBuilder> Builders;
};

#undef UE_API
