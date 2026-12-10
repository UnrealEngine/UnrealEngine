// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioEditorScriptingUtils.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicEventCollection.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

class FProperty;
class UScriptStruct;

namespace UE::Subsonic
{
	class USubsonicEditorSubsystem;
	class USubsonicEventCollection;
	struct FSubsonicAudioHandleDescription;
	struct FSubsonicActionDescription;
	struct FSubsonicParameterDescription;
	struct FSubsonicRemovedBinding;
}

// Helpers the scripting subsystem's source files share. Defined in SubsonicEventCollectionEditorSubsystem.cpp.
namespace UE::Subsonic::EventCollectionEditorSubsystemPrivate
{
	using namespace UE::Audio::EditorScripting;

	enum class EAssetAccess : uint8
	{
		Read,
		Write
	};

	USubsonicEditorSubsystem* GetSubsonicEditorSubsystem();

	bool ValidateCollection(const TCHAR* FunctionName, const USubsonicEventCollection* Collection, EAssetAccess Access);

	bool ValidateEventName(const TCHAR* FunctionName, const TCHAR* ArgumentName, FName EventName);

	Core::FEventHandle MakeEventHandle(const USubsonicEventCollection& Collection, FName EventName);

	void RaiseMissingEventError(const TCHAR* FunctionName, const USubsonicEventCollection& Collection, FName EventName);

	void RaiseInheritedEventError(const TCHAR* FunctionName, const USubsonicEventCollection& Collection, FName EventName);

	// Returns the event Collection defines itself, raising when it is inherited or missing.
	Core::FSubsonicEvent* FindLocalEvent(const TCHAR* FunctionName, USubsonicEventCollection& Collection, FName EventName);

	bool ValidateActionIndex(const TCHAR* FunctionName, const Core::FSubsonicEvent& Event, FName EventName, int32 ActionIndex);

	// Raises when the action at ActionIndex failed to load, so it has no type to edit. ActionIndex must pass ValidateActionIndex first.
	bool ValidateActionLoaded(const TCHAR* FunctionName, const Core::FSubsonicEvent& Event, FName EventName, int32 ActionIndex);

	// One undoable edit. Child collections hold copies of the values they inherit, so they are refreshed in the same transaction.
	void TransactCollection(USubsonicEventCollection& Collection, const FText& Description, TFunctionRef<void(Core::FSubsonicEventCollectionDefinition&)> Edit);

	// Lets the action react to the edit, then drops bindings the edit left without a target and rebinds the rest.
	void FinishActionEdit(USubsonicEventCollection& Collection, Core::FSubsonicEventCollectionDefinition& Definition, const Core::FActionHandle& ActionHandle);

	bool IsEditableProperty(const FProperty& Property);

	// Fills OutDescription's InstancedMixProperties from an Activate Mix's instanced mix; leaves it empty for any other action.
	// Defined in SubsonicEventCollectionEditorSubsystem_Sound.cpp.
	void DescribeInstancedMix(const Core::FSubsonicEventActionDefinition& ActionDefinition, FSubsonicActionDescription& OutDescription);

	// Raises when a collection parameter or audio object holds EventName, as they share one namespace with events.
	bool ValidateEventNameIsFree(const TCHAR* FunctionName, const Core::FSubsonicEventCollectionDefinition& Definition, FName EventName);

	// Parameters, bindings and sound. Defined in SubsonicEventCollectionEditorSubsystem.cpp.

	// Removes stale bindings without prompting, logging each, and returns them.
	Core::BindingUtils::FStaleBindingsMap RemoveAndLogStaleBindings(const USubsonicEventCollection& Collection, Core::FSubsonicEventCollectionDefinition& Definition);

	// Finds a binding of Action on Path, on a path that holds it or on one inside it.
	bool FindOverlappingBinding(const Core::FSubsonicEventActionBase& Action, const FString& Path, FName& OutParameter, FString& OutBoundPath);

	bool IsAudioHandleType(const UScriptStruct* Struct);

	// The paths Path passes through: "A", "A.B" and "A.B[0]" for "A.B[0].C".
	TArray<FString> GetEnclosingPaths(const FString& Path);

	// Whether every array index in Path is spelled as bindings spell it.
	bool HasCanonicalIndices(const FString& Path);

	const UScriptStruct* GetStructType(const FProperty* Property);

	// The index of the entry whose playback values Path writes, inside the container at EnclosingPath, or INDEX_NONE.
	int32 FindEntryDataIndex(const FString& Path, const FString& EnclosingPath, const FProperty* EnclosingProperty);

	// Whether the details panel edits Property. A property bag entry or a container's element follows the member that holds it.
	bool IsEditableInEditor(const FProperty& Property);

	// A script may only point at assets the user can read. Values left as they were (OldAddress, when known) aren't checked.
	bool ValidateReferencedAssetsReadable(const TCHAR* FunctionName, const FProperty& Property, const void* Address, const void* OldAddress, const FString& Path);

	FString JoinEditablePropertyNames(const UScriptStruct& ActionType);

	// Defined in SubsonicEventCollectionEditorSubsystem_Parameters.cpp.

	// The collection's own and inherited parameters, audio objects left out, sorted by name.
	void DescribeCollectionParameters(const USubsonicEventCollection& Collection, TArray<FSubsonicParameterDescription>& OutParameters);

	// The parameters of Event, which comes from InheritedFrom when it is set, sorted by name.
	void DescribeEventParameters(const Core::FSubsonicEvent& Event, const FString& InheritedFrom, TArray<FSubsonicParameterDescription>& OutParameters);

	// Conforms Value, a sound container Property holds, so it holds only what its mode plays. Leaves any other value as it is.
	void ConformSoundContainerValue(const FProperty& Property, void* Value);

	// Sends the edited action's values to the audition of the Event Collection Editor open on Collection, if it runs.
	// Defined in SubsonicEventCollectionEditorSubsystem_Audition.cpp.
	void PushActionToOpenAudition(const USubsonicEventCollection& Collection, const Core::FActionHandle& ActionHandle);

	// Adds a removed binding of Collection to OutRemoved for each entry of StaleBindings.
	void AppendRemovedBindings(USubsonicEventCollection& Collection, const Core::BindingUtils::FStaleBindingsMap& StaleBindings, TArray<FSubsonicRemovedBinding>& OutRemoved);

	// Defined in SubsonicEventCollectionEditorSubsystem_AudioHandles.cpp.

	// The collection's own and inherited audio handles, sorted by name.
	void DescribeAudioHandles(const USubsonicEventCollection& Collection, TArray<FSubsonicAudioHandleDescription>& OutHandles);
} // namespace UE::Subsonic::EventCollectionEditorSubsystemPrivate
