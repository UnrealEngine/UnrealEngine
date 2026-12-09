# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }

@doc("Native access to the AI blackboard of a character.")
@available{MinUploadedAtFNVersion := 4430}
AI<public> := module:
    @available{MinUploadedAtFNVersion := 4430}
    @doc("Type of the value that a blackboard key holds.")
    blackboard_key_type<native><epic_internal> := enum<open>:
        @doc("A logic value.")
        Logic
        @doc("A 32-bit integer.")
        Integer
        @doc("A single-precision float.")
        Float
        @doc("A string.")
        String
        @doc("A name: a short string that compares without case.")
        Name
        @doc("A position or a direction.")
        Vector
        @doc("A rotation.")
        Rotation
        @doc("An object, such as an actor or an entity.")
        Object
        @doc("A class.")
        Class
        @doc("An enumeration value, read and written as an integer from 0 to 255.")
        Enum
        @doc("A structure.")
        Struct
        @doc("A type that this API does not read or write, such as a native enumeration.")
        Other

    @available{MinUploadedAtFNVersion := 4430}
    @doc("The AI blackboard of a character: named, typed values that its behavior tree and its Verse behavior share. Get one from the owner of the blackboard, for example `npc_actions_component.GetBlackboard[]`. Server only.")
    blackboard<native><epic_internal> := class<final><epic_internal>:

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Succeeds if the blackboard has the key `Key`.")
        HasKey<native><epic_internal>(Key:string)<transacts><decides>:void

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Returns the type of the key `Key`. Fails if the blackboard has no such key.")
        GetKeyType<native><epic_internal>(Key:string)<transacts><decides>:blackboard_key_type

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Returns the name and the type of every key, in key order.")
        GetKeys<native><epic_internal>()<transacts>:[]tuple(string, blackboard_key_type)

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Succeeds if the key `Key` exists and holds a value.")
        IsSet<native><epic_internal>(Key:string)<transacts><decides>:void

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Removes the value of the key `Key`. Fails if the blackboard has no such key.")
        ClearValue<native><epic_internal>(Key:string)<transacts><decides>:void

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Returns the value of the Logic key `Key`. Fails if the key does not exist or has another type.")
        GetLogic<native><epic_internal>(Key:string)<transacts><decides>:logic

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Sets the Logic key `Key`. Fails if the key does not exist or has another type.")
        SetLogic<native><epic_internal>(Key:string, Value:logic)<transacts><decides>:void

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Returns the value of the Int key `Key`. Fails if the key does not exist or has another type.")
        GetInt<native><epic_internal>(Key:string)<transacts><decides>:int

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Sets the Int key `Key`. Fails if the key does not exist, has another type, or `Value` does not fit in 32 bits.")
        SetInt<native><epic_internal>(Key:string, Value:int)<transacts><decides>:void

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Returns the value of the Float key `Key`. Fails if the key does not exist or has another type.")
        GetFloat<native><epic_internal>(Key:string)<transacts><decides>:float

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Sets the Float key `Key`. The blackboard stores a single-precision value. Fails if the key does not exist, has another type, or `Value` is NaN or outside the single-precision range.")
        SetFloat<native><epic_internal>(Key:string, Value:float)<transacts><decides>:void

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Returns the value of the String key `Key`. Fails if the key does not exist or has another type.")
        GetString<native><epic_internal>(Key:string)<transacts><decides>:string

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Sets the String key `Key`. Fails if the key does not exist or has another type.")
        SetString<native><epic_internal>(Key:string, Value:string)<transacts><decides>:void

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Returns the value of the Name key `Key`. Fails if the key does not exist or has another type.")
        GetName<native><epic_internal>(Key:string)<transacts><decides>:string

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Sets the Name key `Key`. Fails if the key does not exist, has another type, or `Value` is too long for a name.")
        SetName<native><epic_internal>(Key:string, Value:string)<transacts><decides>:void

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Returns the value of the Vector key `Key`. Fails if the key does not exist, has another type, or holds no value.")
        GetVector<native><epic_internal>(Key:string)<transacts><decides>:vector3

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Sets the Vector key `Key`. Fails if the key does not exist, has another type, or `Value` has a NaN component or a component of the largest single-precision value or more, which the blackboard reads as no value.")
        SetVector<native><epic_internal>(Key:string, Value:vector3)<transacts><decides>:void

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Returns the value of the Rotation key `Key`. Fails if the key does not exist, has another type, or holds no value.")
        GetRotation<native><epic_internal>(Key:string)<transacts><decides>:rotation

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Sets the Rotation key `Key`. Fails if the key does not exist or has another type.")
        SetRotation<native><epic_internal>(Key:string, Value:rotation)<transacts><decides>:void

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Returns the entity that the Object key `Key` holds: the entity itself, or the entity of the actor that the key holds. Fails if the key does not exist, has another type, holds no value, or holds an object that has no entity.")
        GetEntity<native><epic_internal>(Key:string)<transacts><decides>:entity

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Sets the Object key `Key` to `Value`. When `Value` is the entity of an actor, the key holds that actor, as behavior tree nodes expect. Fails if the key does not exist, has another type, or the key restricts its objects to a base class that the object does not have.")
        SetEntity<native><epic_internal>(Key:string, Value:entity)<transacts><decides>:void

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Returns the entity class that the Class key `Key` holds. Fails if the key does not exist, has another type, holds no class, or holds a class that is not a Verse subclass of `entity`, such as an actor class.")
        GetEntityClass<native><epic_internal>(Key:string)<transacts><decides>:castable_subtype(entity)

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Sets the Class key `Key` to the entity class `Value`. Fails if the key does not exist, has another type, restricts its classes to a base class that `Value` does not derive from, or `Value` is not a Verse subclass of `entity`, so that `GetEntityClass` reads back what this stores.")
        SetEntityClass<native><epic_internal>(Key:string, Value:castable_subtype(entity))<transacts><decides>:void

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Returns the value of the Enum key `Key` as an integer. Fails if the key does not exist or has another type.")
        GetEnumValue<native><epic_internal>(Key:string)<transacts><decides>:int

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Sets the Enum key `Key` from an integer. Fails if the key does not exist, has another type, or `Value` is not in the range 0 to 255.")
        SetEnumValue<native><epic_internal>(Key:string, Value:int)<transacts><decides>:void

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Signaled with the name of a key when the value of that key may have changed, whoever wrote it: Verse, the behavior tree, or game code. The event can signal without a net change (synchronized keys, or a change reverted while a behavior tree paused notifications), and changes made while notifications are paused signal once per key on resume. Changes made before the next tick after the first call on this object are not signaled. A write inside a transaction signals when the transaction commits. A write outside a transaction, such as a behavior tree or game code write, signals on the next tick. The event follows a new controller or a new blackboard asset of the owner only at the next call on this object that succeeds; `CopyKeyValue`, and the notifications resumed by `ResumeObserverNotifications(false)`, do not signal. When the owner has no blackboard, the event stops signaling.")
        ValueChangedEvent<native><epic_internal>:listenable(string) = subscribable_event_intrnl(string){}

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Succeeds if the key names `A` and `B` are the same name, compared without case as the key lookup does.")
        IsSameKey<native><epic_internal>(A:string, B:string)<computes><decides>:void

        @available{MinUploadedAtFNVersion := 4430}
        @doc("Waits until `ValueChangedEvent` signals the key `Key`, which can happen without a net value change. `Key` is compared without case.")
        AwaitValueChange<epic_internal>(Key:string)<suspends>:void =
            loop:
                ChangedKey := ValueChangedEvent.Await()
                if (IsSameKey[ChangedKey, Key]):
                    break
