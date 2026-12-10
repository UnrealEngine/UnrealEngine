// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/UnrealString.h"
#include "UObject/GCObject.h"
#include "UObject/ObjectPtr.h"

class UEdGraphPin;
class UK2Node;
class UMVVMBlueprintViewConversionFunction;
class UWidgetBlueprint;
struct FEdGraphPinType;

namespace UE::MVVM
{

struct FConversionHelper
{
	static FString GetBindToDestinationStringFromConversionFunction(UWidgetBlueprint* WidgetBlueprint, UMVVMBlueprintViewConversionFunction* ConversionFunction);
};

/**
 * Asks the K2 node owning an input pin whether it refuses a value of a given type: UK2Node::IsConnectionDisallowed, and a container on a single wildcard input.
 * Eg. K2Node_GenericToText only accepts numbers, strings and a few structs on its wildcard input, which pin type compatibility alone accepts for any type.
 * The node needs a source pin, which only exists once the binding is built: this holds a transient one.
 */
class FNodeConnectionVeto : public FGCObject
{
public:
	bool IsDisallowed(const UEdGraphPin& InputPin, const FEdGraphPinType& SourcePinType);

	//~ Begin FGCObject
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;
	//~ End FGCObject

private:
	TObjectPtr<UK2Node> SourceNode;
};

/**
 * The input pin of a K2 node conversion function as it is before anything is linked to it, to test what the pin accepts once its current link is replaced.
 * A wildcard input (eg. K2Node_GenericToText) takes the type of what is linked to it.
 * The template is a new node of the same class: pins the node creates from its own state (eg. K2Node_FormatText arguments) are not on it,
 * and the live pin is used for them.
 */
class FUnlinkedPinTemplate : public FGCObject
{
public:
	/**
	 * LivePin when it is not linked, otherwise the same pin on a transient node of the same class.
	 * LivePin if that pin cannot be made (eg. a sub-pin), if another input of the node is linked,
	 * or if a linked output is a wildcard on the template: they can constrain a wildcard too (eg. K2Node_Select).
	 */
	const UEdGraphPin* Get(const UEdGraphPin& LivePin);
	void Reset();

	//~ Begin FGCObject
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;
	//~ End FGCObject

private:
	TObjectPtr<UK2Node> TemplateNode;
};

} // namespace UE::MVVM
