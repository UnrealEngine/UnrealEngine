// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Internationalization/Text.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "BehaviorTreeScriptingTypes.generated.h"

class UBTDecorator;
class UClass;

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
