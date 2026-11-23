// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"
#include "MovieSceneBindingProxy.h"
#include "Misc/EngineVersionComparison.h"

#if UE_VERSION_NEWER_THAN_OR_EQUAL(6,0,0)
#include "ToolsetCore/ToolsetProvider.h"
#endif

#include "GameplayCamerasEditorSubsystem.generated.h"

// Script access needs ToolsetCore and AssetScriptingUtils, which are new in 6.0. UHT evaluates this condition too.
#if UE_VERSION_NEWER_THAN_OR_EQUAL(6,0,0)

class ISequencer;
class UCameraAsset;
class UCameraDirector;
class UCameraVariableAsset;
class UCameraVariableCollection;
class UMovieScenePropertyTrack;
class UObjectTreeGraphComment;

/** The other end of a link on a camera graph pin. */
USTRUCT(meta = (PythonType))
struct FGameplayCameraGraphPinLink
{
	GENERATED_BODY()

	/** The linked object: a node, a transition, a parameter, or the asset itself. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UObject> Object;

	/** The linked pin, named as GetCameraGraphPins names it. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Pin;
};

/** A pin of an object in a camera graph. */
USTRUCT(meta = (PythonType))
struct FGameplayCameraGraphPin
{
	GENERATED_BODY()

	/** "Self" for the pin other objects connect to, a property name, or "Property[Index]" for an item of an array property. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Name;

	/**
	 * Self, Object, Array (an array property; add items with AddCameraGraphArrayPin), ArrayItem, or the camera pin category
	 * (CameraParameter, CameraVariableReference, CameraContextData).
	 */
	UPROPERTY(meta = (PythonReadOnly))
	FString Kind;

	UPROPERTY(meta = (PythonReadOnly))
	bool bIsInput = false;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FGameplayCameraGraphPinLink> Links;
};

/** A comment box in a camera graph. */
USTRUCT(meta = (PythonType))
struct FGameplayCameraGraphCommentBox
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FString Text;

	UPROPERTY(meta = (PythonReadOnly))
	FVector2D Position = FVector2D::ZeroVector;

	UPROPERTY(meta = (PythonReadOnly))
	FVector2D Size = FVector2D::ZeroVector;

	UPROPERTY(meta = (PythonReadOnly))
	FLinearColor Color = FLinearColor::White;
};

/** A message from building a camera asset, camera rig or camera shake. */
USTRUCT(meta = (PythonType))
struct FGameplayCameraBuildMessage
{
	GENERATED_BODY()

	/** Error, PerformanceWarning, Warning or Info. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Severity;

	/** The object the message is about, if any. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UObject> Object;

	UPROPERTY(meta = (PythonReadOnly))
	FString Text;
};

/** The result of building a camera asset, camera rig or camera shake. */
USTRUCT(meta = (PythonType))
struct FGameplayCameraBuildResult
{
	GENERATED_BODY()

	/** Clean, CleanWithWarnings, WithErrors or Dirty. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Status;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FGameplayCameraBuildMessage> Messages;
};

/** A Gameplay Camera parameter that Sequencer can key on a camera component binding. */
USTRUCT(BlueprintType)
struct FGameplayCameraKeyableParameter
{
	GENERATED_BODY()

	/** The parameter as passed to AddCameraParameterTrack, such as "FocalLength". */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Gameplay Cameras")
	FString ParameterName;

	/** As the binding's Camera Parameters menu shows it. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Gameplay Cameras")
	FString DisplayName;

	/** The property path a track for this parameter keys, such as "CameraRigReference.Parameters.FocalLength.Value". */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Gameplay Cameras")
	FString PropertyPath;

	/** The C++ type of the keyed value, such as "double" or "FVector". */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Gameplay Cameras")
	FString PropertyType;
};

/**
 * Script access to Gameplay Cameras editing. Camera parameter functions act on a binding to a Gameplay Camera or
 * Gameplay Camera Rig component, in a sequence that is open and focused in Sequencer, as the binding's menus do.
 */
UCLASS(MinimalAPI)
class UGameplayCamerasEditorSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:

	/** List the camera parameters the binding's Camera Parameters menu offers to key. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"))
	GAMEPLAYCAMERASEDITOR_API TArray<FGameplayCameraKeyableParameter> GetKeyableCameraParameters(const FMovieSceneBindingProxy& Binding);

	/**
	 * Add a track for a camera parameter as the binding's Camera Parameters menu does; Sequencer chooses the track type
	 * and sets it up. Like the menu, the new track gets the parameter's current value as a key at the current time, or as
	 * its default when Sequencer's Auto Set Track Defaults setting is on. If the parameter already has a track, returns it
	 * unchanged.
	 * @param ParameterName A ParameterName from GetKeyableCameraParameters.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"))
	GAMEPLAYCAMERASEDITOR_API UMovieScenePropertyTrack* AddCameraParameterTrack(const FMovieSceneBindingProxy& Binding, const FString& ParameterName);

	/**
	 * Camera graphs: the node graphs the camera asset, camera rig and camera shake editors show. A camera rig has "NodeTree"
	 * and "Transitions", a camera asset has "SharedTransitions", and a camera shake has "NodeTree". Edits go through the
	 * graph editor's own rules and undo transactions, as if made in the editor, and open asset editors show them. Edits need the
	 * editor's undo history, so they raise in a commandlet.
	 */

	/** List the graphs of a camera asset, camera rig or camera shake. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API TArray<FName> GetCameraGraphNames(UObject* Asset);

	/** List the objects in a camera graph: its nodes, transitions, interface parameters and comment boxes, without the asset itself. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API TArray<UObject*> GetCameraGraphObjects(UObject* Asset, FName Graph);

	/** List the classes AddCameraGraphNode can create in a camera graph, as the graph's add menu offers them. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API TArray<UClass*> GetCameraGraphNodeClasses(UObject* Asset, FName Graph);

	/** Create a node of the given class in a camera graph, as the add menu does. @return the new node's object. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API UObject* AddCameraGraphNode(UObject* Asset, FName Graph, UClass* NodeClass, FVector2D Position);

	/** Create a comment box in a camera graph. @return the comment object. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API UObjectTreeGraphComment* AddCameraGraphComment(UObject* Asset, FName Graph, const FString& Text, FVector2D Position, FVector2D Size);

	/** Delete an object from a camera graph, breaking its links first, as deleting its node does. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API void RemoveCameraGraphObject(UObject* Asset, FName Graph, UObject* Object);

	/**
	 * Copy objects from one camera graph into another, or into the same graph to duplicate them, as copy and paste do.
	 * Links among the copied objects are kept; links to objects that are not copied are not.
	 * @return the copies, offset by Offset from the originals.
	 */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API TArray<UObject*> CopyCameraGraphObjects(UObject* SourceAsset, FName SourceGraph, const TArray<UObject*>& Objects,
		UObject* TargetAsset, FName TargetGraph, FVector2D Offset);

	/** List the pins of an object in a camera graph, with their links. Pass the asset itself for its own node's pins. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API TArray<FGameplayCameraGraphPin> GetCameraGraphPins(UObject* Asset, FName Graph, UObject* Object);

	/**
	 * Link two pins in a camera graph, as dragging a wire between them does. A pin that only takes one link has its previous
	 * link replaced.
	 */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API void ConnectCameraGraphPins(UObject* Asset, FName Graph, UObject* ObjectA, const FString& PinA, UObject* ObjectB, const FString& PinB);

	/** Remove the link between two pins in a camera graph. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API void DisconnectCameraGraphPins(UObject* Asset, FName Graph, UObject* ObjectA, const FString& PinA, UObject* ObjectB, const FString& PinB);

	/** Remove every link of a pin in a camera graph, as Break Link(s) does. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API void BreakCameraGraphPinLinks(UObject* Asset, FName Graph, UObject* Object, const FString& Pin);

	/**
	 * Add an item pin to an array pin (such as an array node's Children), as Add Pin does.
	 * @param Index Where to insert the item, or -1 to add it at the end.
	 * @return the new item pin's name, such as "Children[2]".
	 */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API FString AddCameraGraphArrayPin(UObject* Asset, FName Graph, UObject* Object, const FString& ArrayPin, int32 Index = -1);

	/** Remove an item pin, such as "Children[1]", from an array pin, as Remove Pin does. Later items move down one index. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API void RemoveCameraGraphArrayPin(UObject* Asset, FName Graph, UObject* Object, const FString& ItemPin);

	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API FVector2D GetCameraGraphNodePosition(UObject* Asset, FName Graph, UObject* Object);

	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API void SetCameraGraphNodePosition(UObject* Asset, FName Graph, UObject* Object, FVector2D Position);

	/** The text of a comment box, or the comment bubble of another node. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API FString GetCameraGraphNodeComment(UObject* Asset, FName Graph, UObject* Object);

	/** Set the text of a comment box, or the comment bubble of a node that has one. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API void SetCameraGraphNodeComment(UObject* Asset, FName Graph, UObject* Object, const FString& Comment);

	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API FGameplayCameraGraphCommentBox GetCameraGraphCommentBox(UObject* Asset, FName Graph, UObjectTreeGraphComment* Comment);

	/** Set a comment box's size and color. Its text and position are set with SetCameraGraphNodeComment and SetCameraGraphNodePosition. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API void SetCameraGraphCommentBox(UObject* Asset, FName Graph, UObjectTreeGraphComment* Comment, FVector2D Size, FLinearColor Color);

	/**
	 * Build a camera asset (and the camera rigs it uses), a camera rig or a camera shake, as the editor's Build button does.
	 * Running play sessions pick up the rebuilt camera rigs.
	 */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API FGameplayCameraBuildResult BuildCameraAsset(UObject* Asset);

	/** The build status of a camera asset, camera rig or camera shake: Clean, CleanWithWarnings, WithErrors, or Dirty when it needs building. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API FString GetCameraBuildStatus(UObject* Asset);

	/** The camera asset's camera director. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API UCameraDirector* GetCameraDirector(UCameraAsset* CameraAsset);

	/** The camera variables in a camera variable collection. */
	UFUNCTION(meta = (PythonCallable))
	GAMEPLAYCAMERASEDITOR_API TArray<UCameraVariableAsset*> GetCameraVariables(UCameraVariableCollection* Collection);

	//~ USubsystem interface
	GAMEPLAYCAMERASEDITOR_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	GAMEPLAYCAMERASEDITOR_API virtual void Deinitialize() override;

	//~ IToolsetProvider interface
	virtual bool UsesInstanceDispatch() const override
	{
		return true;
	}
	GAMEPLAYCAMERASEDITOR_API virtual UObject* ResolveToolDispatchTarget() const override;

private:

	void OnSequencerCreated(TSharedRef<ISequencer> InSequencer);

	/** The open Sequencer focused on the binding's sequence, or null after raising a scripting error. */
	TSharedPtr<ISequencer> FindSequencerForBinding(const FMovieSceneBindingProxy& Binding, bool bRequireWritable);

	FDelegateHandle OnSequencerCreatedHandle;

	TArray<TWeakPtr<ISequencer>> Sequencers;
};

#endif  // >=6.0.0
