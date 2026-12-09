// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PropertyBagSchema.h"

#include "SubsonicParameterBagSchema.generated.h"

namespace UE::Subsonic::Editor
{
	// Property-bag schema for Subsonic Collection and Event parameter stores. Constrains the authorable
	// parameter types to those a binding takes: the MetaSound value types that also map to an
	// FAudioParameter for Sound actions (Bool, Int32, Float, String, and the object/asset classes MetaSound
	// registers or that a registered Subsonic action or modifier declares as a bindable object property),
	// authored as single values or arrays, objects also as sets, and the sound container, as a single value,
	// which a binding on a play action's whole container takes. Map containers, sets of values, and every
	// other type (Byte, Int64, Name, Text, Vector, Rotator, Transform and any other Struct, Interface, Class,
	// etc.) are dropped from the type selector.
	UCLASS()
	class USubsonicParameterBagSchema : public UPropertyBagSchema
	{
		GENERATED_BODY()

	public:
		// Accepts an object leaf class declared as a bindable property by any registered Subsonic action
		// or modifier: directly, as an array or set element, nested in an embedded struct such as a
		// modifier shell or the generator-source context, or in a struct an instanced struct member may
		// hold, such as Play Sound's modifiers. Complements the object/asset classes the MetaSound
		// registry contributes. Accepts a candidate that is, or derives from, a declared class.
		static bool IsActionBindableObjectClass(const UClass* CandidateClass);

		// Allowlists scalar (element) types offered in the property-bag type selector, and gates subclass types
		// not supported by a parameter store.
		UFUNCTION()
		static bool IsPinTypeAccepted(FEdGraphPinType InPinType, bool bIsChild);

		// Restricts containers to those a binding takes: single values; arrays of value and object types,
		// which MetaSound array inputs take; and sets of objects alone, as engine audio properties such as
		// concurrency and modulators are authored. The sound container is a single value only.
		virtual bool SupportsPinTypeContainer(TWeakPtr<const FEdGraphSchemaAction> SchemaAction, const FEdGraphPinType& PinType, const EPinContainerType& ContainerType) const override;
	};
} // namespace UE::Subsonic::Editor
