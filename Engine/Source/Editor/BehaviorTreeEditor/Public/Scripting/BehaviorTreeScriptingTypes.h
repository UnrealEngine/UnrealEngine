// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Internationalization/Text.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "BehaviorTreeScriptingTypes.generated.h"

class UBTDecorator;
class UBTNode;
class UClass;
class UEdGraphNode;

/**
 * Result of asking whether a graph node may be linked under a parent's output pin, as the
 * Behavior Tree editor decides it when a connection is dragged.
 */
USTRUCT()
struct FBehaviorTreeConnectionCheck
{
	GENERATED_BODY()

	/**
	 * True when the schema accepts the link, the pin has room and no Play In Editor session is running.
	 * The edit itself still refuses a tree that is not writable and a reparent that would detach root decorators.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bAllowed = false;

	/** The parent's pin takes a single link and already holds one to another node; linking would replace it. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bParentSlotOccupied = false;

	/** The child already hangs under a parent; a reparent moves it, an add is not what you want. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bChildAlreadyParented = false;

	/** Why the link is refused. Empty when bAllowed. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Reason;
};

/** Result of asking whether a decorator or service may be attached to a graph node, as the Behavior Tree editor decides it. */
USTRUCT()
struct FBehaviorTreeAttachCheck
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	bool bAllowed = false;

	/** Why the attach is refused. Empty when bAllowed. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Reason;
};

/** An operation of a composite decorator's compiled logic, value for value the runtime's EBTDecoratorLogic. */
UENUM()
enum class EBehaviorTreeDecoratorLogicOperation : uint8
{
	Invalid,
	/** Tests the condition at Number. */
	Test,
	And,
	Or,
	Not,
};

/**
 * One entry of a composite decorator's compiled operation list, the runtime's FBTDecoratorLogic.
 * Its stem differs from the enum's: Python strips the enum's E prefix and a struct's reflected name carries no F.
 */
USTRUCT()
struct FBehaviorTreeDecoratorLogicEntry
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	EBehaviorTreeDecoratorLogicOperation Operation = EBehaviorTreeDecoratorLogicOperation::Invalid;

	/** Operand count for And, Or and Not; the condition index for Test. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 Number = 0;
};

/** The logic a composite decorator compiles to: the decorators its conditions test and the operation list the runtime evaluates. */
USTRUCT()
struct FBehaviorTreeCompositeDecoratorLogic
{
	GENERATED_BODY()

	/** Condition instances, in the order the operations index them. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UBTDecorator>> Decorators;

	/** Prefix-order operations: And/Or/Not carry an operand count in Number, Test the index into Decorators. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FBehaviorTreeDecoratorLogicEntry> Operations;

	/** The description the graph node shows. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Description;
};

/** What FindGraphNodes matches besides titles, class names and comments: the Find in Behavior Tree panel's search types. */
UENUM()
enum class EBehaviorTreeSearchType : uint8
{
	/** Titles, class names and comments only. */
	Node,
	/** Also blackboard key selectors and name properties of node instances. */
	BlackboardKey,
	/** Also gameplay tag properties of node instances. */
	GameplayTag,
};

/** A node class the Behavior Tree editor's add menus offer, as its class cache lists it; Blueprint classes may be unloaded. */
USTRUCT()
struct FBehaviorTreeNodeClassInfo
{
	GENERATED_BODY()

	/** The class name, which for a Blueprint is the generated class name. */
	UPROPERTY(meta = (PythonReadOnly))
	FString ClassName;

	/** The name the add menu shows, before FName::NameToDisplayString spacing. */
	UPROPERTY(meta = (PythonReadOnly))
	FString DisplayName;

	/** The add menu's category; empty for a Blueprint (the class cache describes native classes only). */
	UPROPERTY(meta = (PythonReadOnly))
	FText Category;

	/** The class tooltip; empty for a Blueprint (the class cache describes native classes only). */
	UPROPERTY(meta = (PythonReadOnly))
	FText Tooltip;

	UPROPERTY(meta = (PythonReadOnly))
	bool bIsBlueprint = false;

	/** The Blueprint's package as a content browser virtual path; empty for a native class. */
	UPROPERTY(meta = (PythonReadOnly))
	FString GeneratedClassPackage;

	/** The class when it is loaded; null for an unloaded Blueprint, see LoadNodeClass. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UClass> LoadedClass = nullptr;
};

/** What GetNodeProblems found wrong with a node. */
UENUM()
enum class EBehaviorTreeNodeProblemKind : uint8
{
	/** The node has no instance: its class cannot be found (the graph keeps only the class name), or none is recorded. */
	UnknownClass,
	/** The node's class is deprecated. */
	DeprecatedClass,
	/** The node instance reports an error of its own, as the node's error badge in the editor shows it. */
	NodeError,
	/** The decorator's observer abort mode is not one its parent composite allows; the next compile clamps it, unless the decorator is injected. */
	InvalidObserverSetup,
	/**
	 * A blackboard key property names a key the tree's blackboard lacks or whose type the property does not accept,
	 * or a key selector that does not accept None is left at None.
	 */
	InvalidBlackboardKey,
	/** A Run Behavior task's subtree uses a blackboard the tree's blackboard cannot run it with. */
	SubtreeBlackboardIncompatible,
	/** The node is not reached from the root, or a composite decorator's condition not from its output node, so it does not compile. */
	Disconnected,
};

/** One problem GetNodeProblems found on a node of a Behavior Tree graph. */
USTRUCT()
struct FBehaviorTreeNodeProblem
{
	GENERATED_BODY()

	/** The graph node with the problem: a UBehaviorTreeGraphNode, or a condition node inside a composite decorator's logic graph. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UEdGraphNode> GraphNode = nullptr;

	/** The node instance the problem is about; null for a node without one, such as one whose class is unknown. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UBTNode> NodeInstance = nullptr;

	UPROPERTY(meta = (PythonReadOnly))
	EBehaviorTreeNodeProblemKind Kind = EBehaviorTreeNodeProblemKind::NodeError;

	UPROPERTY(meta = (PythonReadOnly))
	FString Message;
};

/** A blackboard key property that saving the tree would rebind, as PreviewBlackboardKeyRebindings reports it. */
USTRUCT()
struct FBehaviorTreeKeyRebinding
{
	GENERATED_BODY()

	/** The node instance holding the property. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UBTNode> NodeInstance = nullptr;

	/** The name of the FBlackboardKeySelector or FValueOrBlackboardKey property on NodeInstance. */
	UPROPERTY(meta = (PythonReadOnly))
	FName SelectorProperty;

	/** The key the property names now. */
	UPROPERTY(meta = (PythonReadOnly))
	FName PreviousKey;

	/** The key the save leaves it naming: None, another key of an allowed type, or PreviousKey when the save finds no replacement. */
	UPROPERTY(meta = (PythonReadOnly))
	FName NewKey;

	/** Why the save changes the key, or why it keeps an invalid one. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Reason;
};

/** Where a Behavior Tree node class is implemented: exactly one of BlueprintPath and HeaderPath is set. */
USTRUCT()
struct FBehaviorTreeNodeImplementation
{
	GENERATED_BODY()

	/** Content browser object path of the Blueprint asset that generates the node class. */
	UPROPERTY(meta = (PythonReadOnly))
	FString BlueprintPath;

	/** Absolute path of the native node class header. */
	UPROPERTY(meta = (PythonReadOnly))
	FString HeaderPath;

	/** Absolute path of the native node class source file; empty when none matches the header. */
	UPROPERTY(meta = (PythonReadOnly))
	FString SourcePath;
};
