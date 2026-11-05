// Copyright Epic Games, Inc. All Rights Reserved.

#include "Persistence.h"

#include "AutoRTFM.h"
#include "VerseTestScriptCmd.Persistence.gen.ipp"
#include "VerseTestScriptCmd.native_persistable_class1.gen.ipp"
#include "VerseTestScriptCmd.native_persistable_class2.gen.ipp"
#include "VerseTestScriptCmd.native_persistable_enum1.gen.ipp"
#include "VerseTestScriptCmd.native_persistable_struct1.gen.ipp"
#include "VerseTestScriptCmd.native_persistable_struct2.gen.ipp"
#include "VerseTestScriptCmd.persistent_key.gen.ipp"

#include "VersePersistentVarWeakMapKey.h"

#include "ISolarisModule.h"
#include "VerseVM/VVMPersistence.h"

#include "Policies/CondensedJsonPrintPolicy.h"

#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include "Templates/NonNullPointer.h"

#include "UObject/GCObject.h"

#if WITH_VERSE_VM
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMJson.h"
#include "VerseVM/VVMValue.h"
#endif

#include "VersePersistentJson.h"

namespace verse {

TOptional<EVerseTrue> Persistence::Joined(string const& Path, TNonNullPtr<persistent_key> Key, FVerseValue const& Value)
{
    ISolarisModule& Solaris = ISolarisModule::Get();
    Key->SetValid(true);
#if WITH_VERSE_BPVM
    Solaris.GetPersistence()->TestOnly_AddPlayerOnJoin(FString(Path), Key.Get(), Value.GetDataPointer());
#else
    // The VM overload is AUTORTFM_DISABLE. It melts (deep-copies) the value, so nothing it stores
    // aliases transactional memory, and a retry overwrites any entry left by an aborted attempt.
    AutoRTFM::Open([&Solaris, &Path, Key, &Value] {
        Solaris.GetPersistence()->TestOnly_AddPlayerOnJoin(FString(Path), Key.Get(), Value.GetValue());
    });
#endif
    return {EVerseTrue::Value};
}

void Persistence::Dropped(TNonNullPtr<persistent_key> Key)
{
    UE_AUTORTFM_ONCOMMIT(Key)
    {
        ISolarisModule& Solaris = ISolarisModule::Get();
        Solaris.GetPersistence()->RemovePlayerOnLeave(Key.Get());
        Key->SetValid(false);
    };
}

static FDelegateHandle RecordUpdatesHandle = FDelegateHandle();
static TArray<tuple<string, string, TNonNullPtr<persistent_key>, FVerseValue>> RecordedUpdates;

void Persistence::RecordUpdates()
{
    check(!RecordUpdatesHandle.IsValid());
    check(RecordedUpdates.IsEmpty());

    TSharedRef<Verse::IVersePersistence> Persistence = ISolarisModule::Get().GetPersistence();
    RecordUpdatesHandle =
        Persistence->OnPersistentPairsUpdated().AddLambda([](const TArray<Verse::FUpdatedPersistentPairSave>& Arr) {
            for (const Verse::FUpdatedPersistentPairSave& Pair : Arr)
            {
                RecordedUpdates.Emplace(verse::string(Pair.Path),
                                        verse::string(Pair.RelativePath),
                                        static_cast<persistent_key*>(Pair.Key),
#if WITH_VERSE_BPVM
                                        FVerseValue::MakeFromProperty(Pair.MapProperty->ValueProp, Pair.RawValue)
#else
                                        FVerseValue(Pair.RawValue)
#endif
                );
            }
        });
}

TArray<tuple<string, string, TNonNullPtr<persistent_key>, FVerseValue>> Persistence::TakeRecordedUpdates()
{
    check(RecordUpdatesHandle.IsValid());

    TSharedRef<Verse::IVersePersistence> Persistence = ISolarisModule::Get().GetPersistence();
    Persistence->OnPersistentPairsUpdated().Remove(RecordUpdatesHandle);
    RecordUpdatesHandle.Reset();

    return ::MoveTemp(RecordedUpdates);
}

void ResetPersistenceRecordedUpdates()
{
    if (RecordUpdatesHandle.IsValid())
    {
        ISolarisModule::Get().GetPersistence()->OnPersistentPairsUpdated().Remove(RecordUpdatesHandle);
        RecordUpdatesHandle.Reset();
    }
    RecordedUpdates.Empty();
}

class PersistentKeyStorage : public FGCObject
{
public:
    virtual void AddReferencedObjects(FReferenceCollector& Collector) override
    {
        for (auto& Pair : Keys)
        {
            Collector.AddReferencedObject(Pair.Get<1>());
        }
    }

    virtual FString GetReferencerName() const override { return TEXT("PersistentKeyStorage"); }

    TMap<int64, TObjectPtr<persistent_key>> Keys;
};

TNonNullPtr<persistent_key> Persistence::GetOrCreateKey(int64 Arg)
{
    persistent_key* Result{nullptr};

    // We store the persistent_keys here permanently, and we never collect them. This is only
    // test code, but it is expected that these objects persist between test cases.
    static PersistentKeyStorage Storage;

    if (TObjectPtr<persistent_key>* Key = Storage.Keys.Find(Arg))
    {
        Result = *Key;
    }
    else
    {
        Result = Storage.Keys.Add(Arg, ObjectPtrWrap(NewObject<persistent_key>()));
    }

    return TNonNullPtr<persistent_key>(Result);
}

TOptional<string> Persistence::ToJson(const FVerseValue& VerseValue)
{
    if (AutoRTFM::IsClosed())
    {
        return AutoRTFM::Open([&] { return ToJson(VerseValue); });
    }

#if WITH_VERSE_VM
    Verse::VValue Value = VerseValue.GetValue();
    Verse::FPersistentContext Context = Verse::MakePersistentContext();
    TSharedPtr<FJsonValue> JsonValue = Verse::ToPersistentJson(Context, Value);
    if (!JsonValue)
    {
        return {};
    }
    const TSharedPtr<FJsonObject>* JsonObject;
    if (!JsonValue->TryGetObject(JsonObject))
    {
        return {};
    }
#else
    UObject* ObjectOrNull = VerseValue.ExtractUObject();
    if (!ObjectOrNull)
    {
        return {};
    }
    TNonNullPtr<UObject> Object = ObjectOrNull;
    Verse::FPersistentContext Context = Verse::MakePersistentContext();
    TSharedPtr<FJsonObject> JsonObject = Verse::ObjectToPersistentJson(Context, Object);
    if (!JsonObject)
    {
        return {};
    }
#endif
    FUtf8String String;
    auto JsonWriter = TJsonWriterFactory<char8, TCondensedJsonPrintPolicy<char8>>::Create(&String);
#if WITH_VERSE_VM
    if (!FJsonSerializer::Serialize(JsonObject->ToSharedRef(), JsonWriter))
#else
    if (!FJsonSerializer::Serialize(JsonObject.ToSharedRef(), JsonWriter))
#endif
    {
        return {};
    }
    return string{::MoveTemp(String)};
}

static TOptional<FVerseValue>
FromJson(Verse::FPersistentContext Context, const string& String, type Type, FJsonSerializer::EFlags Flags)
{
    TSharedPtr<FJsonValue> JsonValue;
    auto JsonReader = TJsonReaderFactory<char8>::CreateFromView(VerseStringToFUtf8StringView(String));
    if (!FJsonSerializer::Deserialize(JsonReader, JsonValue, Flags))
    {
        return {};
    }
    UClass* Class = Type.AsUEClassNullableUnsafeDoNotUse();
    if (!Class)
    {
        return {};
    }
#if WITH_VERSE_VM
    if (UVerseClass* VerseClass = Cast<UVerseClass>(Class))
    {
        if (Verse::VClass* VClass = VerseClass->Class.Get())
        {
            Verse::VValue Value;
            AutoRTFM::Open([&] {
                Value = VClass->FromJSON(Context, *JsonValue, Verse::EValueJSONFormat::Persistence, [](auto&&...) {
                    return Verse::VValue{};
                });
            });
            if (!Value)
            {
                return {};
            }
            return FVerseValue{Value};
        }
    }
#endif
    UObject* Object = Verse::ObjectFromPersistentJson(Context, *JsonValue, Class);
    if (!Object)
    {
        return {};
    }
    return FVerseValue{TNonNullPtr<UObject>{Object}};
}

TOptional<FVerseValue> Persistence::FromJsonV1(const string& Value, type Type)
{
    Verse::FPersistentContext Context = Verse::MakePersistentContext();
    return verse::FromJson(Context, Value, Type, FJsonSerializer::EFlags::None);
}

TOptional<FVerseValue> Persistence::FromJson(const string& Value, type Type)
{
    Verse::FPersistentContext Context = Verse::MakePersistentContext();
    return verse::FromJson(Context, Value, Type, FJsonSerializer::EFlags::StoreNumbersAsStrings);
}
}
