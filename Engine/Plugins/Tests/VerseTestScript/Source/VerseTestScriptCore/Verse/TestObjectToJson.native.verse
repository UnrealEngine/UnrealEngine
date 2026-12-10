# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

test_object_to_json_base<epic_internal><native> := class<persistent>:
	GenerateJson<epic_internal><native>():logic
    AsJSON<epic_internal><native>():string

	Check<epic_internal><native>(FieldPath:string, Value:string):void
	Check<epic_internal><native>(FieldPath:string, Value:float):void
	Check<epic_internal><native>(FieldPath:string, Value:int):void
