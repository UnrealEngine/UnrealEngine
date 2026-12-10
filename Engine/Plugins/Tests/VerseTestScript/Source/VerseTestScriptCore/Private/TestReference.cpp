// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestReference.h"

#include "Misc/Paths.h"
#include "VerseRuntimeType.h"
#include "VerseTestScriptCmd.reference_test_base.gen.ipp"

namespace verse {

void reference_test_base::ValidateObjectInstanceGraph()
{
    FObjectInstancingGraph LocalInstanceGraph;
    LocalInstanceGraph.SetDestinationRoot(this);

    TArray<UObject*> InstancedSubObjects;
    GetObjectsWithOuter(this, InstancedSubObjects);
    for (UObject* InstancedSubObject : InstancedSubObjects)
    {
        LocalInstanceGraph.AddNewInstance(InstancedSubObject);
    }

    // Testing reference types compiled with legacy UE instanced property semantics
    // Note that we will bypass this step when dynamic subobject instancing is enabled
    TSet<const FObjectProperty*> SelfRefProperties;
    if (!GetClass()->ShouldUseDynamicSubobjectInstancing())
    {
        for (TPropertyValueIterator<FObjectProperty> RefIt(GetClass(), this); RefIt; ++RefIt)
        {
            const FObjectProperty* RefProp = RefIt.Key();
            const UObject* RefValue = RefProp->GetObjectPropertyValue(RefIt.Value());
            if (RefValue == this)
            {
                // For testing self referencing, temporarily set the special case flag
                // Note: This is otherwise set by a simulation attribute (not available here)
                SelfRefProperties.Emplace(RefProp);
                const_cast<FObjectProperty*>(RefProp)->SetPropertyFlags(CPF_AllowSelfReference);
            }
            else if (RefValue && !RefValue->IsInOuter(this))
            {
                // Emulate the hack that we use to bypass subobject instancing for known types
                LocalInstanceGraph.AddPropertyToSubobjectExclusionList(RefProp);
            }
        }
    }

    // This will "reinstance" the object graph but really just ensures graph integrity
    InstanceSubobjectTemplates(&LocalInstanceGraph);

    // Unset the special case flag on properties for which it was temporarily set above
    for (const FObjectProperty* RefProp : SelfRefProperties)
    {
        const_cast<FObjectProperty*>(RefProp)->ClearPropertyFlags(CPF_AllowSelfReference);
    }
}

}