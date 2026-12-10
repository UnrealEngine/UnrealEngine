# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@available{MinUploadedAtFNVersion := 4100} @attribscope_data @customattribhandler
ai_description_attribute<public> := class<internal><computes>(attribute):
    Description<public>:string

@available{MinUploadedAtFNVersion := 4100}
ai_description<public><constructor>(Description:string)<computes> := ai_description_attribute:
    Description := Description
