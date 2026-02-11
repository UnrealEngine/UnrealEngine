// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "EdGraph/EdGraphNode.h"

#include "BlueprintGraphPin.generated.h"

class UEdGraph;
class UBlueprint;

class UK2Node;

/** 
 * Helper for interfacing with UEdGraphPin (not a UObject, relatively low level) as it's used in blueprints. This
 * is a transient class and as such is created on demand and does not have useful identity, so comparison of reference
 * equality to other UBlueprintGraphPins will not be meaningful. Wrapping UEdGraphPin makes this type less prone to
 * leaking and safer to use across graph edit operations. To establish pin equivalence use IsSameNativePin()
 */
UCLASS(Transient, BlueprintType, HideDropDown)
class UBlueprintGraphPin : public UObject
{
	GENERATED_BODY()
public:
	/** Creates a UBlueprintGraphPin wrappin the underlying native Pin */
	static UBlueprintGraphPin* FromNativePin(UEdGraphPin* Pin);
	
	/** 
 	 * Because these pin objects are proxies for the underlying native pin, this function
	 * should be used for establishing whether to UBlueprintGraphPin objects refer to the 
	 * same pin on a node
	 * 
	 * @return true if the Other pin and this Pin are the same pin
	 */
	UFUNCTION(BlueprintCallable, Category = "Blueprint Editor")
	bool IsSameNativePin(const UBlueprintGraphPin* Other) const;

	/**
	 * Sets the literal value associated with this pin, returning false if the value is not valid
	 */
	UFUNCTION(BlueprintCallable, Category = "Blueprint Editor")
	bool SetPinValue(const FString& Value);
	
	/**
	 * Tries to create a connection between this pin and Other, returning false if the connection is not allowed
	 */
	UFUNCTION(BlueprintCallable, Category = "Blueprint Editor")
	bool TryCreateConnection(UBlueprintGraphPin* Other);
	
	/**
	 * Returns true if this and Other pin can be connected. Performing connection may result in implicitly created conversion nodes.
	 */
	UFUNCTION(BlueprintCallable, Category = "Blueprint Editor")
	bool CanCreateConnection(const UBlueprintGraphPin* Other) const;

	/**
	 * Breaks all pin links associated with this pin
	 */
	UFUNCTION(BlueprintCallable, Category = "Blueprint Editor")
	bool BreakPinLinks();
	
	/**
	 * Breaks a pin link between this pin and Other
	 */
	UFUNCTION(BlueprintCallable, Category = "Blueprint Editor")
	bool BreakSinglePinLink(UBlueprintGraphPin* Other);
	
	/**
	 * Returns the low level name of the pin
	 */
	UFUNCTION(BlueprintCallable, Category = "Blueprint Editor")
	FName GetPinName() const;
	
	/**
	 * Returns the direction of the pin (either EGPD_Output or EGPD_Input)
	 */
	UFUNCTION(BlueprintCallable, Category = "Blueprint Editor")
	TEnumAsByte<EEdGraphPinDirection> GetPinDirection() const;

	/**
	 * Returns a json schema encoded description of the pin's type:
	 */
	UFUNCTION(BlueprintCallable, Category = "Blueprint Editor")
	FString GetPinTypeAsJsonSchema() const;

	/**
	 * Returns the string used to describe the pin type in the blueprint UI
	 */
	UFUNCTION(BlueprintCallable, Category = "Blueprint Editor")
	FText GetPinTypeDisplayString() const;

	/**
	 * Returns the pin's type, FEdGraphPinType is mostly opaque to script but can
	 * be used e.g. to create variables of the same type
	 */
	UFUNCTION(BlueprintCallable, Category = "Blueprint Editor")
	FEdGraphPinType GetPinType() const;

	/**
	 * Returns the literal value associated with the pin. Empty string for pins 
	 * that have nothing set or are connected to some other pin:
	 */
	UFUNCTION(BlueprintCallable, Category = "Blueprint Editor")
	FString GetPinValue() const;
	
	/**
	 * Returns the pin's node
	 */
	UFUNCTION(BlueprintCallable, Category = "Blueprint Editor")
	UK2Node* GetOwningNode() const;

	/**
	 * Returns a list of pins this pin is connected to, note that these pin objects are 
	 * proxies and so comparison to other pin objects must be done via IsSameNativePin
	 */
	UFUNCTION(BlueprintCallable, Category = "Blueprint Editor")
	TArray<UBlueprintGraphPin*> ListConnectedPins() const;

	UEdGraphPin* GetNativePin() const;
	static UEdGraphPin* GetNativePinSafe(const UBlueprintGraphPin* Pin);
private:
	UPROPERTY()
	TObjectPtr<UK2Node> Node;

	UPROPERTY()
	TEnumAsByte<EEdGraphPinDirection> PinDirection;

	UPROPERTY()
	FName PinName;
};
