// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Session.h"
#include "VerseTestScriptCore.Session.gen.ipp"
#include "VerseTestScriptCmd.session_key.gen.ipp"

#include "ISolarisModule.h"
#include "VerseVM/VVMSession.h"

#include "UObject/GCObject.h"

namespace verse {

void Session::Reset() { Verse::FSession::GetSession().ResetWeakMaps(); }

class SessionKeyStorage : public FGCObject
{
public:
    virtual void AddReferencedObjects(FReferenceCollector& Collector) override
    {
        for (auto& Pair : Keys)
        {
            Collector.AddReferencedObject(Pair.Get<1>());
        }
    }

    virtual FString GetReferencerName() const override { return TEXT("SessionKeyStorage"); }

    TMap<int64, TObjectPtr<session_key>> Keys;
};

TNonNullPtr<session_key> Session::GetOrCreateKey(int64 Arg)
{
    session_key* Result{nullptr};

    // We store the session_keys here permanently, and we never collect them. This is only
    // test code, but it is expected that these objects persist between test cases.
    static SessionKeyStorage Storage;

    if (TObjectPtr<session_key>* Key = Storage.Keys.Find(Arg))
    {
        Result = *Key;
    }
    else
    {
        Result = Storage.Keys.Add(Arg, ObjectPtrWrap(NewObject<session_key>()));
    }

    return TNonNullPtr<session_key>(Result);
}

} // namespace verse
