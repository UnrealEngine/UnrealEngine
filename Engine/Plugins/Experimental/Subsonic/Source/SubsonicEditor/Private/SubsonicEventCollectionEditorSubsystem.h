// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Internationalization/Text.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#include "SubsonicEventCollectionEditorSubsystem.generated.h"

class UScriptStruct;
class USoundWave;

namespace UE::Subsonic
{
	class USubsonicEventCollection;

	USTRUCT(meta = (PythonType))
	struct FSubsonicActionTypeDescription
	{
		GENERATED_BODY()

		UPROPERTY(meta = (PythonReadOnly))
		TObjectPtr<UScriptStruct> Type;

		/** The name the Add Action menu shows, such as "Play Source". */
		UPROPERTY(meta = (PythonReadOnly))
		FText DisplayName;

		/** The Add Action menu group, such as "Generator Source". */
		UPROPERTY(meta = (PythonReadOnly))
		FString Category;
	};

	USTRUCT(meta = (PythonType))
	struct FSubsonicAudioHandleSlotDescription
	{
		GENERATED_BODY()

		/** The action member that addresses an audio object, such as "Handle". */
		UPROPERTY(meta = (PythonReadOnly))
		FName MemberPath;

		/** The kind of audio object it addresses, such as a Source. */
		UPROPERTY(meta = (PythonReadOnly))
		TObjectPtr<UScriptStruct> HandleType;

		/** The audio object's name. None until one is set with SetActionAudioHandle; the action does nothing without it. */
		UPROPERTY(meta = (PythonReadOnly))
		FName HandleName;
	};

	USTRUCT(meta = (PythonType))
	struct FSubsonicActionDescription
	{
		GENERATED_BODY()

		UPROPERTY(meta = (PythonReadOnly))
		TObjectPtr<UScriptStruct> Type;

		UPROPERTY(meta = (PythonReadOnly))
		FText DisplayName;

		UPROPERTY(meta = (PythonReadOnly))
		bool bIsEnabled = true;

		/** Editable properties, exported as text. A struct's text names its members, which SetActionProperty can address. */
		UPROPERTY(meta = (PythonReadOnly))
		TMap<FName, FString> Properties;

		/** Property path to the parameter it is bound to. */
		UPROPERTY(meta = (PythonReadOnly))
		TMap<FName, FName> Bindings;

		/** The audio objects the action addresses, such as the Source a Play Source plays on. */
		UPROPERTY(meta = (PythonReadOnly))
		TArray<FSubsonicAudioHandleSlotDescription> AudioHandles;
	};

	USTRUCT(meta = (PythonType))
	struct FSubsonicEventDescription
	{
		GENERATED_BODY()

		UPROPERTY(meta = (PythonReadOnly))
		FName Name;

		/** A private event runs only from this collection's own actions, not from Blueprint or code. */
		UPROPERTY(meta = (PythonReadOnly))
		bool bIsPublic = true;

		/** Defined only by a parent collection, so it is read-only here until overridden. */
		UPROPERTY(meta = (PythonReadOnly))
		bool bIsInherited = false;

		/** Defined locally and by a parent collection. */
		UPROPERTY(meta = (PythonReadOnly))
		bool bIsOverridden = false;

		/** The parent collection an inherited event comes from. Empty for a local event. */
		UPROPERTY(meta = (PythonReadOnly))
		FString InheritedFrom;

		UPROPERTY(meta = (PythonReadOnly))
		FText Description;

		UPROPERTY(meta = (PythonReadOnly))
		TArray<FSubsonicActionDescription> Actions;
	};

	USTRUCT(meta = (PythonType))
	struct FSubsonicEventCollectionDescription
	{
		GENERATED_BODY()

		UPROPERTY(meta = (PythonReadOnly))
		FString Asset;

		/** Collections this one directly inherits events and parameters from. */
		UPROPERTY(meta = (PythonReadOnly))
		TArray<TObjectPtr<USubsonicEventCollection>> Parents;

		/** Local and inherited events, sorted by name. */
		UPROPERTY(meta = (PythonReadOnly))
		TArray<FSubsonicEventDescription> Events;
	};

	/**
	 * Scriptable Subsonic Event Collection authoring. Each edit is one undoable transaction that updates loaded child
	 * collections and any open Event Collection Editor. Events are addressed by name and actions by their index within
	 * an event. Inherited events are read-only until overridden.
	 */
	UCLASS()
	class USubsonicEventCollectionEditorSubsystem : public UEditorSubsystem
	{
		GENERATED_BODY()

	public:
		/** Creates a new, empty Subsonic Event Collection at PackagePath/AssetName. PackagePath may be an internal or virtual path. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		USubsonicEventCollection* CreateEventCollection(const FString& PackagePath, const FString& AssetName);

		/** Describes the collection: its parents, and every local and inherited event with its actions. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		FSubsonicEventCollectionDescription DescribeEventCollection(USubsonicEventCollection* Collection);

		/** Adds an empty, public event. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void AddEvent(USubsonicEventCollection* Collection, FName EventName);

		/** Renames a local event. Blueprint nodes and child collections that refer to the old name are not updated. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void RenameEvent(USubsonicEventCollection* Collection, FName EventName, FName NewEventName);

		/** Removes a local event. Removing an override reverts the event to the inherited one. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void RemoveEvent(USubsonicEventCollection* Collection, FName EventName);

		/** Copies an inherited event into this collection so it can be edited here. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void OverrideInheritedEvent(USubsonicEventCollection* Collection, FName EventName);

		/** Sets whether a local event is public, so Blueprint and code can execute it, or private to this collection's actions. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void SetEventPublic(USubsonicEventCollection* Collection, FName EventName, bool bIsPublic);

		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void SetEventDescription(USubsonicEventCollection* Collection, FName EventName, const FText& Description);

		/** Returns the action types the Add Action menu offers, with the names and groups it shows them under. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		TArray<FSubsonicActionTypeDescription> GetActionTypes();

		/**
		 * Adds a default action of ActionType to a local event at InsertIndex, or at the end when InsertIndex is -1, and returns its
		 * index. An action that addresses an audio object, such as Play Source, starts without one and does nothing until
		 * SetActionAudioHandle names it.
		 */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		int32 AddAction(USubsonicEventCollection* Collection, FName EventName, UScriptStruct* ActionType, int32 InsertIndex = -1);

		/**
		 * Returns a copy of an action of a local or inherited event, including its bindings. An instanced object it holds, such
		 * as an instanced mix, is the collection's own, not a copy; change it through SetAction, which copies it.
		 */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		FInstancedStruct GetAction(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex);

		/** Replaces an action of a local event with Action, which may be of another action type. A Play Source's sounds are conformed as the editor does. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void SetAction(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex, const FInstancedStruct& Action);

		/**
		 * Sets one property of an action of a local event from text, in the format DescribeEventCollection exports. PropertyPath is
		 * dot-qualified and may index arrays, as in "MaxCount" or "Context.Sounds.SoundData[0].EntryData.Volume".
		 * To change which sound a Play Source plays, use SetPlaySourceSound; to change the audio object, SetActionAudioHandle.
		 * A path a binding supplies is refused, as is an entry's playback value while a binding supplies the entry's wave, which
		 * holds the entry's values at their defaults.
		 */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void SetActionProperty(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex, FName PropertyPath, const FString& Value);

		/**
		 * Names the audio object an action addresses, such as the Source a Play Source plays on. A new name adds the object to
		 * the collection, and the name of an existing object of the same kind picks it; blank clears it.
		 * MemberPath picks the member when the action addresses more than one (see AudioHandles in DescribeEventCollection).
		 * The name is stored as a parameter name, so spaces and punctuation become underscores; AudioHandles shows it as stored.
		 */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void SetActionAudioHandle(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex, const FString& HandleName, FName MemberPath = NAME_None);

		/** Returns the names of the collection's audio objects of HandleType, its own and inherited ones, so actions can share them. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		TArray<FName> GetAudioHandleNames(USubsonicEventCollection* Collection, UScriptStruct* HandleType);

		/** Makes Sound, a Sound Wave or a MetaSound, the one sound a Play Source action plays, as dropping it on the action does. Null clears it. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void SetPlaySourceSound(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex, USoundWave* Sound);

		/** Moves an action so it ends up at TargetIndex in TargetEventName, a local event that may be the one it is in. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void MoveAction(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex, FName TargetEventName, int32 TargetIndex);

		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void RemoveAction(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex);

		/** Disabled actions are kept but skipped when the event executes. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void SetActionEnabled(USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex, bool bIsEnabled);
	};
} // namespace UE::Subsonic
