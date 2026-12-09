// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Placeholders/PlaceholderUtils.h"

#include "Component.h"
#include "Containers/Set.h"
#include "Entity.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/NameTypes.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNames.h"

namespace PlaceholderUtils
{
	verse::entity* GetOwningEntityForPlaceholder(TNotNull<const UObject*> PlaceholderObject)
	{
		if (const verse::entity* PlaceholderEntity = Cast<verse::entity>(PlaceholderObject))
		{
			return PlaceholderEntity->GetParentNative();
		}

		if (const verse::component* PlaceholderComponent = Cast<verse::component>(PlaceholderObject))
		{
			return PlaceholderComponent->GetEntity();
		}

		for (UObject* Outer = PlaceholderObject->GetOuter(); Outer; Outer = Outer->GetOuter())
		{
			if (const verse::component* OwningComponent = Cast<verse::component>(Outer))
			{
				return OwningComponent->GetEntity();
			}
			if (verse::entity* OwningEntity = Cast<verse::entity>(Outer))
			{
				return OwningEntity;
			}
		}

		return nullptr;
	}

	bool HasPlaceholderReferences(TNotNull<UObject*> Object)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PlaceholderUtils::HasPlaceholderReferences);

		// Explicitly skip a component's owning entity property. As we'd just loop back to self via the Entity's components property
		static FName MangledEntityName = Verse::Names::VersePropToUEFName(TEXT("Entity"));
		const FProperty* EntityProperty = verse::component::StaticClass()->FindPropertyByName(MangledEntityName);

		// Subobject instances can reference each other in cycles. Track visited instances rather than visited
		// properties so that multiple instances of the same subobject class are each examined.
		TSet<const UObject*> VisitedInstances;

		bool bHasPlaceholder = false;

		Object->GetClass()->Visit(Object,
			[Object, EntityProperty, &VisitedInstances, &bHasPlaceholder](const FPropertyVisitorContext& Context)->EPropertyVisitorControlFlow
			{
				const FProperty* Property = Context.Path.Top().Property;
				if (!Property || Property == EntityProperty)
				{
					return EPropertyVisitorControlFlow::StepOver;
				}

				if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
				{
					const UObject* Value = ObjectProperty->GetObjectPropertyValue(Context.Data.PropertyData);
					if (UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(Value))
					{
						bHasPlaceholder = true;
						return EPropertyVisitorControlFlow::Stop;
					}

					// Only step into the object's own subobjects, each at most once. Nested entities are opaque
					// boundaries that report their own placeholders.
					if (!Value || !Value->IsIn(Object) || Value->IsA<verse::entity>())
					{
						return EPropertyVisitorControlFlow::StepOver;
					}

					bool bAlreadyVisited = false;
					VisitedInstances.Add(Value, &bAlreadyVisited);
					if (bAlreadyVisited)
					{
						return EPropertyVisitorControlFlow::StepOver;
					}
				}

				return EPropertyVisitorControlFlow::StepInto;
			});

		return bHasPlaceholder;
	}
}
