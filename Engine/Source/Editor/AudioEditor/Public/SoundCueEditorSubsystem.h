// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"
#include "Templates/SubclassOf.h"

#include "SoundCueEditorSubsystem.generated.h"

#define UE_API AUDIOEDITOR_API

class UEdGraphPin;
class USoundCue;
class USoundNode;

USTRUCT(meta = (PythonType))
struct FSoundCueNodeDescription
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<USoundNode> Node;

	UPROPERTY(meta = (PythonReadOnly))
	FText Title;

	UPROPERTY(meta = (PythonReadOnly))
	int32 MinChildren = 0;

	UPROPERTY(meta = (PythonReadOnly))
	int32 MaxChildren = 0;

	UPROPERTY(meta = (PythonReadOnly))
	FIntPoint Position = FIntPoint::ZeroValue;

	/** One entry per input, in order. Unconnected inputs are null. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<USoundNode>> Children;

	/** Readable editable properties, exported as text. */
	UPROPERTY(meta = (PythonReadOnly))
	TMap<FName, FString> Properties;
};

USTRUCT(meta = (PythonType))
struct FSoundCueDescription
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FString Asset;

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<USoundNode> Root;

	UPROPERTY(meta = (PythonReadOnly))
	float VolumeMultiplier = 1.0f;

	UPROPERTY(meta = (PythonReadOnly))
	float PitchMultiplier = 1.0f;

	UPROPERTY(meta = (PythonReadOnly))
	float Duration = 0.0f;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FSoundCueNodeDescription> Nodes;
};

/** Scriptable Sound Cue graph authoring. Edits go through the Sound Cue graph schema, the same path the Sound Cue editor uses. Prefer MetaSounds for new sounds. */
UCLASS(MinimalAPI)
class USoundCueEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/** Creates a new, empty Sound Cue asset at PackagePath/AssetName. PackagePath may be an internal or virtual path. */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|SoundCue")
	UE_API USoundCue* CreateSoundCue(const FString& PackagePath, const FString& AssetName);

	/** Returns every concrete sound node class that can be added to a Sound Cue. */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|SoundCue")
	UE_API TArray<UClass*> GetSoundNodeClasses();

	/** Returns every node in the Sound Cue, connected or not. */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|SoundCue")
	UE_API TArray<USoundNode*> GetNodes(USoundCue* SoundCue);

	/** Adds an unconnected node of NodeClass to the Sound Cue. */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|SoundCue")
	UE_API USoundNode* AddNode(USoundCue* SoundCue, TSubclassOf<USoundNode> NodeClass);

	/** Removes a node from the Sound Cue, breaking all of its connections. */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|SoundCue")
	UE_API void RemoveNode(USoundCue* SoundCue, USoundNode* Node);

	/** Connects Node to the Sound Cue output, replacing any existing root connection. */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|SoundCue")
	UE_API void SetRootNode(USoundCue* SoundCue, USoundNode* Node);

	/** Connects ChildNode into ParentNode's input at ChildIndex, adding inputs up to the parent's maximum if needed. */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|SoundCue")
	UE_API void ConnectNodes(USoundCue* SoundCue, USoundNode* ParentNode, USoundNode* ChildNode, int32 ChildIndex);

	/** Breaks the connection into ParentNode's input at ChildIndex. */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|SoundCue")
	UE_API void DisconnectChild(USoundCue* SoundCue, USoundNode* ParentNode, int32 ChildIndex);

	/** Arranges the graph right to left from the output, stacking each node's inputs vertically. Overwrites existing node positions. */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|SoundCue")
	UE_API void LayoutSoundCue(USoundCue* SoundCue);

	/** Adds an empty input to Node, up to the node's maximum number of children. */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|SoundCue")
	UE_API void AddNodeInput(USoundCue* SoundCue, USoundNode* Node);

	/** Removes Node's input at InputIndex, and any connection to it, down to the node's minimum number of children. */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|SoundCue")
	UE_API void RemoveNodeInput(USoundCue* SoundCue, USoundNode* Node, int32 InputIndex);

	/** Describes the Sound Cue graph: root, nodes, child connections, and readable editable properties. */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|SoundCue")
	UE_API FSoundCueDescription DescribeSoundCue(USoundCue* SoundCue);

private:
	enum class EAssetAccess : uint8
	{
		Read,
		Write
	};

	bool ValidateSoundCue(const TCHAR* FunctionName, const USoundCue* SoundCue, EAssetAccess Access) const;
	bool ValidateNodeInSoundCue(const TCHAR* FunctionName, const USoundCue* SoundCue, const USoundNode* Node) const;
	bool ValidateChildIndex(const TCHAR* FunctionName, const USoundNode* ParentNode, int32 ChildIndex) const;
	UEdGraphPin* FindOrAddInputPin(USoundNode* ParentNode, int32 ChildIndex) const;
	void FinishEdit(USoundCue* SoundCue) const;
};

#undef UE_API
