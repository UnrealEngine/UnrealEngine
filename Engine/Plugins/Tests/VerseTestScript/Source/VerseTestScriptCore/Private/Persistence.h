// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseTestScriptCore.Persistence.gen.h"
#include "VerseTestScriptCmd.native_persistable_class1.gen.h"
#include "VerseTestScriptCmd.native_persistable_class2.gen.h"
#include "VerseTestScriptCmd.native_persistable_enum1.gen.h"
#include "VerseTestScriptCmd.native_persistable_struct1.gen.h"
#include "VerseTestScriptCmd.native_persistable_struct2.gen.h"
#include "VerseTestScriptCmd.persistent_key.gen.h"

#include "VersePersistentVarWeakMapKey.h"

namespace verse {
/**
 * Drops any `Persistence.RecordUpdates` state a test script left behind, e.g. when an assert failed
 * before `Persistence.TakeRecordedUpdates` ran. Call between test scripts, before persistence is reset.
 */
void ResetPersistenceRecordedUpdates();

class native_persistable_class1 : public UObject
{
    NATIVE_PERSISTABLE_CLASS1_BODY()
public:
    TVal<int64> A;
};

class native_persistable_class2 : public UObject
{
    NATIVE_PERSISTABLE_CLASS2_BODY()
};

struct native_persistable_struct1
{
    NATIVE_PERSISTABLE_STRUCT1_BODY()
    int64 A;
};

struct native_persistable_struct2
{
    NATIVE_PERSISTABLE_STRUCT2_BODY()
};

class persistent_key : public UObject, public IVersePersistentVarWeakMapKey
{
    PERSISTENT_KEY_BODY()

public:
    persistent_key()
    {
        // Register IVersePersistentVarWeakMapKey in the VNI-bound UClass's Interfaces array on CDO
        // construction. VNI UClasses are created from Verse metadata and do not inherit C++ base
        // class interface registrations, so Cast<IVersePersistentVarWeakMapKey> would otherwise
        // return nullptr. This mirrors the pattern used by mesh_component for IPhysicsBodyInstanceOwnerResolver.
        _Verse_Private___::FInteropUtils::BindObjectToNativeInterface<persistent_key, IVersePersistentVarWeakMapKey>(
            this);
    }

    void SetValid(bool bValid) { _bValid = bValid; }

    bool IsValidWeakMapKey() const override { return _bValid; }

private:
    bool _bValid = false;
};
}
