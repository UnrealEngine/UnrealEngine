# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

Joined<public><native>(:string, :persistent_key, :any)<decides>:void
# Like `Joined`, but the value is given as persisted JSON, which is loaded the way a player's saved data is when they join.
JoinedFromJson<public><native>(:string, :persistent_key, :string)<decides>:void
Dropped<public><native>(:persistent_key):void
RecordUpdates<public><native>():void
# Each update is (path, relative path, key, value), where value is the JSON reported to the save
# service decoded back into the `weak_map`'s value type, as it would be when the player rejoins.
TakeRecordedUpdates<public><native>():[]tuple(string, string, persistent_key, comparable)
GetOrCreateKey<public><native>(:int)<allocates>:persistent_key

# Argument must be a class instance
ToJson<native><public>(:any)<decides><computes>:string
# Second argument must be a class
FromJsonV1<native><public>(:string, t:type)<decides><computes>:t
# Second argument must be a class
FromJson<native><public>(:string, t:type)<decides><computes>:t
