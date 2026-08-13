// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PropertyBagSchema.h"

#include "SubsonicParameterBagSchema.generated.h"

namespace UE::Subsonic::Editor
{
	// Property-bag schema for Subsonic Collection and Event parameter stores. Constrains the authorable
	// parameter types to those a Subsonic parameter carries end to end: the MetaSound value types that
	// also map to an FAudioParameter for AudioComponent actions (Bool, Int32, Float, String, and the
	// object/asset classes MetaSound registers or that a registered Subsonic action or modifier declares
	// as a bindable object property), authored as single values, arrays, or sets. Map containers and
	// every other type (Byte, Int64, Name, Text, Struct, Interface, Class, etc.) are dropped from the
	// type selector.
	UCLASS()
	class USubsonicParameterBagSchema : public UPropertyBagSchema
	{
		GENERATED_BODY()

	public:
		// Accepts an object leaf class declared as a bindable property by any registered Subsonic action
		// or modifier: directly, as an array or set element, or nested in an embedded struct such as a
		// modifier shell or the generator-source context. Complements the object/asset classes the
		// MetaSound registry contributes. Accepts a candidate that is, or derives from, a declared class.
		static bool IsActionBindableObjectClass(const UClass* CandidateClass);

		// Allowlists scalar (element) types offered in the property-bag type selector, and gates subclass types
		// not supported by a parameter store.
		UFUNCTION()
		static bool IsPinTypeAccepted(FEdGraphPinType InPinType, bool bIsChild);

		// Restricts containers to single values, arrays, and sets. Sets are offered because engine audio
		// properties such as concurrency and modulators are authored as object sets.
		virtual bool SupportsPinTypeContainer(TWeakPtr<const FEdGraphSchemaAction> SchemaAction, const FEdGraphPinType& PinType, const EPinContainerType& ContainerType) const override;
	};
} // namespace UE::Subsonic::Editor
